#include "chrome/browser/avero/avero_newtab_ui.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#if BUILDFLAG(IS_WIN)
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#endif
#include "chrome/browser/avero/avero_browser.h"
#include "chrome/browser/avero/avero_music_bridge.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "content/public/common/url_constants.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

namespace avero {

namespace {

constexpr char kReleasesApiUrl[] =
    "https://api.github.com/repos/pinesjopa-prog/Avero/releases/latest";
constexpr char kAllowedReleasePrefix[] =
    "https://github.com/pinesjopa-prog/Avero/releases/download/";

struct UpdateInstallState {
  base::Lock lock;
  std::string stage = "idle";  // idle | downloading | verifying | launching | error
  int percent = 0;
  std::string error;
};

UpdateInstallState& GetUpdateState() {
  static base::NoDestructor<UpdateInstallState> st;
  return *st;
}

void SetUpdateState(std::string stage, int percent, std::string error = "") {
  UpdateInstallState& st = GetUpdateState();
  base::AutoLock lock(st.lock);
  st.stage = std::move(stage);
  st.percent = percent;
  st.error = std::move(error);
}

std::string GetUpdateStateJson() {
  UpdateInstallState& st = GetUpdateState();
  base::DictValue d;
  {
    base::AutoLock lock(st.lock);
    d.Set("stage", st.stage);
    d.Set("percent", st.percent);
    d.Set("error", st.error);
  }
  return base::WriteJson(d).value_or("{\"stage\":\"idle\",\"percent\":0}");
}

std::string ExtractExpectedSha256(const std::string& sums_text,
                                  const std::string& asset_name) {
  for (std::string_view line : base::SplitStringPiece(
           sums_text, "\r\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (line.find(asset_name) == std::string_view::npos) {
      continue;
    }
    const size_t sp = line.find_first_of(" \t");
    if (sp == 64) {
      return base::ToLowerASCII(line.substr(0, 64));
    }
  }
  return {};
}

bool VerifyFileSha256OnPool(const base::FilePath& path,
                            const std::string& expected_hex) {
#if BUILDFLAG(IS_WIN)
  std::string bytes;
  if (!base::ReadFileToString(path, &bytes) || bytes.empty()) {
    return false;
  }
  BCRYPT_ALG_HANDLE alg = nullptr;
  if (::BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr,
                                    0) != 0) {
    return false;
  }
  std::array<uint8_t, 32> digest{};
  NTSTATUS st = ::BCryptHash(
      alg, nullptr, 0,
      reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
      static_cast<ULONG>(bytes.size()), digest.data(),
      static_cast<ULONG>(digest.size()));
  ::BCryptCloseAlgorithmProvider(alg, 0);
  if (st != 0) {
    return false;
  }
  std::string actual = base::ToLowerASCII(base::HexEncode(digest));
  return actual == expected_hex;
#else
  return false;
#endif
}
constexpr char kIpPrimaryUrl[] = "https://ipwho.is/";
constexpr char kIpFallbackUrl[] = "https://api.ipify.org?format=json";

constexpr net::NetworkTrafficAnnotationTag kIpCheckAnnotation =
    net::DefineNetworkTrafficAnnotation("avero_ip_check", R"(
      semantics {
        sender: "Avero New Tab IP Widget"
        description: "Fetches current public IP and country for display on Avero New Tab when enabled by the user."
        trigger: "User enables 'Show my IP on New Tab' in Avero Privacy settings."
        data: "None. No cookies or user identifiers are sent."
        destination: OTHER
        destination_other: "Public IP lookup service - ipwho.is or api.ipify.org"
      }
      policy {
        cookies_allowed: NO
        setting: "Disabled by default; opt-in toggle in Avero Privacy tab."
        policy_exception_justification: "Not applicable for independent fork."
      })");

constexpr net::NetworkTrafficAnnotationTag kUpdateCheckAnnotation =
    net::DefineNetworkTrafficAnnotation("avero_update_check", R"(
      semantics {
        sender: "Avero Update Checker"
        description: "Checks GitHub Releases API for newer versions of Avero."
        trigger: "User clicks 'Check for updates' or periodic 6-hour check on New Tab."
        data: "None. No cookies or user identifiers are sent."
        destination: OTHER
        destination_other: "GitHub Releases API - api.github.com"
      }
      policy {
        cookies_allowed: NO
        setting: "Triggered from Avero New Tab Page."
        policy_exception_justification: "Not applicable for independent fork."
      })");

constexpr auto kAllowedFiles = std::to_array<std::string_view>({
    "newtab.html",
    "newtab.css",
    "newtab.js",
    "incognito.html",
    "incognito.css",
    "incognito.js",
    "vectors.js",
    "backgrounds.js",
    "palette.js",
    "icon.png",
});

std::string NormalizeAssetPath(std::string_view raw_path, bool is_incognito) {
  const size_t cut = raw_path.find_first_of("?#");
  std::string_view p =
      (cut == std::string_view::npos) ? raw_path : raw_path.substr(0, cut);
  while (!p.empty() && p.front() == '/') {
    p.remove_prefix(1);
  }
  if (p.empty() || p == "index.html") {
    return is_incognito ? "incognito.html" : "newtab.html";
  }
  return std::string(p);
}

bool ShouldHandleAsset(bool is_incognito, const std::string& path) {
  const std::string norm = NormalizeAssetPath(path, is_incognito);
  for (std::string_view allowed : kAllowedFiles) {
    if (norm == allowed) {
      return true;
    }
  }
  return false;
}

scoped_refptr<base::RefCountedMemory> ReadAssetFileOnPool(
    const base::FilePath& file_path) {
  std::string data;
  if (!base::ReadFileToString(file_path, &data)) {
    return nullptr;
  }
  return base::MakeRefCounted<base::RefCountedString>(std::move(data));
}

void HandleAssetRequest(bool is_incognito,
                        const std::string& path,
                        content::WebUIDataSource::GotDataCallback callback) {
  const std::string norm = NormalizeAssetPath(path, is_incognito);

  base::FilePath exe_dir;
  base::PathService::Get(base::DIR_EXE, &exe_dir);
  const base::FilePath file_path =
      exe_dir.AppendASCII("avero_ui").AppendASCII(norm);

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ReadAssetFileOnPool, file_path), std::move(callback));
}

