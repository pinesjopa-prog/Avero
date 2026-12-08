// Avero — built-in local file previewer (chrome://avero-preview) that opens
// documents (PDF, DOCX, DOC, XLSX, PPTX, ODT, RTF, CSV, TXT, MD, JSON, XML)
// in a dedicated new window with an instant Download prompt.
#ifndef CHROME_BROWSER_AVERO_AVERO_PREVIEW_H_
#define CHROME_BROWSER_AVERO_AVERO_PREVIEW_H_

#include <memory>

#include "content/public/browser/webui_config.h"

namespace content {
class NavigationThrottleRegistry;
}

namespace avero {

inline constexpr char kAveroPreviewHost[] = "avero-preview";

// Enables/disables automatic file preview interception (default true).
void SetFilePreviewEnabled(bool enabled);
bool IsFilePreviewEnabled();

// Registers the Avero file preview NavigationThrottle on primary main-frame
// navigations (file:// and GET http(s)://).
void MaybeAddPreviewThrottle(content::NavigationThrottleRegistry& registry);

// Creates the WebUIConfig serving chrome://avero-preview/ (normal + Incognito).
std::unique_ptr<content::WebUIConfig> CreatePreviewUIConfig();

}  // namespace avero

#endif  // CHROME_BROWSER_AVERO_AVERO_PREVIEW_H_
