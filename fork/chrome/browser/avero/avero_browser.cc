#include "chrome/browser/avero/avero_agent_bridge.h"
#include "chrome/browser/avero/avero_browser.h"
#include "chrome/browser/avero/avero_music_bridge.h"
#include "chrome/browser/avero/avero_preview.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/rand_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/avero/avero_startup.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#if BUILDFLAG(IS_WIN)
#include <shlobj.h>
#include <windows.h>

#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_shortcut_manager.h"
#endif
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "ui/base/base_window.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "url/gurl.h"

namespace avero {

namespace {

// ---- Privacy & Profile Defaults ----
constexpr int kPrivacyDefaultsVersion = 5;
constexpr char kPrivacyMarker[] = "Avero Privacy Defaults";
constexpr char kStripTrackingMarker[] = "Avero Strip Tracking";
constexpr char kStrippedTotalMarker[] = "Avero Stripped Total";
constexpr char kAntiFingerprintMarker[] = "Avero AntiFingerprint";

constexpr char kHttpsOnlyPref[] = "https_only_mode_enabled";
constexpr char kCookieControlsPref[] = "profile.cookie_controls_mode";
constexpr char kWebRtcPolicyPref[] = "webrtc.ip_handling_policy";
constexpr char kDoNotTrackPref[] = "enable_do_not_track";
constexpr char kDnsOverHttpsModePref[] = "dns_over_https.mode";
constexpr char kPsTopicsPref[] = "privacy_sandbox.m1.topics_enabled";
constexpr char kPsFledgePref[] = "privacy_sandbox.m1.fledge_enabled";
constexpr char kPsAdMeasPref[] = "privacy_sandbox.m1.ad_measurement_enabled";
constexpr char kClearOnExitPref[] = "browser.clear_data.clear_on_exit";

// Fast in-memory flags for engine-level URL tracking stripper & search theming.
std::atomic<bool> g_strip_tracking_urls{true};
std::atomic<int> g_stripped_urls_count{0};
std::atomic<int> g_stripped_urls_total{0};
std::atomic<bool> g_anti_fingerprint{true};
std::atomic<bool> g_theme_search{true};

const std::string& GetSessionAfpSeed() {
  static base::NoDestructor<std::string> seed([]() {
    std::array<uint8_t, 8> bytes{};
    base::RandBytes(bytes);
    return base::ToLowerASCII(base::HexEncode(bytes));
  }());
  return *seed;
}
std::atomic<bool> g_keep_window_on_last_tab{true};
base::FilePath* g_primary_profile_dir = nullptr;

// Tracking query parameters stripped at the engine level before network I/O.
constexpr auto kTrackingParams = std::to_array<std::string_view>({
    "utm_source",
    "utm_medium",
    "utm_campaign",
    "utm_term",
    "utm_content",
    "utm_id",
    "utm_name",
    "utm_referrer",
    "utm_social",
    "utm_social-type",
    "fbclid",
    "fb_action_ids",
    "gclid",
    "dclid",
    "gbraid",
    "wbraid",
    "msclkid",
    "yclid",
    "ysclid",
    "_openstat",
    "igshid",
    "igsh",
    "twclid",
    "ttclid",
    "li_fat_id",
    "mc_cid",
    "mc_eid",
    "_hsenc",
    "_hsmi",
    "mkt_tok",
    "vero_id",
    "oly_enc_id",
    "rb_clickid",
    "sclid",
});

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

bool IsTrackingParam(std::string_view key) {
  std::string lower = base::ToLowerASCII(key);
  for (std::string_view p : kTrackingParams) {
    if (lower == p) {
      return true;
    }
  }
  return false;
}

// Strips tracking query parameters from `url`. Returns true and writes the
// cleaned URL to `out` if at least one parameter was removed.
bool StripTrackingParams(const GURL& url, GURL* out) {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() || !url.has_query()) {
    return false;
  }
  const std::string_view query = url.query();
  std::vector<std::string_view> parts = base::SplitStringPiece(
      query, "&", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  std::vector<std::string_view> kept;
  kept.reserve(parts.size());
  bool removed = false;

  for (std::string_view part : parts) {
    const size_t eq = part.find('=');
    const std::string_view key =
        (eq == std::string_view::npos) ? part : part.substr(0, eq);
    if (IsTrackingParam(key)) {
      removed = true;
    } else {
      kept.push_back(part);
    }
  }
  if (!removed) {
    return false;
  }

  GURL::Replacements repl;
  std::string new_query;
  if (kept.empty()) {
    repl.ClearQuery();
  } else {
    new_query = base::JoinString(kept, "&");
    repl.SetQueryStr(new_query);
  }
  *out = url.ReplaceComponents(repl);
  return out->is_valid() && *out != url;
}

void OpenCleanedUrl(base::WeakPtr<content::WebContents> web_contents,
                    content::OpenURLParams params) {
  if (!web_contents) {
    return;
  }
  web_contents->OpenURL(params, /*navigation_handle_callback=*/{});
}

bool IsDuckDuckGoSearchHost(std::string_view host) {
  return host == "duckduckgo.com" || host == "www.duckduckgo.com" ||
         host == "html.duckduckgo.com";
}

bool ApplyDuckDuckGoTheme(const GURL& url, GURL* out) {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() ||
      !IsDuckDuckGoSearchHost(url.host())) {
    return false;
  }
  const std::string_view path = url.path();
  if (!path.empty() && path != "/" && path != "/html" && path != "/html/") {
    return false;
  }
  const std::string_view query = url.query();
  if (query.find("k7=") != std::string_view::npos) {
    return false;  // already themed
  }
  const std::string theme_q = GetDuckDuckGoThemeQuery();
  if (theme_q.empty()) {
    return false;
  }
  std::string new_query =
      query.empty() ? theme_q : (std::string(query) + "&" + theme_q);
  GURL::Replacements repl;
  repl.SetQueryStr(new_query);
  *out = url.ReplaceComponents(repl);
  return out->is_valid() && *out != url;
}

class AveroTrackingThrottle : public content::NavigationThrottle {
 public:
  explicit AveroTrackingThrottle(content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}
  ~AveroTrackingThrottle() override = default;