class AveroMessageHandler : public content::WebUIMessageHandler {
 public:
  AveroMessageHandler() = default;
  ~AveroMessageHandler() override = default;

  void RegisterMessages() override {
    web_ui()->RegisterMessageCallback(
        "averoCall",
        base::BindRepeating(&AveroMessageHandler::HandleAveroCall,
                            base::Unretained(this)));
  }

  void OnJavascriptDisallowed() override {
    update_loader_.reset();
    ip_loader_.reset();
    weak_factory_.InvalidateWeakPtrs();
  }

 private:
  void HandleAveroCall(const base::ListValue& args) {
    if (args.size() < 2 || !args[0].is_string() || !args[1].is_string()) {
      return;
    }
    AllowJavascript();
    const std::string& cb_id = args[0].GetString();
    const std::string& path = args[1].GetString();
    const std::string body =
        (args.size() >= 3 && args[2].is_string()) ? args[2].GetString() : "";

    Profile* profile = Profile::FromWebUI(web_ui());
    Profile* base_profile = profile ? profile->GetOriginalProfile() : nullptr;

    if (path == "check-update") {
      StartUpdateCheck(cb_id, base_profile);
      return;
    }
    if (path == "install-update") {
      StartInstallUpdate(cb_id, base_profile, body);
      return;
    }
    if (path == "update-progress") {
      CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                             base::Value(GetUpdateStateJson()));
      return;
    }
    if (path == "music-state") {
      FetchMusicStateAsync(base::BindOnce(&AveroMessageHandler::OnAsyncResult,
                                          weak_factory_.GetWeakPtr(), cb_id));
      return;
    }
    if (path == "music-control") {
      std::string action;
      if (std::optional<base::DictValue> d =
              base::JSONReader::ReadDict(body, base::JSON_PARSE_RFC)) {
        if (const std::string* a = d->FindString("action")) {
          action = *a;
        }
      }
      SendMusicControlAsync(
          action, base::BindOnce(&AveroMessageHandler::OnAsyncResult,
                                 weak_factory_.GetWeakPtr(), cb_id));
      return;
    }
    if (path == "music-seek") {
      uint64_t pos = 0;
      if (std::optional<base::DictValue> d =
              base::JSONReader::ReadDict(body, base::JSON_PARSE_RFC)) {
        if (std::optional<double> p = d->FindDouble("positionMs")) {
          if (*p > 0) {
            pos = static_cast<uint64_t>(*p);
          }
        }
      }
      SendMusicSeekAsync(pos, base::BindOnce(&AveroMessageHandler::OnAsyncResult,
                                             weak_factory_.GetWeakPtr(), cb_id));
      return;
    }
    if (path == "check-ip") {
      StartIpCheck(cb_id, base_profile, /*is_fallback=*/false);
      return;
    }

