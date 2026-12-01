// Avero — native WebUI for New Tab Page and Incognito (no browser extension required).
#ifndef CHROME_BROWSER_AVERO_AVERO_NEWTAB_UI_H_
#define CHROME_BROWSER_AVERO_AVERO_NEWTAB_UI_H_

#include <memory>
#include <string_view>

#include "content/public/browser/webui_config.h"

namespace avero {

// Creates a WebUIConfig serving the built-in Avero New Tab Page at
// chrome://<host>/ (used for both new-tab-page and new-tab-page-third-party).
std::unique_ptr<content::WebUIConfig> CreateNewTabUIConfig(
    std::string_view host);

// Creates a WebUIConfig serving the custom Avero Incognito page at
// chrome://newtab/ for off-the-record profiles.
std::unique_ptr<content::WebUIConfig> CreateIncognitoNewTabUIConfig();

}  // namespace avero

#endif  // CHROME_BROWSER_AVERO_AVERO_NEWTAB_UI_H_