  ThrottleCheckResult WillStartRequest() override { return CheckAndRewrite(); }

  ThrottleCheckResult WillRedirectRequest() override {
    return CheckAndRewrite();
  }

  const char* GetNameForLogging() override { return "AveroTrackingThrottle"; }

 private:
  ThrottleCheckResult CheckAndRewrite() {
    content::NavigationHandle* handle = navigation_handle();
    if (!handle || !handle->IsInPrimaryMainFrame() || handle->IsPost()) {
      return PROCEED;
    }
    GURL target = handle->GetURL();
    bool changed = false;
    if (g_strip_tracking_urls.load(std::memory_order_relaxed)) {
      GURL cleaned;
      if (StripTrackingParams(target, &cleaned)) {
        g_stripped_urls_count.fetch_add(1, std::memory_order_relaxed);
        const int total =
            g_stripped_urls_total.fetch_add(1, std::memory_order_relaxed) + 1;
        if (g_primary_profile_dir) {
          WriteMarker(*g_primary_profile_dir, kStrippedTotalMarker, total);
        }
        target = std::move(cleaned);
        changed = true;
      }
    }
    if (g_theme_search.load(std::memory_order_relaxed)) {
      GURL themed;
      if (ApplyDuckDuckGoTheme(target, &themed)) {
        target = std::move(themed);
        changed = true;
      }
    }
    if (!changed) {
      return PROCEED;
    }
    if (content::WebContents* wc = handle->GetWebContents()) {
      // Preserve full initiator context (initiator_origin, frame/process token,
      // source_site_instance, is_renderer_initiated) so rewriting tracking
      // parameters NEVER downgrades cross-site navigations to browser-initiated
      // (prevents SameSite=Strict / Sec-Fetch-Site: none CSRF bypass).
      const bool renderer_initiated = handle->IsRendererInitiated();
      const ui::PageTransition transition =
          renderer_initiated ? handle->GetPageTransition()
                             : ui::PAGE_TRANSITION_CLIENT_REDIRECT;
      content::OpenURLParams params(
          target, content::Referrer(handle->GetReferrer()),
          WindowOpenDisposition::kCurrentTab, transition, renderer_initiated);
      params.initiator_origin = handle->GetInitiatorOrigin();
      params.initiator_frame_token = handle->GetInitiatorFrameToken();
      if (params.initiator_frame_token.has_value()) {
        params.initiator_process_id =
            handle->GetInitiatorProcessId().GetUnsafeValue();
      }
      params.source_site_instance = handle->GetStartingSiteInstance();

      content::GetUIThreadTaskRunner({})->PostTask(
          FROM_HERE,
          base::BindOnce(&OpenCleanedUrl, wc->GetWeakPtr(), std::move(params)));
      return CANCEL_AND_IGNORE;
    }
    return PROCEED;
  }
};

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
  // Load persisted engine-level tracking URL stripper setting (default ON).
  const base::FilePath strip_file = dir.AppendASCII(kStripTrackingMarker);
  if (base::PathExists(strip_file)) {
    g_strip_tracking_urls.store(ReadMarker(dir, kStripTrackingMarker) != 0,
                                std::memory_order_relaxed);
  } else {
    g_strip_tracking_urls.store(true, std::memory_order_relaxed);
  }
  const base::FilePath afp_file = dir.AppendASCII(kAntiFingerprintMarker);
  if (base::PathExists(afp_file)) {
    g_anti_fingerprint.store(ReadMarker(dir, kAntiFingerprintMarker) != 0,
                             std::memory_order_relaxed);
  } else {
    g_anti_fingerprint.store(true, std::memory_order_relaxed);
  }

  const int applied = ReadMarker(dir, kPrivacyMarker);
  if (applied >= kPrivacyDefaultsVersion) {
    return;
  }
  PrefService* prefs = profile->GetPrefs();
  PrefService* global = g_browser_process->local_state();

