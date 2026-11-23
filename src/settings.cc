#include "src/settings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#if defined(OS_WIN)
#include <windows.h>
#endif

#include "include/base/cef_callback.h"
#include "include/base/cef_logging.h"
#include "include/cef_app.h"
#include "include/cef_id_mappers.h"
#include "include/cef_parser.h"
#include "include/cef_stream.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_byte_read_handler.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"
#include "include/wrapper/cef_stream_resource_handler.h"
#include "src/client.h"
#include "src/economy.h"
#include "src/util.h"

namespace avero {

const char kAveroExtensionId[] = "cfmncifkpiepdlopfcoakhdllcfiahin";

namespace {

constexpr char kSettingsFile[] = "Avero Settings.json";
constexpr char kDefaultAccent[] = "#5b6cff";

#if defined(OS_WIN)
constexpr char kSep = '\\';
#else
constexpr char kSep = '/';
#endif

struct Settings {
  std::string mode = "system";  // system | light | dark
  std::string accent = kDefaultAccent;
};

// ---- Состояние. Задаётся в PrepareSettings до запуска потоков Chromium,
// ---- дальше меняется только в IO-потоке (обработчик avero://settings).
std::string g_root;             // папка профиля (root_cache_path), UTF-8
std::string g_launch_json;      // настройки, с которыми построена тема запуска
std::string g_launch_palette = "{}";  // её цвета для страниц Avero (JSON)
std::string g_settings_json = "{}";  // текущие (сохранённые) настройки
bool g_launch_dark = false;     // тёмная ли тема в этом запуске
std::string g_token;            // ключ запуска (см. SetSettingsToken)
bool g_restart_requested = false;  // только UI-поток

std::string ProfileSubdir() {
  return g_root + kSep + "Default";  // папка профиля Chrome
}

// ---------- Цвета ----------

bool ParseColor(const std::string& s, int rgb[3]) {
  if (s.size() != 7 || s[0] != '#') {
    return false;
  }
  unsigned r, g, b;
  if (std::sscanf(s.c_str() + 1, "%02x%02x%02x", &r, &g, &b) != 3) {
    return false;
  }
  rgb[0] = r;
  rgb[1] = g;
  rgb[2] = b;
  return true;
}

// Оттенок (0–360) и насыщенность (0–1) цвета.
void HueSat(const int rgb[3], double& h, double& s) {
  const double r = rgb[0] / 255.0, g = rgb[1] / 255.0, b = rgb[2] / 255.0;
  const double mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
  const double l = (mx + mn) / 2;
  s = d == 0 ? 0 : d / (1 - std::fabs(2 * l - 1));
  h = 0;
  if (d != 0) {
    if (mx == r) {
      h = std::fmod((g - b) / d, 6.0);
    } else if (mx == g) {
      h = (b - r) / d + 2;
    } else {
      h = (r - g) / d + 4;
    }
    h *= 60;
    if (h < 0) {
      h += 360;
    }
  }
}

// HSL → "[r, g, b]" для манифеста темы. s и l — 0–100.
std::string Hsl(double h, double s, double l) {
  s /= 100;
  l /= 100;
  auto f = [&](double n) {
    const double k = std::fmod(n + h / 30, 12.0);
    const double a = s * std::min(l, 1 - l);
    return static_cast<int>(std::lround(
        255 * (l - a * std::max(-1.0, std::min({k - 3, 9 - k, 1.0})))));
  };
  return "[" + std::to_string(f(0)) + ", " + std::to_string(f(8)) + ", " +
         std::to_string(f(4)) + "]";
}

bool SystemIsDark() {
#if defined(OS_WIN)
  DWORD value = 1, size = sizeof(value);
  if (RegGetValueW(HKEY_CURRENT_USER,
                   L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                   L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value,
                   &size) == ERROR_SUCCESS) {
    return value == 0;
  }
#endif
  return false;
}

bool IsDark(const Settings& s) {
  return s.mode == "dark" || (s.mode == "system" && SystemIsDark());
}

// Палитра «в один цвет» из акцентного цвета: окно, вкладки и панель —
// одного тона; иконки панели — в оттенке акцента. Цвета — "[r, g, b]".
struct Palette {
  std::string base, field, text, muted, icon;
};

Palette MakePalette(const Settings& settings, bool dark) {
  int rgb[3];
  if (!ParseColor(settings.accent, rgb)) {
    ParseColor(kDefaultAccent, rgb);
  }
  double h, sat;
  HueSat(rgb, h, sat);
  // Для серых акцентов — почти без оттенка.
  const double k = std::min(1.0, sat * 1.4);
  if (dark) {
    return {Hsl(h, 24 * k, 15),   // окно, вкладки, панель
            Hsl(h, 20 * k, 22),   // адресная строка
            Hsl(h, 15 * k, 93),   // текст
            Hsl(h, 12 * k, 66),   // неактивные вкладки
            Hsl(h, 70 * k, 80)};  // иконки панели
  }
  return {Hsl(h, 40 * k, 93), Hsl(h, 45 * k, 98), Hsl(h, 30 * k, 14),
          Hsl(h, 14 * k, 40), Hsl(h, 60 * k, 36)};
}

// "[r, g, b]" → "rgb(r, g, b)" для CSS страниц Avero.
std::string Css(const std::string& c) {
  return "rgb(" + c.substr(1, c.size() - 2) + ")";
}

// Тема Chrome «в один цвет» (manifest.json расширения-темы).
std::string ThemeManifest(const Settings& settings, bool dark) {
  const Palette p = MakePalette(settings, dark);
  const std::string &base = p.base, &field = p.field, &text = p.text,
                    &muted = p.muted, &icon = p.icon;
  // Версия меняется вместе с цветами — так Chrome точно перечитывает тему.
  const unsigned hash =
      static_cast<unsigned>(std::hash<std::string>{}(base + icon + field)) % 60000;
  return std::string("{\n") +
         "  \"manifest_version\": 3,\n"
         "  \"name\": \"Avero\",\n"
         "  \"description\": \"Тема Avero (создаётся автоматически из настроек).\",\n"
         "  \"version\": \"1.0." + std::to_string(hash) + "\",\n"
         "  \"theme\": {\n"
         "    \"colors\": {\n"
         "      \"frame\": " + base + ",\n"
         "      \"frame_inactive\": " + base + ",\n"
         "      \"toolbar\": " + base + ",\n"
         "      \"tab_text\": " + text + ",\n"
         "      \"tab_background_text\": " + muted + ",\n"
         "      \"tab_background_text_inactive\": " + muted + ",\n"
         "      \"toolbar_text\": " + text + ",\n"
         "      \"toolbar_button_icon\": " + icon + ",\n"
         "      \"omnibox_background\": " + field + ",\n"
         "      \"omnibox_text\": " + text + ",\n"
         "      \"bookmark_text\": " + text + ",\n"
         "      \"ntp_background\": " + base + ",\n"
         "      \"ntp_text\": " + text + "\n"
         "    }\n"
         "  }\n"
         "}\n";
}

// ---------- Настройки ----------

bool ValidMode(const std::string& m) {
  return m == "system" || m == "light" || m == "dark";
}

std::string ToJson(const Settings& s) {
  CefRefPtr<CefDictionaryValue> d = CefDictionaryValue::Create();
  d->SetString("mode", s.mode);
  d->SetString("accent", s.accent);
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetDictionary(d);
  return CefWriteJSON(v, JSON_WRITER_DEFAULT).ToString();
}

// Разбирает JSON; неизвестные или неверные значения пропускает.
void MergeJson(const std::string& json, Settings& s) {
  CefRefPtr<CefValue> v = CefParseJSON(json, JSON_PARSER_RFC);
  if (!v || v->GetType() != VTYPE_DICTIONARY) {
    return;
  }
  CefRefPtr<CefDictionaryValue> d = v->GetDictionary();
  const std::string mode = d->GetString("mode").ToString();
  if (ValidMode(mode)) {
    s.mode = mode;
  }
  const std::string accent = d->GetString("accent").ToString();
  int unused[3];
  if (ParseColor(accent, unused)) {
    s.accent = accent;
  }
}

std::string ThemeDir() {
  return g_root + kSep + "Avero Theme";
}

// Сохраняет настройки и тему для следующего запуска.
bool SaveSettingsAndTheme(const Settings& s) {
  bool ok = WriteProfileFile(ProfileSubdir(), kSettingsFile, ToJson(s));
  ok = WriteFileUtf8Path(ThemeDir() + kSep + "manifest.json",
                         ThemeManifest(s, IsDark(s))) && ok;
  if (!ok) {
    LOG(WARNING) << "Avero: не удалось сохранить настройки или тему";
  }
  return ok;
}

// Ответ для окна настроек: текущие настройки + нужен ли перезапуск.
std::string StateJson() {
  CefRefPtr<CefValue> v = CefParseJSON(g_settings_json, JSON_PARSER_RFC);
  CefRefPtr<CefDictionaryValue> d = v && v->GetType() == VTYPE_DICTIONARY
                                        ? v->GetDictionary()->Copy(false)
                                        : CefDictionaryValue::Create();
  d->SetBool("restart_required", g_settings_json != g_launch_json);
  d->SetBool("dark", g_launch_dark);
  CefRefPtr<CefValue> palette = CefParseJSON(g_launch_palette, JSON_PARSER_RFC);
  if (palette) {
    d->SetValue("palette", palette);
  }
  CefRefPtr<CefValue> economy = CefParseJSON(EconomyStateJson(), JSON_PARSER_RFC);
  if (economy) {
    d->SetValue("economy", economy);
  }
  CefRefPtr<CefValue> out = CefValue::Create();
  out->SetDictionary(d);
  return CefWriteJSON(out, JSON_WRITER_DEFAULT).ToString();
}

// Перезапуск: штатный выход Chrome (сохраняет вкладки), затем main()
// запускает программу заново (см. RestartRequested).
void RequestRestart() {
  CEF_REQUIRE_UI_THREAD();
  g_restart_requested = true;
  CEF_DECLARE_COMMAND_ID(IDC_EXIT);
  if (CefRefPtr<CefBrowser> b = AveroClient::Get()->AnyBrowser()) {
    b->GetHost()->ExecuteChromeCommand(IDC_EXIT, CEF_WOD_CURRENT_TAB);
  } else {
    CefQuitMessageLoop();
  }
}

// ---------- avero://settings ----------

// Владелец текста ответа: живёт, пока ответ читается.
class OwnedString : public CefBaseRefCounted {
 public:
  explicit OwnedString(std::string s) : data(std::move(s)) {}
  const std::string data;

