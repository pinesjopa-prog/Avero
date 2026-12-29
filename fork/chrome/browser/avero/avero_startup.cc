#include "chrome/browser/avero/avero_startup.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/process/process.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_switches.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "chrome/install_static/install_util.h"
#endif

namespace avero {

namespace {

constexpr char kSettingsFile[] = "Avero Settings.json";
constexpr char kDefaultAccent[] = "#5b6cff";
constexpr char kDiskCacheSize[] = "268435456";  // 256 MB

struct AppearanceSettings {
  std::string mode = "system";  // system | light | dark
  std::string accent = kDefaultAccent;
  bool force_dark = false;
};

struct State {
  base::FilePath profile_root;
  std::string launch_json;
  std::string settings_json;
  base::DictValue launch_palette;
  std::string ddg_theme_query;
  bool launch_dark = false;
};

State& GetState() {
  static base::NoDestructor<State> state;
  return *state;
}

bool HexByte(std::string_view s, size_t pos, int& out) {
  uint32_t val = 0;
  if (!base::HexStringToUInt(s.substr(pos, 2), &val)) {
    return false;
  }
  out = static_cast<int>(val);
  return true;
}

bool ParseColor(std::string_view s, std::array<int, 3>& rgb) {
  if (s.size() != 7 || s[0] != '#') {
    return false;
  }
  return HexByte(s, 1, rgb[0]) && HexByte(s, 3, rgb[1]) &&
         HexByte(s, 5, rgb[2]);
}

void HueSat(const std::array<int, 3>& rgb, double& h, double& s) {
  const double r = rgb[0] / 255.0;
  const double g = rgb[1] / 255.0;
  const double b = rgb[2] / 255.0;
  const double mx = std::max({r, g, b});
  const double mn = std::min({r, g, b});
  const double d = mx - mn;
  const double l = (mx + mn) / 2.0;
  s = d == 0.0 ? 0.0 : d / (1.0 - std::fabs(2.0 * l - 1.0));
  h = 0.0;
  if (d != 0.0) {
    if (mx == r) {
      h = std::fmod((g - b) / d, 6.0);
    } else if (mx == g) {
      h = (b - r) / d + 2.0;
    } else {
      h = (r - g) / d + 4.0;
    }
    h *= 60.0;
    if (h < 0.0) {
      h += 360.0;
    }
  }
}

std::string Hsl(double h, double s, double l) {
  s /= 100.0;
  l /= 100.0;
  auto f = [&](double n) {
    const double k = std::fmod(n + h / 30.0, 12.0);
    const double a = s * std::min(l, 1.0 - l);
    return static_cast<int>(std::lround(
        255.0 * (l - a * std::max(-1.0, std::min({k - 3.0, 9.0 - k, 1.0})))));
  };
  return "[" + base::NumberToString(f(0)) + ", " +
         base::NumberToString(f(8)) + ", " + base::NumberToString(f(4)) + "]";
}

bool SystemIsDark() {
#if BUILDFLAG(IS_WIN)
  DWORD value = 1;
  DWORD size = sizeof(value);
  if (RegGetValueW(
          HKEY_CURRENT_USER,
          L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
          L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value,
          &size) == ERROR_SUCCESS) {
    return value == 0;
  }
#endif
  return false;
}

bool IsDark(const AppearanceSettings& s) {
  return s.mode == "dark" || (s.mode == "system" && SystemIsDark());
}

struct Palette {
  std::string base, field, text, muted, icon;
};

Palette MakePalette(const AppearanceSettings& settings, bool dark) {
  std::array<int, 3> rgb = {};
  if (!ParseColor(settings.accent, rgb)) {
    ParseColor(kDefaultAccent, rgb);
  }
  double h = 0.0, sat = 0.0;
  HueSat(rgb, h, sat);
  const double k = std::min(1.0, sat * 1.4);
  if (dark) {
    return {Hsl(h, 24 * k, 15), Hsl(h, 20 * k, 22), Hsl(h, 15 * k, 93),
            Hsl(h, 12 * k, 66), Hsl(h, 70 * k, 80)};
  }
  return {Hsl(h, 40 * k, 93), Hsl(h, 45 * k, 98), Hsl(h, 30 * k, 14),
          Hsl(h, 14 * k, 40), Hsl(h, 60 * k, 36)};
}

std::string Css(const std::string& c) {
  return "rgb(" + c.substr(1, c.size() - 2) + ")";
}

// Converts "[r, g, b]" produced by Hsl() into lowercase 6-digit hex "rrggbb".
std::string RgbBracketToHex(std::string_view c) {
  if (c.size() < 7 || c.front() != '[' || c.back() != ']') {
    return "1b1b1f";
  }
  std::string_view inner = c.substr(1, c.size() - 2);
  std::array<int, 3> rgb = {0, 0, 0};
  size_t pos = 0;
  for (int i = 0; i < 3; ++i) {
    size_t comma = inner.find(',', pos);
    std::string_view part = (comma == std::string_view::npos)
                                ? inner.substr(pos)
                                : inner.substr(pos, comma - pos);
    int v = 0;
    base::StringToInt(base::TrimWhitespaceASCII(part, base::TRIM_ALL), &v);
    rgb[i] = std::clamp(v, 0, 255);
    if (comma == std::string_view::npos) {
      break;
    }
    pos = comma + 1;
  }
  constexpr std::string_view kHex = "0123456789abcdef";
  std::string out(6, '0');
  for (size_t i = 0; i < 3; ++i) {
    out[i * 2] = kHex[static_cast<size_t>((rgb[i] >> 4) & 0xF)];
    out[i * 2 + 1] = kHex[static_cast<size_t>(rgb[i] & 0xF)];
  }
  return out;
}

std::string ThemeManifest(const AppearanceSettings& settings, bool dark) {
  const Palette p = MakePalette(settings, dark);
  const unsigned hash =
      static_cast<unsigned>(
          std::hash<std::string>{}(p.base + p.icon + p.field)) %
      60000;
  return std::string("{\n") +
         "  \"manifest_version\": 3,\n"
         "  \"name\": \"Avero\",\n"
         "  \"description\": \"Avero Theme\",\n"
         "  \"version\": \"1.0." + base::NumberToString(hash) + "\",\n"
         "  \"theme\": {\n"
         "    \"colors\": {\n"
         "      \"frame\": " + p.base + ",\n"
         "      \"frame_inactive\": " + p.base + ",\n"
         "      \"toolbar\": " + p.base + ",\n"
         "      \"tab_text\": " + p.text + ",\n"
         "      \"tab_background_text\": " + p.muted + ",\n"
         "      \"tab_background_text_inactive\": " + p.muted + ",\n"
         "      \"toolbar_text\": " + p.text + ",\n"
         "      \"toolbar_button_icon\": " + p.icon + ",\n"
         "      \"omnibox_background\": " + p.field + ",\n"
         "      \"omnibox_text\": " + p.text + ",\n"
         "      \"bookmark_text\": " + p.text + ",\n"
         "      \"ntp_background\": " + p.base + ",\n"
         "      \"ntp_text\": " + p.text + "\n"
         "    }\n"
         "  }\n"
         "}\n";
}

bool ValidMode(std::string_view m) {
  return m == "system" || m == "light" || m == "dark";
}

std::string SettingsToJson(const AppearanceSettings& s) {
  base::DictValue d;
  d.Set("mode", s.mode);
  d.Set("accent", s.accent);
  d.Set("force_dark", s.force_dark);
  return base::WriteJson(d).value_or("{}");
}

void MergeJson(std::string_view json, AppearanceSettings& s) {
  std::optional<base::DictValue> d =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!d) {
    return;
  }
  if (const std::string* mode = d->FindString("mode")) {
    if (ValidMode(*mode)) {
      s.mode = *mode;
    }
  }
  if (const std::string* accent = d->FindString("accent")) {
    std::array<int, 3> unused = {};
    if (ParseColor(*accent, unused)) {
      s.accent = base::ToLowerASCII(*accent);
    }
  }
  if (std::optional<bool> fd = d->FindBool("force_dark")) {
    s.force_dark = *fd;
  }
}

base::FilePath ResolveProfileRoot(const base::CommandLine* command_line) {
  base::FilePath user_data_dir =
      command_line->GetSwitchValuePath(switches::kUserDataDir);
  if (!user_data_dir.empty()) {
    return user_data_dir;
  }
#if BUILDFLAG(IS_WIN)
  base::FilePath local_app_data;
  if (base::PathService::Get(base::DIR_LOCAL_APP_DATA, &local_app_data)) {
    return local_app_data
        .Append(install_static::GetChromeInstallSubDirectory())
        .Append(chrome::kUserDataDirname);
  }
#endif
  return base::FilePath();
}

base::FilePath ThemeDir(const base::FilePath& root) {
  return root.AppendASCII("Avero Theme");
}

base::FilePath SettingsPath(const base::FilePath& root) {
  return root.AppendASCII("Default").AppendASCII(kSettingsFile);
}

// Writes `content` to `path` only when the existing file differs, using an
// atomic temp-file + ReplaceFile swap to eliminate startup races when multiple
// Avero processes launch concurrently.
bool WriteFileIfChangedAtomic(const base::FilePath& path,
                              const std::string& content) {
  std::string existing;
  if (base::ReadFileToString(path, &existing) && existing == content) {
    return true;
  }
  const std::string suffix =
      ".tmp." + base::NumberToString(base::GetCurrentProcId());
  const base::FilePath tmp = path.AddExtensionASCII(suffix);
  if (!base::WriteFile(tmp, content)) {
    return false;
  }
  if (!base::ReplaceFile(tmp, path, nullptr)) {
    base::DeleteFile(tmp);
    return base::WriteFile(path, content);
  }
  return true;
}

void SaveSettingsAndTheme(const base::FilePath& root,
                          const AppearanceSettings& s) {
  if (root.empty()) {
    return;
  }
  const base::FilePath settings_path = SettingsPath(root);
  base::CreateDirectory(settings_path.DirName());
  WriteFileIfChangedAtomic(settings_path, SettingsToJson(s));

  const base::FilePath theme_dir = ThemeDir(root);
  base::CreateDirectory(theme_dir);
  WriteFileIfChangedAtomic(theme_dir.AppendASCII("manifest.json"),
                           ThemeManifest(s, IsDark(s)));
}

void ApplyPrivacyAndEconomySwitches(base::CommandLine* command_line) {
  // Keep Chromium Component Updater enabled so CRLSet (revoked certificates),
  // Certificate Transparency logs, and Widevine CDM stay up to date.
  command_line->AppendSwitch("disable-breakpad");
  command_line->AppendSwitch("disable-domain-reliability");
  command_line->AppendSwitch("no-pings");
  command_line->AppendSwitch("no-default-browser-check");
  command_line->AppendSwitch("no-first-run");

  if (!command_line->HasSwitch("disk-cache-size")) {
    command_line->AppendSwitchASCII("disk-cache-size", kDiskCacheSize);
  }

  std::string features = command_line->GetSwitchValueASCII("disable-features");
  if (!features.empty()) {
    features += ",";
  }
  features +=
      "OptimizationHints,OptimizationGuideModelDownloading,"
      "OptimizationHintsFetching,MediaRouter,DialMediaRouteProvider,"
      "InterestFeedContentSuggestions,Translate,"
      "AutofillServerCommunication,PrivacySandboxSettings4,"
      "BrowsingTopics,Fledge,AttributionReportingCrossAppWeb,"
      "NetworkTimeServiceQuerying,NtpFooter,"
      "Prerender2,Prerender2FallbackPrefetchSpecRules,"
      "NavigationPredictor,SpeculationRulesPrefetchFuture";
  command_line->RemoveSwitch("disable-features");
  command_line->AppendSwitchASCII("disable-features", features);

  // Resource economy: limit BackForwardCache to 1-2 pages and throttle
  // background timers aggressively after 60s without breaking audio/WebSockets.
  std::string enabled = command_line->GetSwitchValueASCII("enable-features");
  if (!enabled.empty()) {
    enabled += ",";
  }
  enabled +=
      "BackForwardCache:cache_size/2/foreground_cache_size/1,"
      "IntensiveWakeUpThrottling:grace_period_seconds/60";
  command_line->RemoveSwitch("enable-features");
  command_line->AppendSwitchASCII("enable-features", enabled);
}

}  // namespace