    std::string result = HandleSettingsCall(base_profile, path, body);
    CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                           base::Value(result));
  }

  void OnAsyncResult(const std::string& cb_id, std::string json) {
    if (IsJavascriptAllowed()) {
      CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                             base::Value(std::move(json)));
    }
  }

  void StartUpdateCheck(const std::string& cb_id, Profile* profile) {
    if (!profile) {
      CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                             base::Value("{\"ok\":false,\"status\":0}"));
      return;
    }
    auto req = std::make_unique<network::ResourceRequest>();
    req->url = GURL(kReleasesApiUrl);
    req->method = "GET";
    req->credentials_mode = network::mojom::CredentialsMode::kOmit;
    req->headers.SetHeader("Accept", "application/vnd.github+json");
    req->headers.SetHeader("User-Agent", "Avero-Browser");

    update_loader_ =
        network::SimpleURLLoader::Create(std::move(req), kUpdateCheckAnnotation);
    update_loader_->SetTimeoutDuration(base::Seconds(10));
    update_loader_->SetAllowHttpErrorResults(true);

    auto factory =
        profile->GetDefaultStoragePartition()->GetURLLoaderFactoryForBrowserProcess();
    update_loader_->DownloadToString(
        factory.get(),
        base::BindOnce(&AveroMessageHandler::OnUpdateCheckDone,
                       weak_factory_.GetWeakPtr(), cb_id),
        256 * 1024);
  }

  void OnUpdateCheckDone(const std::string& cb_id,
                         std::optional<std::string> body) {
    int status = 0;
    if (update_loader_ && update_loader_->ResponseInfo() &&
        update_loader_->ResponseInfo()->headers) {
      status = update_loader_->ResponseInfo()->headers->response_code();
    }
    update_loader_.reset();

    base::DictValue out;
    out.Set("status", status);
    out.Set("ok", false);

    if (status == 200 && body.has_value()) {
      if (std::optional<base::DictValue> rel =
              base::JSONReader::ReadDict(*body, base::JSON_PARSE_RFC)) {
        const std::string* tag = rel->FindString("tag_name");
        const std::string* html_url = rel->FindString("html_url");
        std::string download_url = html_url ? *html_url : "";
        std::string asset_name;
        std::string sha256_url;
        if (const base::ListValue* assets = rel->FindList("assets")) {
          for (const base::Value& item : *assets) {
            const base::DictValue* asset = item.GetIfDict();
            if (!asset) {
              continue;
            }
            const std::string* name = asset->FindString("name");
            const std::string* url = asset->FindString("browser_download_url");
            if (!name || !url) {
              continue;
            }
            if (asset_name.empty() &&
                base::EndsWith(*name, ".exe",
                               base::CompareCase::INSENSITIVE_ASCII)) {
              download_url = *url;
              asset_name = *name;
            } else if (*name == "SHA256SUMS.txt") {
              sha256_url = *url;
            }
          }
        }
        out.Set("ok", true);
        out.Set("tag_name", tag ? *tag : "");
        out.Set("html_url", html_url ? *html_url : "");
        out.Set("download_url", download_url);
        out.Set("asset_name", asset_name);
        out.Set("sha256_url", sha256_url);
      }
    }

    if (IsJavascriptAllowed()) {
      CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                             base::Value(base::WriteJson(out).value_or("{}")));
    }
  }

  void StartIpCheck(const std::string& cb_id,
                    Profile* profile,
                    bool is_fallback) {
    if (!profile) {
      if (IsJavascriptAllowed()) {
        CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                               base::Value("{\"ok\":false}"));
      }
      return;
    }
    auto req = std::make_unique<network::ResourceRequest>();
    req->url = GURL(is_fallback ? kIpFallbackUrl : kIpPrimaryUrl);
    req->method = "GET";
    req->credentials_mode = network::mojom::CredentialsMode::kOmit;
    req->headers.SetHeader("Accept", "application/json");
    req->headers.SetHeader("User-Agent", "Avero-Browser");

    ip_loader_ =
        network::SimpleURLLoader::Create(std::move(req), kIpCheckAnnotation);
    ip_loader_->SetTimeoutDuration(base::Seconds(6));
    ip_loader_->SetAllowHttpErrorResults(true);

    auto factory =
        profile->GetDefaultStoragePartition()->GetURLLoaderFactoryForBrowserProcess();
    ip_loader_->DownloadToString(
        factory.get(),
        base::BindOnce(&AveroMessageHandler::OnIpCheckDone,
                       weak_factory_.GetWeakPtr(), cb_id, is_fallback),
        64 * 1024);
  }

  void OnIpCheckDone(const std::string& cb_id,
                     bool is_fallback,
                     std::optional<std::string> body) {
    int status = 0;
    if (ip_loader_ && ip_loader_->ResponseInfo() &&
        ip_loader_->ResponseInfo()->headers) {
      status = ip_loader_->ResponseInfo()->headers->response_code();
    }
    ip_loader_.reset();

    base::DictValue out;
    out.Set("ok", false);

    if (status == 200 && body.has_value()) {
      if (std::optional<base::DictValue> d =
              base::JSONReader::ReadDict(*body, base::JSON_PARSE_RFC)) {
        const std::string* ip = d->FindString("ip");
        const bool api_ok = d->FindBool("success").value_or(true);
        if (api_ok && ip && !ip->empty()) {
          out.Set("ok", true);
          out.Set("ip", *ip);
          if (const std::string* country = d->FindString("country")) {
            out.Set("country", *country);
          }
          if (const std::string* cc = d->FindString("country_code")) {
            out.Set("country_code", *cc);
          }
          if (const std::string* city = d->FindString("city")) {
            out.Set("city", *city);
          }
        }
      }
    }

    if (!out.FindBool("ok").value_or(false) && !is_fallback) {
      Profile* profile = Profile::FromWebUI(web_ui());
      StartIpCheck(cb_id, profile ? profile->GetOriginalProfile() : nullptr,
                   /*is_fallback=*/true);
      return;
    }

    if (IsJavascriptAllowed()) {
      CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                             base::Value(base::WriteJson(out).value_or("{}")));
    }
  }

  void StartInstallUpdate(const std::string& cb_id,
                          Profile* profile,
                          const std::string& json_body) {
    std::optional<base::DictValue> in =
        base::JSONReader::ReadDict(json_body, base::JSON_PARSE_RFC);
    const std::string* dl = in ? in->FindString("download_url") : nullptr;
    const std::string* sha_url = in ? in->FindString("sha256_url") : nullptr;
    const std::string* asset_name = in ? in->FindString("asset_name") : nullptr;
    if (!profile || !dl || !sha_url || !asset_name || asset_name->empty() ||
        !base::StartsWith(*dl, kAllowedReleasePrefix) ||
        !base::StartsWith(*sha_url, kAllowedReleasePrefix)) {
      SetUpdateState("error", 0, "Некорректный адрес обновления");
      CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                             base::Value(GetUpdateStateJson()));
      return;
    }

    SetUpdateState("downloading", 0);
    auto req = std::make_unique<network::ResourceRequest>();
    req->url = GURL(*sha_url);
    req->method = "GET";
    req->credentials_mode = network::mojom::CredentialsMode::kOmit;
    req->headers.SetHeader("User-Agent", "Avero-Browser");

    sums_loader_ =
        network::SimpleURLLoader::Create(std::move(req), kUpdateCheckAnnotation);
    sums_loader_->SetTimeoutDuration(base::Seconds(15));
    auto factory =
        profile->GetDefaultStoragePartition()->GetURLLoaderFactoryForBrowserProcess();
    sums_loader_->DownloadToString(
        factory.get(),
        base::BindOnce(&AveroMessageHandler::OnSha256SumsDownloaded,
                       weak_factory_.GetWeakPtr(), *dl, *asset_name, profile),
        64 * 1024);

    CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                           base::Value(GetUpdateStateJson()));
  }

  void OnSha256SumsDownloaded(std::string dl_url,
                              std::string asset_name,
                              Profile* profile,
                              std::optional<std::string> body) {
    sums_loader_.reset();
    if (!body.has_value() || !profile) {
      SetUpdateState("error", 0, "Не удалось скачать SHA256SUMS.txt");
      return;
    }
    const std::string expected = ExtractExpectedSha256(*body, asset_name);
    if (expected.size() != 64) {
      SetUpdateState("error", 0, "Хэш для установщика не найден");
      return;
    }

    base::FilePath temp_dir;
    base::PathService::Get(base::DIR_TEMP, &temp_dir);
    base::FilePath upd_dir = temp_dir.AppendASCII("AveroUpdate");
    base::CreateDirectory(upd_dir);
    base::FilePath dest = upd_dir.AppendASCII(asset_name);

    auto req = std::make_unique<network::ResourceRequest>();
    req->url = GURL(dl_url);
    req->method = "GET";
    req->credentials_mode = network::mojom::CredentialsMode::kOmit;
    req->headers.SetHeader("User-Agent", "Avero-Browser");

    installer_loader_ =
        network::SimpleURLLoader::Create(std::move(req), kUpdateCheckAnnotation);
    installer_loader_->SetTimeoutDuration(base::Minutes(5));
    installer_loader_->SetOnDownloadProgressCallback(
        base::BindRepeating([](uint64_t current) {
          // Installer is ~150 MB; clamp progress estimate to 1..99%.
          constexpr uint64_t kApproxSize = 156ULL * 1024ULL * 1024ULL;
          int pct = static_cast<int>((current * 100) / kApproxSize);
          SetUpdateState("downloading", std::clamp(pct, 1, 99));
        }));

    auto factory =
        profile->GetDefaultStoragePartition()->GetURLLoaderFactoryForBrowserProcess();
    installer_loader_->DownloadToFile(
        factory.get(),
        base::BindOnce(&AveroMessageHandler::OnInstallerDownloaded,
                       weak_factory_.GetWeakPtr(), expected),
        dest);
  }

  void OnInstallerDownloaded(std::string expected_sha256,
                             base::FilePath path) {
    installer_loader_.reset();
    if (path.empty()) {
      SetUpdateState("error", 0, "Ошибка загрузки установщика");
      return;
    }
    SetUpdateState("verifying", 100);
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&VerifyFileSha256OnPool, path, expected_sha256),
        base::BindOnce(&AveroMessageHandler::OnInstallerVerified,
                       weak_factory_.GetWeakPtr(), path));
  }

  void OnInstallerVerified(base::FilePath path, bool valid) {
    if (!valid) {
      base::ThreadPool::PostTask(
          FROM_HERE, {base::MayBlock()},
          base::BindOnce(base::IgnoreResult(&base::DeleteFile), path));
      SetUpdateState("error", 0, "Ошибка проверки SHA-256");
      return;
    }
    SetUpdateState("launching", 100);
#if BUILDFLAG(IS_WIN)
    ::ShellExecuteW(nullptr, L"open", path.value().c_str(),
                    L"/SILENT /CLOSEAPPLICATIONS /RESTARTAPPLICATIONS",
                    nullptr, SW_SHOWNORMAL);
#endif
  }

  std::unique_ptr<network::SimpleURLLoader> update_loader_;
  std::unique_ptr<network::SimpleURLLoader> sums_loader_;
  std::unique_ptr<network::SimpleURLLoader> installer_loader_;
  std::unique_ptr<network::SimpleURLLoader> ip_loader_;
  base::WeakPtrFactory<AveroMessageHandler> weak_factory_{this};
};

