// Avero — profile defaults (privacy, DuckDuckGo, economy), engine-level
// tracking parameter stripping, and avero://settings API.
#ifndef CHROME_BROWSER_AVERO_AVERO_BROWSER_H_
#define CHROME_BROWSER_AVERO_AVERO_BROWSER_H_

#include <string>
#include <string_view>

#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"

class Profile;

namespace content {
class NavigationThrottleRegistry;
class WebContents;
}

namespace avero {

// Custom command IDs handled directly by AppMenuModel.
inline constexpr int kCommandTogglePiP = 59001;
inline constexpr int kCommandScreenshotVisible = 59002;
inline constexpr int kCommandScreenshotFull = 59003;

// Applies one-time Avero defaults (DuckDuckGo, privacy, pinned extension,
// economy) and theme color scheme for the given profile.
void InitProfile(Profile* profile);

// Registers the Avero engine-level URL tracking parameter stripper throttle
// on primary main-frame HTTP/HTTPS navigations.
void MaybeAddTrackingThrottle(content::NavigationThrottleRegistry& registry);

// Toggles Picture-in-Picture on the active video in `web_contents` and shows
// an on-page notification banner while PiP is active.
void TogglePictureInPicture(content::WebContents* web_contents);

// Captures a PNG screenshot of the visible area or the entire page and saves
// it into the user's Downloads folder with a toast notification.
void CaptureScreenshot(content::WebContents* web_contents, bool full_page);

// Handles a native WebUI settings IPC call (get, set, ui, bg-image, fonts,
// economy, privacy, restart) and returns a JSON string.
std::string HandleSettingsCall(Profile* profile,
                               std::string_view path,
                               const std::string& json_body);

// Creates a URLLoaderFactory handling
// avero://settings/{get,set,economy,privacy,restart}.
mojo::PendingRemote<network::mojom::URLLoaderFactory>
CreateSettingsURLLoaderFactory(Profile* profile);

}  // namespace avero

#endif  // CHROME_BROWSER_AVERO_AVERO_BROWSER_H_
