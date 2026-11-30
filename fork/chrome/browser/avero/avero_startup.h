// Avero — startup switches, built-in extensions, and one-color theme generation.
#ifndef CHROME_BROWSER_AVERO_AVERO_STARTUP_H_
#define CHROME_BROWSER_AVERO_AVERO_STARTUP_H_

#include <string>

#include "base/values.h"

namespace base {
class CommandLine;
}  // namespace base

namespace avero {

// Fixed ID of the built-in Avero extension (from "key" in manifest.json).
inline constexpr char kAveroExtensionId[] = "cfmncifkpiepdlopfcoakhdllcfiahin";

// Called in ChromeMainDelegate::BasicStartupComplete() for the browser process.
// Applies privacy & economy switches, copies avero_ext with a fresh launch token,
// generates the one-color Avero Theme, and appends --load-extension.
void ApplyStartupSwitches(base::CommandLine* command_line);

// Per-launch 256-bit hex token known only to the built-in Avero extension.
const std::string& GetSettingsToken();

// Whether the theme prepared for this launch is dark.
bool IsLaunchDark();

// Returns DuckDuckGo URL theme query parameters matching the current launch
// palette (kae, k7, kj, k8, k9, kx, kaa, k21).
std::string GetDuckDuckGoThemeQuery();

// Returns the appearance state dictionary (mode, accent, restart_required, dark, palette).
base::DictValue GetAppearanceStateDict();

// Updates appearance settings (mode, accent) from JSON, saves to profile, and
// regenerates Avero Theme manifest for the next launch.
base::DictValue UpdateAppearanceSettings(const std::string& json);

}  // namespace avero

#endif  // CHROME_BROWSER_AVERO_AVERO_STARTUP_H_
