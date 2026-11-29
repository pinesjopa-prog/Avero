#include "chrome/browser/avero/avero_browser.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/avero/avero_startup.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/profiles/profile.h"
#if BUILDFLAG(IS_WIN)
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_shortcut_manager.h"
#endif
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_thread.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/self_deleting_url_loader_factory.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

namespace avero {

namespace {

// ---- Privacy & Profile Defaults ----
constexpr int kPrivacyDefaultsVersion = 3;
constexpr char kPrivacyMarker[] = "Avero Privacy Defaults";

// ---- Economy Prefs ----
constexpr char kSleepState[] = "performance_tuning.high_efficiency_mode.state";
constexpr char kSleepLevel[] =
    "performance_tuning.high_efficiency_mode.aggressiveness";
constexpr char kBattery[] = "performance_tuning.battery_saver_mode.state";
constexpr char kBackgroundMode[] = "background_mode.enabled";
constexpr char kHoverMemory[] = "browser.hovercard.memory_usage_enabled";
constexpr char kExceptions[] =
    "performance_tuning.tab_discarding.exceptions_with_time";

constexpr int kEconomyDefaultsVersion = 1;
constexpr char kEconomyMarker[] = "Avero Economy Defaults";
constexpr size_t kMaxExceptions = 200;

int ReadMarker(const base::FilePath& dir, const char* name) {
  std::string s;
  if (!base::ReadFileToString(dir.AppendASCII(name), &s)) {
    return 0;
  }
  int v = 0;
  base::StringToInt(base::TrimWhitespaceASCII(s, base::TRIM_ALL), &v);
  return v;
}

void WriteMarker(const base::FilePath& dir, const char* name, int version) {
  base::WriteFile(dir.AppendASCII(name), base::NumberToString(version) + "\n");
}

void SetBoolPref(PrefService* prefs, const char* path, bool value) {
  if (prefs && prefs->FindPreference(path)) {
    prefs->SetBoolean(path, value);
  }
}

void SetIntPref(PrefService* prefs, const char* path, int value) {
  if (prefs && prefs->FindPreference(path)) {
    prefs->SetInteger(path, value);
  }
}

void SetStringPref(PrefService* prefs, const char* path, const char* value) {
  if (prefs && prefs->FindPreference(path)) {
    prefs->SetString(path, value);
  }
}

void SetDefaultSearchDuckDuckGo(PrefService* prefs) {
  constexpr char kPref[] = "default_search_provider_data.template_url_data";
  if (!prefs || !prefs->FindPreference(kPref)) {
    return;
  }
  const base::DictValue& current = prefs->GetDict(kPref);
  if (current.FindString("url") != nullptr) {
    return;  // user already chose a search engine
  }
  base::DictValue d;
  d.Set("short_name", "DuckDuckGo");
  d.Set("keyword", "duckduckgo.com");
  d.Set("url", "https://duckduckgo.com/?q={searchTerms}");
  d.Set("suggestions_url",
        "https://duckduckgo.com/ac/?q={searchTerms}&type=list");
  d.Set("favicon_url", "https://duckduckgo.com/favicon.ico");
  d.Set("input_encodings", "UTF-8");
  d.Set("safe_for_autoreplace", false);
  prefs->SetDict(kPref, std::move(d));
}

void ApplyPrivacyDefaults(Profile* profile) {
  const base::FilePath dir = profile->GetPath();
  const int applied = ReadMarker(dir, kPrivacyMarker);
  if (applied >= kPrivacyDefaultsVersion) {
    return;
  }
  PrefService* prefs = profile->GetPrefs();

  // Version 3: restore tabs on startup.
  SetIntPref(prefs, "session.restore_on_startup", 1);
  if (applied >= 2) {
    WriteMarker(dir, kPrivacyMarker, kPrivacyDefaultsVersion);
    return;
  }

  // Version 2: pin Avero settings button on toolbar.
  if (prefs && prefs->FindPreference("extensions.pinned_extensions")) {
    base::ListValue pinned;
    pinned.Append(kAveroExtensionId);
    prefs->SetList("extensions.pinned_extensions", std::move(pinned));
  }
  if (applied >= 1) {
    WriteMarker(dir, kPrivacyMarker, kPrivacyDefaultsVersion);
    return;
  }

  // Version 1: protective defaults.
  SetIntPref(prefs, "profile.cookie_controls_mode", 1);
  SetBoolPref(prefs, "https_only_mode_enabled", true);
  SetIntPref(prefs, "net.network_prediction_options", 2);
  SetStringPref(prefs, "webrtc.ip_handling_policy",
                "default_public_interface_only");
  SetBoolPref(prefs, "alternate_error_pages.enabled", false);
  SetBoolPref(prefs, "spellcheck.use_spelling_service", false);
  SetBoolPref(prefs, "url_keyed_anonymized_data_collection.enabled", false);
  SetBoolPref(prefs, "privacy_sandbox.m1.topics_enabled", false);
  SetBoolPref(prefs, "privacy_sandbox.m1.fledge_enabled", false);
  SetBoolPref(prefs, "privacy_sandbox.m1.ad_measurement_enabled", false);

  WriteMarker(dir, kPrivacyMarker, kPrivacyDefaultsVersion);
}

void ApplyEconomyDefaults(Profile* profile) {
  const base::FilePath dir = profile->GetPath();
  if (ReadMarker(dir, kEconomyMarker) >= kEconomyDefaultsVersion) {
    return;
  }
  PrefService* global = g_browser_process->local_state();
  SetIntPref(global, kSleepState, 2);
  SetIntPref(global, kSleepLevel, 1);
  SetBoolPref(global, kHoverMemory, true);
  SetBoolPref(global, kBackgroundMode, false);
  WriteMarker(dir, kEconomyMarker, kEconomyDefaultsVersion);
}

std::string ChromeNow() {
  using namespace std::chrono;
  const long long unix_us =
      duration_cast<microseconds>(system_clock::now().time_since_epoch())
          .count();
  return base::NumberToString(unix_us + 11644473600LL * 1000000LL);
}

std::string NormalizeSite(std::string s) {
  s = std::string(base::TrimWhitespaceASCII(s, base::TRIM_ALL));
  for (std::string_view scheme : {"https://", "http://"}) {
    if (base::StartsWith(s, scheme, base::CompareCase::INSENSITIVE_ASCII)) {
      s = s.substr(scheme.size());
    }
  }
  const size_t cut = s.find_first_of("/?#");
  if (cut != std::string::npos) {
    s = s.substr(0, cut);
  }
  if (base::StartsWith(s, "www.", base::CompareCase::INSENSITIVE_ASCII)) {
    s = s.substr(4);
  }
  s = base::ToLowerASCII(s);
  if (s.empty() || s.size() > 253) {
    return std::string();
  }
  for (unsigned char c : s) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '.' || c == '-' || c == '*' || c == ':' || c == '_' ||
                    c == '[' || c == ']';
    if (!ok) {
      return std::string();
    }
  }
  return s;
}

base::DictValue ReadEconomyDict(Profile* profile) {
  PrefService* global = g_browser_process->local_state();
  PrefService* prefs = profile ? profile->GetPrefs() : nullptr;

  base::DictValue d;
  const int sleep_state =
      (global && global->FindPreference(kSleepState))
          ? global->GetInteger(kSleepState)
          : 0;
  const int level =
      (global && global->FindPreference(kSleepLevel))
          ? global->GetInteger(kSleepLevel)
          : 1;
  const int battery =
      (global && global->FindPreference(kBattery))
          ? global->GetInteger(kBattery)
          : 1;
  const bool hover_memory =
      (global && global->FindPreference(kHoverMemory))
          ? global->GetBoolean(kHoverMemory)
          : false;

  d.Set("sleep", sleep_state != 0);
  d.Set("level", std::clamp(level, 0, 2));
  d.Set("battery", std::clamp(battery, 0, 3));
  d.Set("hover_memory", hover_memory);

  std::vector<std::string> keys;
  if (prefs && prefs->FindPreference(kExceptions)) {
    const base::DictValue& dict = prefs->GetDict(kExceptions);
    for (const auto [k, _] : dict) {
      keys.push_back(k);
    }
  }
  std::sort(keys.begin(), keys.end());
  base::ListValue sites;
  for (const std::string& k : keys) {
    sites.Append(k);
  }
  d.Set("exceptions", std::move(sites));
  return d;
}

base::DictValue UpdateEconomyDict(Profile* profile, const std::string& json) {
  std::optional<base::DictValue> in =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!in) {
    return ReadEconomyDict(profile);
  }
  PrefService* global = g_browser_process->local_state();
  PrefService* prefs = profile ? profile->GetPrefs() : nullptr;

