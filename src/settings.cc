#include "src/settings.h"

#include <cstdio>
#include <string>

#include "include/base/cef_callback.h"
#include "include/base/cef_logging.h"
#include "include/cef_parser.h"
#include "include/cef_stream.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_byte_read_handler.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"
#include "include/wrapper/cef_stream_resource_handler.h"
#include "src/util.h"

namespace avero {

const char kAveroExtensionId[] = "cfmncifkpiepdlopfcoakhdllcfiahin";

namespace {

constexpr char kSettingsFile[] = "Avero Settings.json";
constexpr char kDefaultAccent[] = "#5b6cff";

struct Settings {
  std::string mode = "system";  // system | light | dark
  std::string accent = kDefaultAccent;
};

// Доступ к настройкам — только из UI-потока.
Settings g_settings;
CefRefPtr<CefRequestContext> g_context;

bool ParseColor(const std::string& s, cef_color_t& out) {
  if (s.size() != 7 || s[0] != '#') {
    return false;
  }
  unsigned r, g, b;
  if (std::sscanf(s.c_str() + 1, "%02x%02x%02x", &r, &g, &b) != 3) {
    return false;
  }
  out = CefColorSetARGB(255, r, g, b);
  return true;
}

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
  cef_color_t unused;
  if (ParseColor(accent, unused)) {
    s.accent = accent;
  }
}

// Тема окна Chrome: режим (светлый/тёмный/как в системе) + палитра из акцента.
void ApplyTheme() {
  CEF_REQUIRE_UI_THREAD();
  cef_color_t color;
  if (!ParseColor(g_settings.accent, color)) {
    ParseColor(kDefaultAccent, color);
  }
  const cef_color_variant_t mode = g_settings.mode == "light"  ? CEF_COLOR_VARIANT_LIGHT
                                   : g_settings.mode == "dark" ? CEF_COLOR_VARIANT_DARK
                                                               : CEF_COLOR_VARIANT_SYSTEM;
  // Первый вызов задаёт режим, второй — как акцентный цвет раскрашивает окно.
  g_context->SetChromeColorScheme(mode, color);
  g_context->SetChromeColorScheme(CEF_COLOR_VARIANT_TONAL_SPOT, color);
}

void SaveSettings() {
  if (!WriteProfileFile(g_context->GetCachePath(), kSettingsFile,
                        ToJson(g_settings))) {
    LOG(WARNING) << "Avero: не удалось сохранить настройки";
  }
}

// Новые настройки из окна настроек (UI-поток).
void UpdateSettings(std::string json) {
  MergeJson(json, g_settings);
  SaveSettings();
  ApplyTheme();
}

// Владелец текста ответа: живёт, пока ответ читается.
class OwnedString : public CefBaseRefCounted {
 public:
  explicit OwnedString(std::string s) : data(std::move(s)) {}
  const std::string data;

