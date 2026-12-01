#include "chrome/browser/avero/avero_newtab_ui.h"

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted_memory.h"
#include "base/path_service.h"
#include "base/task/thread_pool.h"
#include "base/values.h"
#include "chrome/browser/avero/avero_browser.h"
#include "chrome/browser/avero/avero_startup.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "content/public/common/url_constants.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"

namespace avero {

namespace {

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
    "token.js",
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
  if (norm == "token.js") {
    std::string js = "const AVERO_TOKEN = '" + GetSettingsToken() + "';\n";
    std::move(callback).Run(
        base::MakeRefCounted<base::RefCountedString>(std::move(js)));
    return;
  }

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
    std::string result =
        HandleSettingsCall(Profile::FromWebUI(web_ui()), path, body);
    CallJavascriptFunction("window.__averoCallback", base::Value(cb_id),
                           base::Value(result));
  }
};

class AveroNewTabUI : public content::WebUIController {
 public:
  AveroNewTabUI(content::WebUI* web_ui, std::string host, bool is_incognito)
      : content::WebUIController(web_ui) {
    Profile* profile = Profile::FromWebUI(web_ui);
    if (!is_incognito) {
      web_ui->AddMessageHandler(std::make_unique<AveroMessageHandler>());
    }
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
        "img-src 'self' data: blob: https: http:;");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ConnectSrc,
        "connect-src 'self' avero: https://api.github.com;");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::FormAction,
        "form-action https: http:;");
  }

  ~AveroNewTabUI() override = default;
};

class AveroNewTabUIConfig : public content::WebUIConfig {
 public:
  AveroNewTabUIConfig(std::string_view host, bool is_incognito)
      : content::WebUIConfig(content::kChromeUIScheme, host),
        host_(host),
        is_incognito_(is_incognito) {}
  ~AveroNewTabUIConfig() override = default;

  bool IsWebUIEnabled(content::BrowserContext* browser_context) override {
    Profile* profile = Profile::FromBrowserContext(browser_context);
    if (!profile) {
      return false;
    }
    return is_incognito_ ? profile->IsOffTheRecord()
                         : !profile->IsOffTheRecord();
  }

  std::unique_ptr<content::WebUIController> CreateWebUIController(
      content::WebUI* web_ui,
      const GURL& url) override {
    return std::make_unique<AveroNewTabUI>(web_ui, host_, is_incognito_);
  }

 private:
  std::string host_;
  bool is_incognito_;
};

}  // namespace

std::unique_ptr<content::WebUIConfig> CreateNewTabUIConfig(
    std::string_view host) {
  return std::make_unique<AveroNewTabUIConfig>(host, /*is_incognito=*/false);
}

std::unique_ptr<content::WebUIConfig> CreateIncognitoNewTabUIConfig() {
  return std::make_unique<AveroNewTabUIConfig>(chrome::kChromeUINewTabHost,
                                               /*is_incognito=*/true);
}

}  // namespace avero