  if (std::optional<bool> sleep = in->FindBool("sleep")) {
    SetIntPref(global, kSleepState, *sleep ? 2 : 0);
  }
  if (std::optional<int> level = in->FindInt("level")) {
    SetIntPref(global, kSleepLevel, std::clamp(*level, 0, 2));
  }
  if (std::optional<int> battery = in->FindInt("battery")) {
    SetIntPref(global, kBattery, std::clamp(*battery, 0, 2));
  }
  if (std::optional<bool> hover = in->FindBool("hover_memory")) {
    SetBoolPref(global, kHoverMemory, *hover);
  }
  if (const base::ListValue* list = in->FindList("exceptions")) {
    if (prefs && prefs->FindPreference(kExceptions)) {
      const base::DictValue& old = prefs->GetDict(kExceptions);
      base::DictValue sites;
      std::set<std::string> seen;
      const std::string now = ChromeNow();
      for (const base::Value& item : *list) {
        if (seen.size() >= kMaxExceptions) {
          break;
        }
        if (!item.is_string()) {
          continue;
        }
        const std::string site = NormalizeSite(item.GetString());
        if (site.empty() || !seen.insert(site).second) {
          continue;
        }
        const std::string* prev_time = old.FindString(site);
        sites.Set(site, prev_time ? *prev_time : now);
      }
      prefs->SetDict(kExceptions, std::move(sites));
    }
  }
  return ReadEconomyDict(profile);
}

