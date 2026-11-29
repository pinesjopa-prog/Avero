// Avero — profile defaults (privacy, DuckDuckGo, economy) and avero://settings API.
#ifndef CHROME_BROWSER_AVERO_AVERO_BROWSER_H_
#define CHROME_BROWSER_AVERO_AVERO_BROWSER_H_

#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"

class Profile;

namespace avero {

// Applies one-time Avero defaults (DuckDuckGo, privacy, pinned extension,
// economy) and theme color scheme for the given profile.
void InitProfile(Profile* profile);

// Creates a URLLoaderFactory handling avero://settings/{get,set,economy,restart}.
mojo::PendingRemote<network::mojom::URLLoaderFactory>
CreateSettingsURLLoaderFactory(Profile* profile);

}  // namespace avero

#endif  // CHROME_BROWSER_AVERO_AVERO_BROWSER_H_
