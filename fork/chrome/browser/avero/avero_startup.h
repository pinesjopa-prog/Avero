// Avero — startup switches, portable mode, and one-color theme generation.
#ifndef CHROME_BROWSER_AVERO_AVERO_STARTUP_H_
#define CHROME_BROWSER_AVERO_AVERO_STARTUP_H_

#include <string>

#include "base/values.h"

namespace base {
class CommandLine;
}  // namespace base

namespace avero {

// Called in ChromeMainDelegate::BasicStartupComplete() for the browser process.
// Applies privacy & economy switches, enables portable mode if marked,
// generates the one-color Avero Theme, and appends --load-extension.
void ApplyStartupSwitches(base::CommandLine* command_line);

// Whether the theme prepared for this launch is dark.
bool IsLaunchDark();

// Returns DuckDuckGo URL theme query parameters matching the current launch
// palette (kae, k7, kj, k8, k9, kx, kaa, k21).
std::string GetDuckDuckGoThemeQuery();

// Returns the appearance state dictionary (mode, accent, force_dark,
// restart_required, dark, palette).
base::DictValue GetAppearanceStateDict();

// Updates appearance settings (mode, accent, force_dark) from JSON, saves to
// profile, and regenerates Avero Theme manifest for the next launch.
base::DictValue UpdateAppearanceSettings(const std::string& json);

}  // namespace avero

#endif  // CHROME_BROWSER_AVERO_AVERO_STARTUP_H_
