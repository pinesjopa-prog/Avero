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
#include "base/path_service.h"
#include "base/strings/string_util.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/avero/avero_browser.h"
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
    if (path == "check-ip") {
      StartIpCheck(cb_id, base_profile, /*is_fallback=*/false);
      return;
    }

    std::string result = HandleSettingsCall(base_profile, path, body);
    CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                           base::Value(result));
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
        if (const base::ListValue* assets = rel->FindList("assets")) {
          for (const base::Value& item : *assets) {
            const base::DictValue* asset = item.GetIfDict();
            if (!asset) {
              continue;
            }
            const std::string* name = asset->FindString("name");
            const std::string* url = asset->FindString("browser_download_url");
            if (name && url &&
                base::EndsWith(*name, ".exe",
                               base::CompareCase::INSENSITIVE_ASCII)) {
              download_url = *url;
              break;
            }
          }
        }
        out.Set("ok", true);
        out.Set("tag_name", tag ? *tag : "");
        out.Set("html_url", html_url ? *html_url : "");
        out.Set("download_url", download_url);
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

  std::unique_ptr<network::SimpleURLLoader> update_loader_;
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
