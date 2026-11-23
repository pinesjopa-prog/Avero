#include "src/app.h"

#include <string>
#include <vector>

#if defined(OS_WIN)
#include <windows.h>
#else
#include <limits.h>
#include <unistd.h>
#endif

#include "include/base/cef_logging.h"
#include "include/cef_browser.h"
#include "include/cef_command_line.h"
#include "include/cef_request_context.h"
#include "include/wrapper/cef_helpers.h"
#include "src/client.h"
#include "src/privacy.h"

namespace {

// Акцентный цвет Avero — из него Chrome строит палитру окна, вкладок и панели.
constexpr cef_color_t kAccentColor = CefColorSetARGB(255, 0x5b, 0x6c, 0xff);

// Папка, где лежит программа (рядом с ней — встроенное расширение avero_ext).
std::string ExeDir() {
#if defined(OS_WIN)
  wchar_t buf[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  std::wstring path(buf, n);
  path = path.substr(0, path.find_last_of(L"\\/"));
  return CefString(path).ToString();
#else
  char buf[PATH_MAX];
  const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  std::string path(buf, n > 0 ? n : 0);
  return path.substr(0, path.find_last_of('/'));
#endif
}

// Есть ли файл (путь в UTF-8; на Windows — через широкие символы).
bool FileExists(const std::string& path) {
#if defined(OS_WIN)
  return GetFileAttributesW(CefString(path).ToWString().c_str()) !=
         INVALID_FILE_ATTRIBUTES;
#else
  return access(path.c_str(), F_OK) == 0;
#endif
}

// Первый адрес сайта из командной строки (например, ссылка из другой программы).
std::string UrlFromCommandLine(CefRefPtr<CefCommandLine> command_line) {
  const std::string url = command_line->GetSwitchValue("url").ToString();
  if (!url.empty()) {
    return url;
  }
  std::vector<CefString> args;
  command_line->GetArguments(args);
  for (const auto& a : args) {
    const std::string s = a.ToString();
    if (s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0) {
      return s;
    }
  }
  return std::string();
}

// Поиск по умолчанию — DuckDuckGo (вместо Google), если пользователь ещё
// не выбрал поисковик сам в настройках.
void SetDefaultSearch(CefRefPtr<CefRequestContext> ctx) {
  const char kPref[] = "default_search_provider_data.template_url_data";
  CefRefPtr<CefValue> current = ctx->GetPreference(kPref);
  if (current && current->GetType() == VTYPE_DICTIONARY &&
      current->GetDictionary()->HasKey("url")) {
    return;  // поисковик уже выбран
  }
  CefRefPtr<CefDictionaryValue> d = CefDictionaryValue::Create();
  d->SetString("short_name", "DuckDuckGo");
  d->SetString("keyword", "duckduckgo.com");
  d->SetString("url", "https://duckduckgo.com/?q={searchTerms}");
  d->SetString("suggestions_url",
               "https://duckduckgo.com/ac/?q={searchTerms}&type=list");
  d->SetString("favicon_url", "https://duckduckgo.com/favicon.ico");
  d->SetString("input_encodings", "UTF-8");
  d->SetBool("safe_for_autoreplace", false);
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetDictionary(d);
  CefString error;
  if (!ctx->CanSetPreference(kPref) || !ctx->SetPreference(kPref, v, error)) {
    LOG(WARNING) << "Не удалось задать поиск по умолчанию: " << error.ToString();
  }
}

}  // namespace

void AveroApp::OnBeforeCommandLineProcessing(
    const CefString& process_type,
    CefRefPtr<CefCommandLine> command_line) {
  if (!process_type.empty()) {
    return;  // только главный процесс
  }
  avero::ApplyPrivacySwitches(command_line);

  // Встроенные расширения: Avero (новая вкладка, очистка ссылок) и
  // блокировщик рекламы и трекеров uBlock Origin Lite (если есть в сборке).
  // Дописываем к расширениям, переданным через --load-extension, если они есть.
#if defined(OS_WIN)
  const std::string dir = ExeDir() + "\\";
#else
  const std::string dir = ExeDir() + "/";
#endif
  std::string list = command_line->GetSwitchValue("load-extension").ToString();
  for (const char* name : {"avero_ext", "avero_ubol"}) {
    if (!FileExists(dir + name + "/manifest.json")) {
      continue;
    }
    list += (list.empty() ? "" : ",") + dir + name;
  }
  command_line->AppendSwitchWithValue("load-extension", list);
}

void AveroApp::OnContextInitialized() {
  CEF_REQUIRE_UI_THREAD();

  // Тема: светлая/тёмная — как в Windows, цвета — от акцентного цвета Avero.
  CefRefPtr<CefRequestContext> ctx = CefRequestContext::GetGlobalContext();
  ctx->SetChromeColorScheme(CEF_COLOR_VARIANT_TONAL_SPOT, kAccentColor);
  SetDefaultSearch(ctx);
  avero::ApplyPrivacyDefaults(ctx);

  std::string url =
      UrlFromCommandLine(CefCommandLine::GetGlobalCommandLine());
  if (url.empty()) {
    url = "chrome://newtab/";  // подменяется страницей Avero
  }

  // Обычное окно Chrome: родные вкладки, адресная строка, расширения.
  CefWindowInfo window_info;
  window_info.runtime_style = CEF_RUNTIME_STYLE_CHROME;
#if defined(OS_WIN)
  window_info.SetAsPopup(nullptr, "Avero");
#endif
  CefBrowserSettings settings;
  CefBrowserHost::CreateBrowser(window_info, AveroClient::Get(), url, settings,
                                nullptr, nullptr);
}

CefRefPtr<CefClient> AveroApp::GetDefaultClient() {
  // Вкладки и окна, которые создаёт сам Chrome (Ctrl+T, Ctrl+N и т.д.).
  return AveroClient::Get();
}
