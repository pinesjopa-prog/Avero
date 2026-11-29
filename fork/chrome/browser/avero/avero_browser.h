// Avero — profile defaults (privacy, DuckDuckGo, economy), engine-level
// tracking parameter stripping, and avero://settings API.
#ifndef CHROME_BROWSER_AVERO_AVERO_BROWSER_H_
#define CHROME_BROWSER_AVERO_AVERO_BROWSER_H_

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

// Creates a URLLoaderFactory handling
// avero://settings/{get,set,economy,privacy,restart}.
mojo::PendingRemote<network::mojom::URLLoaderFactory>
CreateSettingsURLLoaderFactory(Profile* profile);

}  // namespace avero

#endif  // CHROME_BROWSER_AVERO_AVERO_BROWSER_H_