  // Version 5: disable Do Not Track by default (adds fingerprint entropy
  // without real protection; toggle remains available in Privacy tab).
  SetBoolPref(prefs, kDoNotTrackPref, false);
  if (applied >= 4) {
    WriteMarker(dir, kPrivacyMarker, kPrivacyDefaultsVersion);
    return;
  }

  // Version 4: DoH automatic.
  SetStringPref(global, kDnsOverHttpsModePref, "automatic");
  if (applied >= 3) {
    WriteMarker(dir, kPrivacyMarker, kPrivacyDefaultsVersion);
    return;
  }

  // Version 3: restore tabs on startup.
  SetIntPref(prefs, "session.restore_on_startup", 1);
  if (applied >= 2) {
    WriteMarker(dir, kPrivacyMarker, kPrivacyDefaultsVersion);
    return;
  }

  // Version 2: no-op in 0.8.0+ (Avero UI is native WebUI, no extension pinned).
  if (applied >= 1) {
    WriteMarker(dir, kPrivacyMarker, kPrivacyDefaultsVersion);
    return;
  }

  // Version 1: protective defaults.
  SetIntPref(prefs, kCookieControlsPref, 1);
  SetBoolPref(prefs, kHttpsOnlyPref, true);
  SetIntPref(prefs, "net.network_prediction_options", 2);
  SetStringPref(prefs, kWebRtcPolicyPref, "default_public_interface_only");
  SetBoolPref(prefs, "alternate_error_pages.enabled", false);
  SetBoolPref(prefs, "spellcheck.use_spelling_service", false);
  SetBoolPref(prefs, "url_keyed_anonymized_data_collection.enabled", false);
  SetBoolPref(prefs, kPsTopicsPref, false);
  SetBoolPref(prefs, kPsFledgePref, false);
  SetBoolPref(prefs, kPsAdMeasPref, false);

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

base::DictValue ReadPrivacyDict(Profile* profile) {
  PrefService* global = g_browser_process->local_state();
  PrefService* prefs = profile ? profile->GetPrefs() : nullptr;

  const bool https_only =
      (prefs && prefs->FindPreference(kHttpsOnlyPref))
          ? prefs->GetBoolean(kHttpsOnlyPref)
          : true;
  const bool block_3p_cookies =
      (prefs && prefs->FindPreference(kCookieControlsPref))
          ? prefs->GetInteger(kCookieControlsPref) == 1
          : true;
  const bool webrtc_protect =
      (prefs && prefs->FindPreference(kWebRtcPolicyPref))
          ? prefs->GetString(kWebRtcPolicyPref) != "default"
          : true;
  const bool do_not_track =
      (prefs && prefs->FindPreference(kDoNotTrackPref))
          ? prefs->GetBoolean(kDoNotTrackPref)
          : false;
  const bool topics =
      (prefs && prefs->FindPreference(kPsTopicsPref))
          ? prefs->GetBoolean(kPsTopicsPref)
          : false;
  const bool fledge =
      (prefs && prefs->FindPreference(kPsFledgePref))
          ? prefs->GetBoolean(kPsFledgePref)
          : false;
  const bool ad_meas =
      (prefs && prefs->FindPreference(kPsAdMeasPref))
          ? prefs->GetBoolean(kPsAdMeasPref)
          : false;
  const bool block_privacy_sandbox = !(topics || fledge || ad_meas);
  const bool doh_enabled =
      (global && global->FindPreference(kDnsOverHttpsModePref))
          ? global->GetString(kDnsOverHttpsModePref) != "off"
          : true;
  const bool clear_on_exit =
      (prefs && prefs->FindPreference(kClearOnExitPref))
          ? !prefs->GetList(kClearOnExitPref).empty()
          : false;

  base::DictValue d;
  d.Set("strip_tracking",
        g_strip_tracking_urls.load(std::memory_order_relaxed));
  d.Set("anti_fingerprint",
        g_anti_fingerprint.load(std::memory_order_relaxed));
  d.Set("https_only", https_only);
  d.Set("block_third_party_cookies", block_3p_cookies);
  d.Set("webrtc_protect_ip", webrtc_protect);
  d.Set("block_privacy_sandbox", block_privacy_sandbox);
  d.Set("doh_enabled", doh_enabled);
  d.Set("do_not_track", do_not_track);
  d.Set("clear_on_exit", clear_on_exit);
  d.Set("stripped_count",
        g_stripped_urls_count.load(std::memory_order_relaxed));
  d.Set("stripped_total",
        g_stripped_urls_total.load(std::memory_order_relaxed));
  return d;
}

base::DictValue UpdatePrivacyDict(Profile* profile, const std::string& json) {
  std::optional<base::DictValue> in =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!in) {
    return ReadPrivacyDict(profile);
  }
  PrefService* global = g_browser_process->local_state();
  PrefService* prefs = profile ? profile->GetPrefs() : nullptr;

