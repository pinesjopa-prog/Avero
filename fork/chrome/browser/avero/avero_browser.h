// Avero — profile defaults (privacy, DuckDuckGo, economy), engine-level
// tracking parameter stripping, PiP/screenshots, and native WebUI settings IPC.
#ifndef CHROME_BROWSER_AVERO_AVERO_BROWSER_H_
#define CHROME_BROWSER_AVERO_AVERO_BROWSER_H_

#include <string>
#include <string_view>

class GURL;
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
inline constexpr int kCommandBurnSiteData = 59004;

// Applies one-time Avero defaults (DuckDuckGo, privacy, economy) and theme
// color scheme for the given profile.
void InitProfile(Profile* profile);

// Returns whether closing the last tab in a normal window should open a fresh
// New Tab Page instead of closing the browser window (default true).
bool ShouldKeepWindowOpenOnLastTab();

// Returns true if `url` is one of Avero's New Tab Page URLs.
bool IsAveroNewTabUrl(const GURL& url);

// Registers the Avero engine-level URL tracking parameter stripper & search
// theming throttle on primary main-frame HTTP/HTTPS navigations.
void MaybeAddTrackingThrottle(content::NavigationThrottleRegistry& registry);

// Toggles Picture-in-Picture on the active video in `web_contents` and shows
// an on-page notification banner while PiP is active.
void TogglePictureInPicture(content::WebContents* web_contents);

// Captures a PNG screenshot of the visible area or the entire page and saves
// it into the user's Downloads folder with a toast notification.
void CaptureScreenshot(content::WebContents* web_contents, bool full_page);

// Deletes cookies, DOM storage, and HTTP cache strictly for the active tab's
// registrable domain, then reloads the tab bypassing cache.
void BurnSiteData(content::WebContents* web_contents);

// Handles a native WebUI settings IPC call (get, set, ui, bg-image, fonts,
// economy, privacy, restart) and returns a JSON string.
std::string HandleSettingsCall(Profile* profile,
                               std::string_view path,
                               const std::string& json_body);

}  // namespace avero

#endif  // CHROME_BROWSER_AVERO_AVERO_BROWSER_H_