void ApplyStartupSwitches(base::CommandLine* command_line) {
  if (!command_line || command_line->HasSwitch("type")) {
    return;  // browser process only
  }

  ApplyPrivacyAndEconomySwitches(command_line);

  base::FilePath exe_dir;
  base::PathService::Get(base::DIR_EXE, &exe_dir);

  // Portable mode: if avero_portable.txt sits next to Avero.exe, store the
  // profile in <exe_dir>\User Data unless --user-data-dir is explicitly given.
  if (!command_line->HasSwitch("user-data-dir") &&
      base::PathExists(exe_dir.AppendASCII("avero_portable.txt"))) {
    command_line->AppendSwitchPath("user-data-dir",
                                   exe_dir.AppendASCII("User Data"));
  }

  State& st = GetState();
  st.profile_root = ResolveProfileRoot(command_line);

  // Clean up legacy Avero Extension folder from profile if present.
  if (!st.profile_root.empty()) {
    const base::FilePath legacy_ext =
        st.profile_root.AppendASCII("Avero Extension");
    if (base::PathExists(legacy_ext)) {
      base::DeletePathRecursively(legacy_ext);
    }
  }

  // Prepare one-color Avero Theme from saved settings.
  AppearanceSettings s;
  std::string saved_json;
  if (!st.profile_root.empty() &&
      base::ReadFileToString(SettingsPath(st.profile_root), &saved_json)) {
    MergeJson(saved_json, s);
  }
  st.settings_json = st.launch_json = SettingsToJson(s);
  st.launch_dark = IsDark(s);
  if (s.force_dark) {
    std::string enabled = command_line->GetSwitchValueASCII("enable-features");
    if (!enabled.empty()) {
      enabled += ",";
    }
    enabled += "WebContentsForceDark";
    command_line->RemoveSwitch("enable-features");
    command_line->AppendSwitchASCII("enable-features", enabled);
  }
  {
    const Palette p = MakePalette(s, st.launch_dark);
    st.launch_palette.clear();
    st.launch_palette.Set("base", Css(p.base));
    st.launch_palette.Set("field", Css(p.field));
    st.launch_palette.Set("text", Css(p.text));
    st.launch_palette.Set("muted", Css(p.muted));
    st.launch_palette.Set("icon", Css(p.icon));

    const std::string bg = RgbBracketToHex(p.base);
    const std::string field = RgbBracketToHex(p.field);
    const std::string text = RgbBracketToHex(p.text);
    const std::string muted = RgbBracketToHex(p.muted);
    const std::string accent = RgbBracketToHex(p.icon);
    st.ddg_theme_query =
        std::string("kae=") + (st.launch_dark ? "d" : "-1") +
        "&k7=" + bg + "&kj=" + field + "&k8=" + text +
        "&k9=" + accent + "&kx=" + muted + "&kaa=" + muted +
        "&k21=" + field;
  }

  base::FilePath theme_dir;
  if (!st.profile_root.empty()) {
    theme_dir = ThemeDir(st.profile_root);
    if (!base::CreateDirectory(theme_dir) ||
        !WriteFileIfChangedAtomic(theme_dir.AppendASCII("manifest.json"),
                                  ThemeManifest(s, st.launch_dark))) {
      LOG(WARNING) << "Avero: failed to write Avero Theme manifest";
      theme_dir.clear();
    }
  }

  // Append built-in uBlock Origin Lite and Avero Theme to --load-extension.
  // Avero New Tab & settings are native WebUI (no extension required).
  base::FilePath::StringType ext_list =
      command_line->GetSwitchValueNative("load-extension");
  const std::array<base::FilePath, 2> candidates = {
      exe_dir.AppendASCII("avero_ubol"), theme_dir};
  for (const base::FilePath& ext : candidates) {
    if (ext.empty() || !base::PathExists(ext.AppendASCII("manifest.json"))) {
      continue;
    }
    if (!ext_list.empty()) {
#if BUILDFLAG(IS_WIN)
      ext_list += L",";
#else
      ext_list += ",";
#endif
    }
    ext_list += ext.value();
  }
  if (!ext_list.empty()) {
    command_line->RemoveSwitch("load-extension");
    command_line->AppendSwitchNative("load-extension", ext_list);
  }
}

bool IsLaunchDark() {
  return GetState().launch_dark;
}

std::string GetDuckDuckGoThemeQuery() {
  return GetState().ddg_theme_query;
}

base::DictValue GetAppearanceStateDict() {
  const State& st = GetState();
  base::DictValue out =
      base::JSONReader::ReadDict(st.settings_json, base::JSON_PARSE_RFC)
          .value_or(base::DictValue());
  out.Set("restart_required", st.settings_json != st.launch_json);
  out.Set("dark", st.launch_dark);
  out.Set("palette", st.launch_palette.Clone());
  return out;
}

base::DictValue UpdateAppearanceSettings(const std::string& json) {
  State& st = GetState();
  AppearanceSettings s;
  MergeJson(st.settings_json, s);
  MergeJson(json, s);
  st.settings_json = SettingsToJson(s);
  SaveSettingsAndTheme(st.profile_root, s);
  return GetAppearanceStateDict();
}

}  // namespace avero
