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
}

namespace avero {

// Applies one-time Avero defaults (DuckDuckGo, privacy, pinned extension,
// economy) and theme color scheme for the given profile.
void InitProfile(Profile* profile);

// Registers the Avero engine-level URL tracking parameter stripper throttle
// on primary main-frame HTTP/HTTPS navigations.
void MaybeAddTrackingThrottle(content::NavigationThrottleRegistry& registry);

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