std::string FullStateJson(Profile* profile, base::DictValue appearance) {
  appearance.Set("economy", ReadEconomyDict(profile));
  return base::WriteJson(appearance).value_or("{}");
}

bool TokenMatches(const net::HttpRequestHeaders& headers) {
  const std::string& expected = GetSettingsToken();
  std::optional<std::string> got = headers.GetHeader("X-Avero-Token");
  if (expected.empty() || !got || got->size() != expected.size()) {
    return false;
  }
  unsigned char diff = 0;
  for (size_t i = 0; i < expected.size(); ++i) {
    diff |= static_cast<unsigned char>((*got)[i] ^ expected[i]);
  }
  return diff == 0;
}

std::string ExtractPostBody(const network::ResourceRequest& request) {
  std::string body;
  if (!request.request_body || !request.request_body->elements()) {
    return body;
  }
  for (const network::DataElement& el : *request.request_body->elements()) {
    if (el.type() == network::DataElement::Tag::kBytes) {
      const auto& bytes = el.As<network::DataElementBytes>();
      const auto view = bytes.AsStringPiece();
      body.append(view.data(), view.size());
    }
  }
  return body;
}

void SendResponse(
    mojo::PendingRemote<network::mojom::URLLoaderClient> client_remote,
    int status_code,
    const std::string& body,
    const std::string& origin,
    const char* mime = "application/json") {
  mojo::Remote<network::mojom::URLLoaderClient> client(
      std::move(client_remote));
  auto head = network::mojom::URLResponseHead::New();
  head->mime_type = mime;
  head->content_length = static_cast<int64_t>(body.size());

  std::string raw = "HTTP/1.1 " + base::NumberToString(status_code) +
                    (status_code < 300 ? " OK\r\n" : " Error\r\n");
  raw += std::string("Content-Type: ") + mime + "\r\n";
  raw += "Cache-Control: no-store\r\n";
  if (!origin.empty()) {
    raw += "Access-Control-Allow-Origin: " + origin + "\r\n";
    raw += "Access-Control-Allow-Methods: POST\r\n";
    raw += "Access-Control-Allow-Headers: Content-Type, X-Avero-Token\r\n";
    raw += "Access-Control-Max-Age: 600\r\n";
  }
  raw += "\r\n";
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(raw));

  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  MojoCreateDataPipeOptions opts = {};
  opts.struct_size = sizeof(opts);
  opts.flags = MOJO_CREATE_DATA_PIPE_FLAG_NONE;
  opts.element_num_bytes = 1;
  opts.capacity_num_bytes = std::max<uint32_t>(
      4096, static_cast<uint32_t>(body.size() + 64));
  if (mojo::CreateDataPipe(&opts, producer, consumer) != MOJO_RESULT_OK) {
    client->OnComplete(network::URLLoaderCompletionStatus(net::ERR_FAILED));
    return;
  }

  if (!body.empty()) {
    size_t actually_written = 0;
    producer->WriteData(base::as_byte_span(body), MOJO_WRITE_DATA_FLAG_ALL_OR_NONE,
                        actually_written);
  }
  producer.reset();

  client->OnReceiveResponse(std::move(head), std::move(consumer), std::nullopt);
  network::URLLoaderCompletionStatus status(net::OK);
  status.encoded_data_length = base::ByteSize(body.size());
  status.decoded_body_length = base::ByteSize(body.size());
  client->OnComplete(status);
}

