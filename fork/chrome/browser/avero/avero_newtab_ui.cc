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
#include "chrome/browser/avero/avero_startup.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"

namespace avero {

namespace {

constexpr auto kAllowedFiles = std::to_array<std::string_view>({
    "newtab.html",
    "newtab.css",
    "newtab.js",
    "vectors.js",
    "backgrounds.js",
    "palette.js",
    "icon.png",
    "token.js",
});

std::string NormalizeAssetPath(std::string_view raw_path) {
  // Strip query string and fragment if present.
  const size_t cut = raw_path.find_first_of("?#");
  std::string_view p = (cut == std::string_view::npos) ? raw_path : raw_path.substr(0, cut);
  while (!p.empty() && p.front() == '/') {
    p.remove_prefix(1);
  }
  if (p.empty() || p == "index.html") {
    return "newtab.html";
  }
  return std::string(p);
}

bool ShouldHandleAsset(const std::string& path) {
  const std::string norm = NormalizeAssetPath(path);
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

void HandleAssetRequest(const std::string& path,
                        content::WebUIDataSource::GotDataCallback callback) {
  const std::string norm = NormalizeAssetPath(path);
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

class AveroNewTabUI : public content::WebUIController {
 public:
  AveroNewTabUI(content::WebUI* web_ui, std::string host)
      : content::WebUIController(web_ui) {
    Profile* profile = Profile::FromWebUI(web_ui);
    content::WebUIDataSource* source =
        content::WebUIDataSource::CreateAndAdd(profile, host);

    source->SetRequestFilter(base::BindRepeating(&ShouldHandleAsset),
                             base::BindRepeating(&HandleAssetRequest));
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
        "connect-src 'self' avero:;");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::FormAction,
        "form-action https: http:;");
  }

  ~AveroNewTabUI() override = default;
};

class AveroNewTabUIConfig : public content::WebUIConfig {
 public:
  explicit AveroNewTabUIConfig(std::string_view host)
      : content::WebUIConfig(content::kChromeUIScheme, host), host_(host) {}
  ~AveroNewTabUIConfig() override = default;

  bool IsWebUIEnabled(content::BrowserContext* browser_context) override {
    Profile* profile = Profile::FromBrowserContext(browser_context);
    return profile && !profile->IsOffTheRecord();
  }

  std::unique_ptr<content::WebUIController> CreateWebUIController(
      content::WebUI* web_ui,
      const GURL& url) override {
    return std::make_unique<AveroNewTabUI>(web_ui, host_);
  }

 private:
  std::string host_;
};

}  // namespace

std::unique_ptr<content::WebUIConfig> CreateNewTabUIConfig(
    std::string_view host) {
  return std::make_unique<AveroNewTabUIConfig>(host);
}

}  // namespace avero