 private:
  IMPLEMENT_REFCOUNTING(OwnedString);
};

CefRefPtr<CefResourceHandler> JsonResponse(int status,
                                           const std::string& body,
                                           const std::string& origin) {
  CefRefPtr<OwnedString> owned = new OwnedString(body);
  CefRefPtr<CefStreamReader> stream =
      CefStreamReader::CreateForHandler(new CefByteReadHandler(
          reinterpret_cast<const unsigned char*>(owned->data.data()),
          owned->data.size(), owned));
  CefResponse::HeaderMap headers;
  headers.insert(std::make_pair("Cache-Control", "no-store"));
  if (!origin.empty()) {
    headers.insert(std::make_pair("Access-Control-Allow-Origin", origin));
  }
  return new CefStreamResourceHandler(status, status == 200 ? "OK" : "Error",
                                      "application/json", headers, stream);
}

// Ответ на предварительный CORS-запрос: разрешаем только расширение Avero.
CefRefPtr<CefResourceHandler> CorsPreflightResponse(const std::string& origin) {
  CefRefPtr<OwnedString> empty = new OwnedString(std::string());
  CefRefPtr<CefStreamReader> stream = CefStreamReader::CreateForHandler(
      new CefByteReadHandler(nullptr, 0, empty));
  CefResponse::HeaderMap headers;
  headers.insert(std::make_pair("Access-Control-Allow-Origin", origin));
  headers.insert(std::make_pair("Access-Control-Allow-Methods", "POST"));
  headers.insert(std::make_pair("Access-Control-Allow-Headers",
                                "Content-Type, X-Avero-Token"));
  headers.insert(std::make_pair("Access-Control-Max-Age", "600"));
  return new CefStreamResourceHandler(204, "No Content", "text/plain", headers,
                                      stream);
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

// Снимок настроек для ответа /get (запрос приходит не из UI-потока).
std::string g_settings_json = "{}";

const std::string& AllowedOrigin() {
  static const std::string origin =
      std::string("chrome-extension://") + kAveroExtensionId;
  return origin;
}

// Обработка запроса к avero://settings/*. |trusted| — запрос точно от
// расширения Avero (в нём верный ключ текущего запуска).
CefRefPtr<CefResourceHandler> HandleSettingsRequest(
    CefRefPtr<CefRequest> request,
    bool trusted) {
  const std::string& origin = AllowedOrigin();
  if (request->GetMethod().ToString() == "OPTIONS") {
    return CorsPreflightResponse(origin);
  }
  if (!trusted || request->GetMethod().ToString() != "POST") {
    return JsonResponse(403, "{\"error\":\"forbidden\"}", std::string());
  }
  const std::string url = request->GetURL().ToString();
  if (url == "avero://settings/get") {
    return JsonResponse(200, g_settings_json, origin);
  }
  if (url == "avero://settings/set") {
    // Проверяем и применяем в UI-потоке; отвечаем тем, что получится.
    Settings s;
    MergeJson(g_settings_json, s);
    MergeJson(PostBody(request), s);
    g_settings_json = ToJson(s);
    CefPostTask(TID_UI, base::BindOnce(&UpdateSettings, g_settings_json));
    return JsonResponse(200, g_settings_json, origin);
  }
  return JsonResponse(404, "{\"error\":\"not found\"}", origin);
}

// Ключ текущего запуска (см. SetSettingsToken). Задаётся до запуска потоков.
std::string g_token;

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

class SettingsSchemeHandlerFactory : public CefSchemeHandlerFactory {
 public:
  CefRefPtr<CefResourceHandler> Create(CefRefPtr<CefBrowser> browser,
                                       CefRefPtr<CefFrame> frame,
                                       const CefString& scheme_name,
                                       CefRefPtr<CefRequest> request) override {
    return HandleSettingsRequest(request, TokenMatches(request));
  }

 private:
  IMPLEMENT_REFCOUNTING(SettingsSchemeHandlerFactory);
};

}  // namespace

void SetSettingsToken(const std::string& token) {
  g_token = token;
}

void RegisterAveroScheme(CefRawPtr<CefSchemeRegistrar> registrar) {
  registrar->AddCustomScheme(
      "avero", CEF_SCHEME_OPTION_STANDARD | CEF_SCHEME_OPTION_SECURE |
                   CEF_SCHEME_OPTION_CORS_ENABLED |
                   CEF_SCHEME_OPTION_FETCH_ENABLED);
}

void InitSettings(CefRefPtr<CefRequestContext> context) {
  CEF_REQUIRE_UI_THREAD();
  g_context = context;
  std::string json;
  if (ReadProfileFile(context->GetCachePath(), kSettingsFile, json)) {
    MergeJson(json, g_settings);
  }
  g_settings_json = ToJson(g_settings);
  ApplyTheme();
  CefRegisterSchemeHandlerFactory("avero", "settings",
                                  new SettingsSchemeHandlerFactory());
}

}  // namespace avero