  if (std::optional<bool> v = in->FindBool("strip_tracking")) {
    g_strip_tracking_urls.store(*v, std::memory_order_relaxed);
    if (profile) {
      WriteMarker(profile->GetPath(), kStripTrackingMarker, *v ? 1 : 0);
    }
  }
  if (std::optional<bool> v = in->FindBool("anti_fingerprint")) {
    g_anti_fingerprint.store(*v, std::memory_order_relaxed);
    if (profile) {
      WriteMarker(profile->GetPath(), kAntiFingerprintMarker, *v ? 1 : 0);
    }
  }
  if (std::optional<bool> v = in->FindBool("https_only")) {
    SetBoolPref(prefs, kHttpsOnlyPref, *v);
  }
  if (std::optional<bool> v = in->FindBool("block_third_party_cookies")) {
    SetIntPref(prefs, kCookieControlsPref, *v ? 1 : 0);
  }
  if (std::optional<bool> v = in->FindBool("webrtc_protect_ip")) {
    SetStringPref(prefs, kWebRtcPolicyPref,
                  *v ? "default_public_interface_only" : "default");
  }
  if (std::optional<bool> v = in->FindBool("block_privacy_sandbox")) {
    const bool allow = !(*v);
    SetBoolPref(prefs, kPsTopicsPref, allow);
    SetBoolPref(prefs, kPsFledgePref, allow);
    SetBoolPref(prefs, kPsAdMeasPref, allow);
  }
  if (std::optional<bool> v = in->FindBool("doh_enabled")) {
    SetStringPref(global, kDnsOverHttpsModePref, *v ? "automatic" : "off");
  }
  if (std::optional<bool> v = in->FindBool("do_not_track")) {
    SetBoolPref(prefs, kDoNotTrackPref, *v);
  }
  if (std::optional<bool> v = in->FindBool("clear_on_exit")) {
    if (prefs && prefs->FindPreference(kClearOnExitPref)) {
      base::ListValue types;
      if (*v) {
        types.Append("browsing_history");
        types.Append("cached_images_and_files");
        types.Append("download_history");
      }
      prefs->SetList(kClearOnExitPref, std::move(types));
    }
  }
  return ReadPrivacyDict(profile);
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

// ---- Native UI Settings & Fonts ----
constexpr char kUiFile[] = "Avero UI.json";
constexpr char kBgImageFile[] = "Avero Background.txt";
constexpr size_t kMaxBgImageBytes = 8 * 1024 * 1024;  // 8 MB
constexpr char kDefaultFontSizePref[] = "webkit.webprefs.default_font_size";

base::DictValue ReadUiDict(Profile* profile) {
  if (!profile) {
    return base::DictValue();
  }
  std::string raw;
  if (!base::ReadFileToString(profile->GetPath().AppendASCII(kUiFile), &raw)) {
    return base::DictValue();
  }
  std::optional<base::DictValue> parsed =
      base::JSONReader::ReadDict(raw, base::JSON_PARSE_RFC);
  return parsed ? std::move(*parsed) : base::DictValue();
}

base::DictValue UpdateUiDict(Profile* profile, const std::string& json) {
  base::DictValue current = ReadUiDict(profile);
  if (!profile || json.empty()) {
    return current;
  }
  std::optional<base::DictValue> patch =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!patch) {
    return current;
  }
  if (patch->FindBool("__reset").value_or(false)) {
    current.clear();
    g_theme_search.store(true, std::memory_order_relaxed);
    g_keep_window_on_last_tab.store(true, std::memory_order_relaxed);
    SetFilePreviewEnabled(true);
    SetMusicSmartPauseEnabled(true);
  } else {
    if (std::optional<bool> ts = patch->FindBool("ntpThemeSearch")) {
      g_theme_search.store(*ts, std::memory_order_relaxed);
    }
    if (std::optional<bool> kl = patch->FindBool("ntpKeepLastTab")) {
      g_keep_window_on_last_tab.store(*kl, std::memory_order_relaxed);
    }
    if (std::optional<bool> fp = patch->FindBool("ntpFilePreview")) {
      SetFilePreviewEnabled(*fp);
    }
    if (std::optional<bool> mp = patch->FindBool("ntpMusicSmartPause")) {
      SetMusicSmartPauseEnabled(*mp);
    }
    for (auto [k, v] : *patch) {
      if (v.is_none()) {
        current.Remove(k);
      } else {
        current.Set(k, std::move(v));
      }
    }
  }
  if (auto out = base::WriteJson(current)) {
    base::WriteFile(profile->GetPath().AppendASCII(kUiFile), *out);
  }
  return current;
}

base::DictValue HandleBgImage(Profile* profile, const std::string& json) {
  base::DictValue out;
  if (!profile) {
    out.Set("image", "");
    return out;
  }
  const base::FilePath path = profile->GetPath().AppendASCII(kBgImageFile);
  if (!json.empty()) {
    if (std::optional<base::DictValue> in =
            base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC)) {
      if (const std::string* img = in->FindString("image")) {
        if (img->empty()) {
          base::DeleteFile(path);
        } else if (img->size() <= kMaxBgImageBytes &&
                   base::StartsWith(*img, "data:image/",
                                    base::CompareCase::INSENSITIVE_ASCII)) {
          base::WriteFile(path, *img);
        }
      }
    }
  }
  std::string saved;
  if (base::ReadFileToString(path, &saved)) {
    out.Set("image", std::move(saved));
  } else {
    out.Set("image", "");
  }
  return out;
}