class AveroNewTabUI : public content::WebUIController {
 public:
  AveroNewTabUI(content::WebUI* web_ui, std::string host, bool is_incognito)
      : content::WebUIController(web_ui) {
    Profile* profile = Profile::FromWebUI(web_ui);
    web_ui->AddMessageHandler(std::make_unique<AveroMessageHandler>());
    content::WebUIDataSource* source =
        content::WebUIDataSource::CreateAndAdd(profile, host);

    source->SetRequestFilter(
        base::BindRepeating(&ShouldHandleAsset, is_incognito),
        base::BindRepeating(&HandleAssetRequest, is_incognito));
    source->DisableTrustedTypesCSP();
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ScriptSrc, "script-src 'self';");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::StyleSrc,
        "style-src 'self' 'unsafe-inline';");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ImgSrc,
        "img-src 'self' data: blob: chrome://favicon2;");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ConnectSrc, "connect-src 'self';");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::FormAction,
        "form-action https: http:;");
  }

  ~AveroNewTabUI() override = default;
};

class AveroNewTabUIConfig : public content::WebUIConfig {
 public:
  AveroNewTabUIConfig(std::string_view host, bool allow_off_the_record)
      : content::WebUIConfig(content::kChromeUIScheme, host),
        host_(host),
        allow_off_the_record_(allow_off_the_record) {}
  ~AveroNewTabUIConfig() override = default;