 private:
  IMPLEMENT_REFCOUNTING(OwnedString);
};

CefRefPtr<CefResourceHandler> Respond(int status,
                                      const std::string& body,
                                      const std::string& origin,
                                      const char* mime = "application/json") {
  CefRefPtr<OwnedString> owned = new OwnedString(body);
  CefRefPtr<CefStreamReader> stream =
      CefStreamReader::CreateForHandler(new CefByteReadHandler(
          reinterpret_cast<const unsigned char*>(owned->data.data()),
          owned->data.size(), owned));
  CefResponse::HeaderMap headers;
  headers.insert(std::make_pair("Cache-Control", "no-store"));
  if (!origin.empty()) {
    headers.insert(std::make_pair("Access-Control-Allow-Origin", origin));
    headers.insert(std::make_pair("Access-Control-Allow-Methods", "POST"));
    headers.insert(std::make_pair("Access-Control-Allow-Headers",
                                  "Content-Type, X-Avero-Token"));
    headers.insert(std::make_pair("Access-Control-Max-Age", "600"));
  }
  return new CefStreamResourceHandler(status, status < 300 ? "OK" : "Error",
                                      mime, headers, stream);
}

std::string PostBody(CefRefPtr<CefRequest> request) {
  std::string body;
  CefRefPtr<CefPostData> post = request->GetPostData();
  if (!post) {
    return body;
  }
  CefPostData::ElementVector elements;
  post->GetElements(elements);
  for (const auto& e : elements) {
    if (e->GetType() != PDE_TYPE_BYTES) {
      continue;
    }
    std::string chunk(e->GetBytesCount(), '\0');
    e->GetBytes(chunk.size(), chunk.data());
    body += chunk;
  }
  return body;
}

const std::string& AllowedOrigin() {
  static const std::string origin =
      std::string("chrome-extension://") + kAveroExtensionId;
  return origin;
}

// Сравнение за постоянное время — чтобы ключ нельзя было подобрать по задержке.
bool TokenMatches(CefRefPtr<CefRequest> request) {
  const std::string got = request->GetHeaderByName("X-Avero-Token").ToString();
  if (g_token.empty() || got.size() != g_token.size()) {
    return false;
  }
  unsigned char diff = 0;
  for (size_t i = 0; i < got.size(); ++i) {
    diff |= static_cast<unsigned char>(got[i] ^ g_token[i]);
  }
  return diff == 0;
}

// Запросы окна настроек (IO-поток). Принимаются только с ключом запуска.
class SettingsSchemeHandlerFactory : public CefSchemeHandlerFactory {
 public:
  CefRefPtr<CefResourceHandler> Create(CefRefPtr<CefBrowser> browser,
                                       CefRefPtr<CefFrame> frame,
                                       const CefString& scheme_name,
                                       CefRefPtr<CefRequest> request) override {
    const std::string& origin = AllowedOrigin();
    const std::string method = request->GetMethod().ToString();
    if (method == "OPTIONS") {
      return Respond(204, std::string(), origin, "text/plain");
    }
    if (method != "POST" || !TokenMatches(request)) {
      return Respond(403, "{\"error\":\"forbidden\"}", std::string());
    }
    const std::string url = request->GetURL().ToString();
    if (url == "avero://settings/get") {
      return Respond(200, StateJson(), origin);
    }
    if (url == "avero://settings/set") {
      Settings s;
      MergeJson(g_settings_json, s);
      MergeJson(PostBody(request), s);
      g_settings_json = ToJson(s);
      SaveSettingsAndTheme(s);  // тема применится после перезапуска
      return Respond(200, StateJson(), origin);
    }
    if (url == "avero://settings/economy") {
      return Respond(200, UpdateEconomy(PostBody(request)), origin);
    }
    if (url == "avero://settings/restart") {
      CefPostTask(TID_UI, base::BindOnce(&RequestRestart));
      return Respond(200, "{\"ok\":true}", origin);
    }
    return Respond(404, "{\"error\":\"not found\"}", origin);
  }