class AveroSettingsURLLoaderFactory
    : public network::SelfDeletingURLLoaderFactory {
 public:
  static mojo::PendingRemote<network::mojom::URLLoaderFactory> Create(
      Profile* profile) {
    mojo::PendingRemote<network::mojom::URLLoaderFactory> pending_remote;
    base::MakeSelfDeleting<AveroSettingsURLLoaderFactory>(
        profile, pending_remote.InitWithNewPipeAndPassReceiver());
    return pending_remote;
  }

  AveroSettingsURLLoaderFactory(
      Profile* profile,
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> factory_receiver,
      base::SelfDeletingPassKey key)
      : network::SelfDeletingURLLoaderFactory(std::move(factory_receiver), key),
        profile_(profile) {}

 private:
  ~AveroSettingsURLLoaderFactory() override = default;

  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    const std::string origin =
        std::string("chrome-extension://") + kAveroExtensionId;
    if (request.method == "OPTIONS") {
      SendResponse(std::move(client), net::HTTP_NO_CONTENT, "", origin,
                   "text/plain");
      return;
    }
    if (request.method != "POST" || !TokenMatches(request.headers)) {
      SendResponse(std::move(client), net::HTTP_FORBIDDEN,
                   "{\"error\":\"forbidden\"}", "");
      return;
    }

    const std::string url = request.url.spec();
    if (url == "avero://settings/get") {
      SendResponse(std::move(client), net::HTTP_OK,
                   FullStateJson(profile_, GetAppearanceStateDict()), origin);
      return;
    }
    if (url == "avero://settings/set") {
      base::DictValue appearance =
          UpdateAppearanceSettings(ExtractPostBody(request));
      SendResponse(std::move(client), net::HTTP_OK,
                   FullStateJson(profile_, std::move(appearance)), origin);
      return;
    }
    if (url == "avero://settings/economy") {
      base::DictValue eco =
          UpdateEconomyDict(profile_, ExtractPostBody(request));
      SendResponse(std::move(client), net::HTTP_OK,
                   base::WriteJson(eco).value_or("{}"), origin);
      return;
    }
    if (url == "avero://settings/restart") {
      SendResponse(std::move(client), net::HTTP_OK, "{\"ok\":true}", origin);
      content::GetUIThreadTaskRunner({})->PostTask(
          FROM_HERE, base::BindOnce(&chrome::AttemptRestart));
      return;
    }
    SendResponse(std::move(client), net::HTTP_NOT_FOUND,
                 "{\"error\":\"not found\"}", origin);
  }

  raw_ptr<Profile> profile_;
};

}  // namespace

void InitProfile(Profile* profile) {
  if (!profile || profile->IsOffTheRecord()) {
    return;
  }

  if (ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile)) {
    theme_service->SetBrowserColorScheme(
        IsLaunchDark() ? ThemeService::BrowserColorScheme::kDark
                       : ThemeService::BrowserColorScheme::kLight);
  }

  SetDefaultSearchDuckDuckGo(profile->GetPrefs());
  ApplyPrivacyDefaults(profile);
  ApplyEconomyDefaults(profile);

#if BUILDFLAG(IS_WIN)
  // Ensure Google Profile.ico exists and is generated from the Avero icon.
  constexpr int kIconVersion = 1;
  constexpr char kIconMarker[] = "Avero Icon Version";
  const base::FilePath profile_dir = profile->GetPath();
  const base::FilePath icon_file =
      profile_dir.AppendASCII("Google Profile.ico");
  if (ReadMarker(profile_dir, kIconMarker) < kIconVersion ||
      !base::PathExists(icon_file)) {
    if (PrefService* prefs = profile->GetPrefs();
        prefs && prefs->FindPreference("profile.icon_version")) {
      prefs->ClearPref("profile.icon_version");
    }
    if (ProfileManager* pm = g_browser_process->profile_manager()) {
      if (ProfileShortcutManager* sm = pm->profile_shortcut_manager()) {
        sm->CreateOrUpdateProfileIcon(profile_dir);
      }
    }
    WriteMarker(profile_dir, kIconMarker, kIconVersion);
  }
#endif
}

mojo::PendingRemote<network::mojom::URLLoaderFactory>
CreateSettingsURLLoaderFactory(Profile* profile) {
  return AveroSettingsURLLoaderFactory::Create(profile);
}

}  // namespace avero