#if BUILDFLAG(IS_WIN)
int CALLBACK EnumFontFamiliesProc(const LOGFONTW* lf,
                                  const TEXTMETRICW*,
                                  DWORD,
                                  LPARAM lparam) {
  auto* names = reinterpret_cast<std::set<std::string>*>(lparam);
  if (lf && lf->lfFaceName[0] != L'@' && lf->lfFaceName[0] != L'\0') {
    names->insert(base::WideToUTF8(lf->lfFaceName));
  }
  return 1;
}
#endif

base::ListValue GetSystemFontNames() {
  static base::NoDestructor<std::vector<std::string>> cached;
  if (cached->empty()) {
    std::set<std::string> names;
#if BUILDFLAG(IS_WIN)
    HDC hdc = ::GetDC(nullptr);
    if (hdc) {
      LOGFONTW lf = {};
      lf.lfCharSet = DEFAULT_CHARSET;
      ::EnumFontFamiliesExW(hdc, &lf, &EnumFontFamiliesProc,
                            reinterpret_cast<LPARAM>(&names), 0);
      ::ReleaseDC(nullptr, hdc);
    }
#endif
    cached->assign(names.begin(), names.end());
  }
  base::ListValue list;
  for (const std::string& name : *cached) {
    list.Append(name);
  }
  return list;
}

base::DictValue ReadFontsDict(Profile* profile, bool include_list) {
  PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  base::DictValue d;
  std::string family;
  if (prefs &&
      prefs->FindPreference("webkit.webprefs.fonts.standard.Zyyy") &&
      prefs->HasPrefPath("webkit.webprefs.fonts.standard.Zyyy")) {
    family = prefs->GetString("webkit.webprefs.fonts.standard.Zyyy");
  }
  int font_size = 16;
  if (prefs && prefs->FindPreference(kDefaultFontSizePref)) {
    font_size = prefs->GetInteger(kDefaultFontSizePref);
  }
  d.Set("fontFamily", family);
  d.Set("fontSize", std::clamp(font_size, 12, 24));
  if (include_list) {
    d.Set("fonts", GetSystemFontNames());
  }
  return d;
}

base::DictValue UpdateFontsDict(Profile* profile, const std::string& json) {
  if (json.empty()) {
    return ReadFontsDict(profile, /*include_list=*/true);
  }
  PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  if (std::optional<base::DictValue> in =
          base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC)) {
    if (const std::string* family = in->FindString("fontFamily")) {
      constexpr auto kFontPrefs = std::to_array<const char*>({
          "webkit.webprefs.fonts.standard.Zyyy",
          "webkit.webprefs.fonts.sansserif.Zyyy",
          "webkit.webprefs.fonts.serif.Zyyy",
          "webkit.webprefs.fonts.standard.Cyrl",
          "webkit.webprefs.fonts.sansserif.Cyrl",
          "webkit.webprefs.fonts.serif.Cyrl",
      });
      for (const char* pref_name : kFontPrefs) {
        if (!prefs || !prefs->FindPreference(pref_name)) {
          continue;
        }
        if (family->empty()) {
          prefs->ClearPref(pref_name);
        } else {
          prefs->SetString(pref_name, *family);
        }
      }
    }
    if (std::optional<int> sz = in->FindInt("fontSize")) {
      const int clamped = std::clamp(*sz, 12, 24);
      if (prefs && prefs->FindPreference(kDefaultFontSizePref)) {
        if (clamped == 16) {
          prefs->ClearPref(kDefaultFontSizePref);
        } else {
          prefs->SetInteger(kDefaultFontSizePref, clamped);
        }
      }
    }
  }
  return ReadFontsDict(profile, /*include_list=*/false);
}

std::string ReadAveroVersion() {
  static base::NoDestructor<std::string> cached;
  if (!cached->empty()) {
    return *cached;
  }
  base::FilePath exe_dir;
  if (!base::PathService::Get(base::DIR_EXE, &exe_dir)) {
    return "0.0.0";
  }
  std::string ver;
  if (!base::ReadFileToString(
          exe_dir.AppendASCII("avero_ui").AppendASCII("version.txt"), &ver)) {
    return "0.0.0";
  }
  *cached = std::string(base::TrimWhitespaceASCII(ver, base::TRIM_ALL));
  return cached->empty() ? "0.0.0" : *cached;
}

std::string FullStateJson(Profile* profile, base::DictValue appearance) {
  appearance.Set("avero_version", ReadAveroVersion());
  appearance.Set("economy", ReadEconomyDict(profile));
  appearance.Set("privacy", ReadPrivacyDict(profile));
  appearance.Set("ui", ReadUiDict(profile));
  // Font list is fetched lazily when the user opens the Browser settings tab
  // to avoid expensive Win32 GDI font enumeration on every New Tab load.
  appearance.Set("fonts", ReadFontsDict(profile, /*include_list=*/false));
  appearance.Set("bridge", ReadAgentBridgeDict(profile));
  appearance.Set("ddg_theme_query", GetDuckDuckGoThemeQuery());
  return base::WriteJson(appearance).value_or("{}");
}

}  // namespace