 private:
  IMPLEMENT_REFCOUNTING(SettingsSchemeHandlerFactory);
};

}  // namespace

void SetSettingsToken(const std::string& token) {
  g_token = token;
}

std::string PrepareSettings(const std::string& profile_root) {
  g_root = profile_root;
  Settings s;
  std::string json;
  if (ReadProfileFile(ProfileSubdir(), kSettingsFile, json)) {
    MergeJson(json, s);
  }
  g_settings_json = g_launch_json = ToJson(s);
  g_launch_dark = IsDark(s);
  {
    const Palette p = MakePalette(s, g_launch_dark);
    CefRefPtr<CefDictionaryValue> d = CefDictionaryValue::Create();
    d->SetString("base", Css(p.base));
    d->SetString("field", Css(p.field));
    d->SetString("text", Css(p.text));
    d->SetString("muted", Css(p.muted));
    d->SetString("icon", Css(p.icon));
    CefRefPtr<CefValue> v = CefValue::Create();
    v->SetDictionary(d);
    g_launch_palette = CefWriteJSON(v, JSON_WRITER_DEFAULT).ToString();
  }
  if (!MakeDirs(ThemeDir()) ||
      !WriteFileUtf8Path(ThemeDir() + kSep + "manifest.json",
                         ThemeManifest(s, g_launch_dark))) {
    LOG(WARNING) << "Avero: не удалось создать тему";
    return std::string();
  }
  return ThemeDir();
}

void RegisterAveroScheme(CefRawPtr<CefSchemeRegistrar> registrar) {
  registrar->AddCustomScheme(
      "avero", CEF_SCHEME_OPTION_STANDARD | CEF_SCHEME_OPTION_SECURE |
                   CEF_SCHEME_OPTION_CORS_ENABLED |
                   CEF_SCHEME_OPTION_FETCH_ENABLED);
}

void InitSettings(CefRefPtr<CefRequestContext> context) {
  CEF_REQUIRE_UI_THREAD();
  // Светлые/тёмные меню и страницы Chrome — в тон теме этого запуска.
  // (Только режим, без цвета: цвет задаёт тема Avero.)
  context->SetChromeColorScheme(
      g_launch_dark ? CEF_COLOR_VARIANT_DARK : CEF_COLOR_VARIANT_LIGHT, 0);
  CefRegisterSchemeHandlerFactory("avero", "settings",
                                  new SettingsSchemeHandlerFactory());
}

bool RestartRequested() {
  return g_restart_requested;
}

}  // namespace avero