  bool IsWebUIEnabled(content::BrowserContext* browser_context) override {
    Profile* profile = Profile::FromBrowserContext(browser_context);
    if (!profile) {
      return false;
    }
    return allow_off_the_record_ ? true : !profile->IsOffTheRecord();
  }

  std::unique_ptr<content::WebUIController> CreateWebUIController(
      content::WebUI* web_ui,
      const GURL& url) override {
    Profile* profile = Profile::FromWebUI(web_ui);
    const bool is_incognito = profile && profile->IsOffTheRecord();
    return std::make_unique<AveroNewTabUI>(web_ui, host_, is_incognito);
  }

 private:
  std::string host_;
  bool allow_off_the_record_;
};

}  // namespace

std::unique_ptr<content::WebUIConfig> CreateNewTabUIConfig(
    std::string_view host) {
  return std::make_unique<AveroNewTabUIConfig>(host,
                                               /*allow_off_the_record=*/false);
}

std::unique_ptr<content::WebUIConfig> CreateIncognitoNewTabUIConfig() {
  // Serves chrome://newtab for BOTH normal (newtab.html) and Incognito
  // (incognito.html) profiles so direct chrome://newtab navigations never fail.
  return std::make_unique<AveroNewTabUIConfig>(chrome::kChromeUINewTabHost,
                                               /*allow_off_the_record=*/true);
}

}  // namespace avero