bool ShouldKeepWindowOpenOnLastTab() {
  return g_keep_window_on_last_tab.load(std::memory_order_relaxed);
}

bool IsAveroNewTabUrl(const GURL& url) {
  if (!url.is_valid() || !url.SchemeIs("chrome")) {
    return false;
  }
  const std::string_view host = url.host();
  return host == "newtab" || host == "new-tab-page" ||
         host == "new-tab-page-third-party";
}

void MaybeAddTrackingThrottle(content::NavigationThrottleRegistry& registry) {
  MaybeAddPreviewThrottle(registry);
  const bool strip = g_strip_tracking_urls.load(std::memory_order_relaxed);
  const bool theme = g_theme_search.load(std::memory_order_relaxed);
  if (!strip && !theme) {
    return;
  }
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  const GURL& url = handle.GetURL();
  if (!handle.IsInPrimaryMainFrame() || !url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  // Register unconditionally on primary main-frame HTTP/HTTPS navigations so
  // WillRedirectRequest() can also strip tracking parameters added by 3xx
  // server redirects.
  registry.AddThrottle(std::make_unique<AveroTrackingThrottle>(registry));
}

void InitProfile(Profile* profile) {
  if (!profile || profile->IsOffTheRecord()) {
    return;
  }

  // Remember primary profile path and load cumulative tracking-strip stats.
  if (!g_primary_profile_dir) {
    g_primary_profile_dir = new base::FilePath(profile->GetPath());
  }
  g_stripped_urls_total.store(
      ReadMarker(profile->GetPath(), kStrippedTotalMarker),
      std::memory_order_relaxed);

  // Load persisted search-theming & keep-last-tab preferences (default ON).
  {
    const base::DictValue ui = ReadUiDict(profile);
    g_theme_search.store(ui.FindBool("ntpThemeSearch").value_or(true),
                         std::memory_order_relaxed);
    g_keep_window_on_last_tab.store(
        ui.FindBool("ntpKeepLastTab").value_or(true),
        std::memory_order_relaxed);
    SetFilePreviewEnabled(ui.FindBool("ntpFilePreview").value_or(true));
    InitMusicBridge(profile, ui.FindBool("ntpMusicSmartPause").value_or(true));
  }

  if (ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile)) {
    theme_service->SetBrowserColorScheme(
        IsLaunchDark() ? ThemeService::BrowserColorScheme::kDark
                       : ThemeService::BrowserColorScheme::kLight);
  }

  SetDefaultSearchDuckDuckGo(profile->GetPrefs());
  ApplyPrivacyDefaults(profile);
  ApplyEconomyDefaults(profile);
  InitAgentBridge(profile);

  // Periodically check if all normal windows are minimized and trim unused
  // working-set RAM back to Windows.
  static bool s_ram_timer_started = false;
  if (!s_ram_timer_started) {
    s_ram_timer_started = true;
    static base::NoDestructor<base::RepeatingTimer> s_ram_timer;
    s_ram_timer->Start(FROM_HERE, base::Seconds(30), base::BindRepeating([]() {
      static bool s_was_all_minimized = false;
      int normal_count = 0;
      int minimized_count = 0;
      ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
          [&](BrowserWindowInterface* browser) {
            if (!browser || browser->IsDeleteScheduled()) {
              return true;
            }
            if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
              return true;
            }
            ++normal_count;
            if (browser->GetWindow() && browser->GetWindow()->IsMinimized()) {
              ++minimized_count;
            }
            return true;
          });
      const bool all_min = (normal_count > 0 && minimized_count == normal_count);
      if (all_min && !s_was_all_minimized) {
#if BUILDFLAG(IS_WIN)
        ::SetProcessWorkingSetSize(::GetCurrentProcess(),
                                   static_cast<SIZE_T>(-1),
                                   static_cast<SIZE_T>(-1));
#endif
      }
      s_was_all_minimized = all_min;
    }));
  }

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

std::string HandleSettingsCall(Profile* profile,
                               std::string_view path,
                               const std::string& json_body) {
  if (path == "get") {
    return FullStateJson(profile, GetAppearanceStateDict());
  }
  if (path == "set") {
    base::DictValue appearance = UpdateAppearanceSettings(json_body);
    return FullStateJson(profile, std::move(appearance));
  }
  if (path == "ui") {
    base::DictValue ui = UpdateUiDict(profile, json_body);
    return base::WriteJson(ui).value_or("{}");
  }
  if (path == "bg-image") {
    base::DictValue bg = HandleBgImage(profile, json_body);
    return base::WriteJson(bg).value_or("{}");
  }
  if (path == "fonts") {
    base::DictValue fonts = UpdateFontsDict(profile, json_body);
    return base::WriteJson(fonts).value_or("{}");
  }
  if (path == "economy") {
    base::DictValue eco = UpdateEconomyDict(profile, json_body);
    return base::WriteJson(eco).value_or("{}");
  }
  if (path == "privacy") {
    base::DictValue priv = UpdatePrivacyDict(profile, json_body);
    return base::WriteJson(priv).value_or("{}");
  }
  if (path == "bridge") {
    base::DictValue bridge = UpdateAgentBridgeDict(profile, json_body);
    return base::WriteJson(bridge).value_or("{}");
  }
  if (path == "restart") {
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&chrome::AttemptRestart));
    return "{\"ok\":true}";
  }
  return "{\"error\":\"not found\"}";
}

namespace {

constexpr int32_t kAveroIsolatedWorldId = 9001;

void ShowPageToast(base::WeakPtr<content::WebContents> wc,
                   const std::string& message) {
  if (!wc) {
    return;
  }
  content::RenderFrameHost* rfh = wc->GetPrimaryMainFrame();
  if (!rfh || !rfh->IsRenderFrameLive()) {
    return;
  }
  const std::string msg_json = base::WriteJson(base::Value(message)).value_or("\"\"");
  const std::string js = R"JS(
    (function(msg) {
      let el = document.getElementById('__avero_toast');
      if (el) el.remove();
      el = document.createElement('div');
      el.id = '__avero_toast';
      el.textContent = msg;
      Object.assign(el.style, {
        position: 'fixed', top: '18px', right: '20px', zIndex: '2147483647',
        padding: '10px 16px', borderRadius: '12px',
        background: 'rgba(24, 26, 36, 0.94)', color: '#eef0fa',
        border: '1px solid rgba(122, 144, 255, 0.6)',
        boxShadow: '0 8px 28px rgba(0,0,0,0.38)',
        font: '500 13px/1.35 "Segoe UI", system-ui, sans-serif',
        backdropFilter: 'blur(10px)', transition: 'opacity .25s ease'
      });
      document.documentElement.appendChild(el);
      setTimeout(() => { el.style.opacity = '0'; setTimeout(() => el.remove(), 260); }, 2800);
    })()JS" + msg_json + ");";
  rfh->ExecuteJavaScriptInIsolatedWorld(base::UTF8ToUTF16(js),
                                        base::NullCallback(),
                                        kAveroIsolatedWorldId);
}

base::FilePath GetDownloadsDir() {
#if BUILDFLAG(IS_WIN)
  PWSTR path = nullptr;
  if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &path)) &&
      path) {
    base::FilePath result(path);
    ::CoTaskMemFree(path);
    return result;
  }
#endif
  base::FilePath fallback;
  base::PathService::Get(base::DIR_TEMP, &fallback);
  return fallback;
}

bool WritePngFileOnPool(const base::FilePath& path, std::string bytes) {
  base::CreateDirectory(path.DirName());
  return base::WriteFile(path, bytes);
}

class AveroScreenshotClient : public content::DevToolsAgentHostClient {
 public:
  AveroScreenshotClient(content::WebContents* web_contents, bool full_page)
      : wc_(web_contents->GetWeakPtr()),
        host_(content::DevToolsAgentHost::GetOrCreateFor(web_contents)) {
    host_->AttachClient(this);
    base::DictValue params;
    params.Set("format", "png");
    params.Set("captureBeyondViewport", full_page);
    base::DictValue msg;
    msg.Set("id", 1);
    msg.Set("method", "Page.captureScreenshot");
    msg.Set("params", std::move(params));
    const std::string json = base::WriteJson(msg).value_or("{}");
    host_->DispatchProtocolMessage(this, base::as_byte_span(json));
  }

  ~AveroScreenshotClient() override = default;

  void DispatchProtocolMessage(content::DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {
    std::string_view sv = base::as_string_view(message);
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(sv, base::JSON_PARSE_RFC);
    if (!dict || dict->FindInt("id").value_or(0) != 1) {
      return;
    }
    std::string decoded;
    if (const base::DictValue* res = dict->FindDict("result")) {
      if (const std::string* b64 = res->FindString("data")) {
        base::Base64Decode(*b64, &decoded);
      }
    }
    FinishAndDelete(std::move(decoded));
  }

  void AgentHostClosed(content::DevToolsAgentHost* agent_host) override {
    delete this;
  }

 private:
  void FinishAndDelete(std::string png_bytes) {
    host_->DetachClient(this);
    if (!png_bytes.empty()) {
      base::Time::Exploded ex;
      base::Time::Now().LocalExplode(&ex);
      const std::string fname = base::StringPrintf(
          "Avero-Screenshot-%04d%02d%02d-%02d%02d%02d.png", ex.year, ex.month,
          ex.day_of_month, ex.hour, ex.minute, ex.second);
      const base::FilePath out_path = GetDownloadsDir().AppendASCII(fname);
      base::ThreadPool::PostTaskAndReplyWithResult(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
          base::BindOnce(&WritePngFileOnPool, out_path, std::move(png_bytes)),
          base::BindOnce(
              [](base::WeakPtr<content::WebContents> wc, std::string name,
                 bool ok) {
                ShowPageToast(wc, ok ? ("Скриншот сохранён: Загрузки\\" + name)
                                     : "Не удалось сохранить скриншот");
              },
              wc_, fname));
    } else {
      ShowPageToast(wc_, "Не удалось сделать скриншот этой страницы");
    }
    delete this;
  }

  base::WeakPtr<content::WebContents> wc_;
  scoped_refptr<content::DevToolsAgentHost> host_;
};

}  // namespace

void TogglePictureInPicture(content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  const std::u16string js(uR"JS(
    (async function() {
      const BANNER_ID = '__avero_pip_banner';
      function hideBanner() {
        const b = document.getElementById(BANNER_ID);
        if (b) b.remove();
      }
      function showBanner() {
        hideBanner();
        const b = document.createElement('div');
        b.id = BANNER_ID;
        Object.assign(b.style, {
          position: 'fixed', top: '16px', right: '20px', zIndex: '2147483647',
          display: 'flex', alignItems: 'center', gap: '10px',
          padding: '10px 14px', borderRadius: '14px',
          background: 'rgba(24, 26, 36, 0.94)', color: '#eef0fa',
          border: '1px solid rgba(122, 144, 255, 0.65)',
          boxShadow: '0 8px 28px rgba(0,0,0,0.42)',
          font: '500 13px/1.3 "Segoe UI", system-ui, sans-serif',
          backdropFilter: 'blur(12px)'
        });
        const dot = document.createElement('span');
        Object.assign(dot.style, {
          width: '8px', height: '8px', borderRadius: '50%',
          background: '#7a90ff', boxShadow: '0 0 8px #7a90ff', flex: 'none'
        });
        const txt = document.createElement('span');
        txt.textContent = 'Включён режим PiP · Видео поверх всех окон';
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.textContent = 'Вернуть';
        Object.assign(btn.style, {
          border: '0', borderRadius: '8px', padding: '5px 10px',
          background: '#7a90ff', color: '#141620', fontWeight: '600',
          fontSize: '12px', cursor: 'pointer'
        });
        btn.onclick = () => { if (document.pictureInPictureElement) document.exitPictureInPicture().catch(() => {}); };
        b.append(dot, txt, btn);
        document.documentElement.appendChild(b);
      }

      if (document.pictureInPictureElement) {
        await document.exitPictureInPicture().catch(() => {});
        hideBanner();
        return;
      }

      const videos = Array.from(document.querySelectorAll('video'))
        .filter((v) => v.readyState >= 1 && v.videoWidth > 0 && v.videoHeight > 0);
      if (!videos.length) return;
      videos.sort((a, b) => {
        const ap = !a.paused ? 1 : 0, bp = !b.paused ? 1 : 0;
        if (ap !== bp) return bp - ap;
        return (b.clientWidth * b.clientHeight) - (a.clientWidth * a.clientHeight);
      });
      const v = videos[0];
      v.removeAttribute('disablePictureInPicture');
      v.disablePictureInPicture = false;
      v.addEventListener('leavepictureinpicture', hideBanner, { once: true });
      await v.requestPictureInPicture();
      showBanner();
    })();
  )JS");

  // Run on primary main frame and any live subframes (for embedded players).
  web_contents->ForEachRenderFrameHost([&js](content::RenderFrameHost* rfh) {
    if (rfh && rfh->IsRenderFrameLive()) {
      rfh->ExecuteJavaScriptInIsolatedWorld(js, base::NullCallback(),
                                            kAveroIsolatedWorldId);
    }
  });
}

void CaptureScreenshot(content::WebContents* web_contents, bool full_page) {
  if (!web_contents) {
    return;
  }
  new AveroScreenshotClient(web_contents, full_page);
}

void BurnSiteData(content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  const GURL url = web_contents->GetLastCommittedURL();
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  std::string domain =
      net::registry_controlled_domains::GetDomainAndRegistry(
          url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  if (domain.empty()) {
    domain = std::string(url.host());
  }
  if (domain.empty()) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile) {
    return;
  }
  auto filter = content::BrowsingDataFilterBuilder::Create(
      content::BrowsingDataFilterBuilder::Mode::kDelete);
  filter->AddRegisterableDomain(domain);
  profile->GetBrowsingDataRemover()->RemoveWithFilter(
      base::Time(), base::Time::Max(),
      content::BrowsingDataRemover::DATA_TYPE_COOKIES |
          content::BrowsingDataRemover::DATA_TYPE_DOM_STORAGE |
          content::BrowsingDataRemover::DATA_TYPE_CACHE,
      content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB,
      std::move(filter));
  web_contents->GetController().Reload(content::ReloadType::BYPASSING_CACHE,
                                       false);
  ShowPageToast(web_contents->GetWeakPtr(),
                "Данные " + domain + " сожжены");
}

std::string GetAntiFingerprintSeed() {
  if (!g_anti_fingerprint.load(std::memory_order_relaxed)) {
    return {};
  }
  return GetSessionAfpSeed();
}

void OpenContainerWindow(Profile* profile) {
  Profile* base = profile ? profile->GetOriginalProfile() : nullptr;
  if (!base) {
    return;
  }
  Profile* container = base->GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUnique("AveroContainer"),
      /*create_if_needed=*/true);
  if (container) {
    chrome::NewEmptyWindow(container);
  }
}

}  // namespace avero
