#include "src/app.h"

#include <string>
#include <vector>

#include "include/cef_command_line.h"
#include "include/wrapper/cef_helpers.h"
#include "src/browser_window.h"
#include "src/privacy.h"
#include "src/tab_client.h"
#include "src/ui_scheme.h"

namespace {

// Адреса сайтов из командной строки (например, при открытии ссылки из другой программы).
std::vector<std::string> UrlsFromCommandLine(
    CefRefPtr<CefCommandLine> command_line) {
  std::vector<std::string> urls;
  std::vector<CefString> args;
  command_line->GetArguments(args);
  for (const auto& a : args) {
    const std::string s = a.ToString();
    if (s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0) {
      urls.push_back(s);
    }
  }
  const std::string url = command_line->GetSwitchValue("url").ToString();
  if (!url.empty()) {
    urls.push_back(url);
  }
  return urls;
}

}  // namespace

void AveroApp::OnRegisterCustomSchemes(
    CefRawPtr<CefSchemeRegistrar> registrar) {
  // Регистрируется во всех процессах (браузер, рендеры).
  registrar->AddCustomScheme(
      "avero", CEF_SCHEME_OPTION_STANDARD | CEF_SCHEME_OPTION_SECURE |
                   CEF_SCHEME_OPTION_CORS_ENABLED |
                   CEF_SCHEME_OPTION_FETCH_ENABLED);
}

void AveroApp::OnBeforeCommandLineProcessing(
    const CefString& process_type,
    CefRefPtr<CefCommandLine> command_line) {
  if (process_type.empty()) {  // только главный процесс
    avero::ApplyPrivacySwitches(command_line);
  }
}

void AveroApp::OnContextInitialized() {
  CEF_REQUIRE_UI_THREAD();
  avero::RegisterUISchemeHandler();
  BrowserWindow::Create(
      UrlsFromCommandLine(CefCommandLine::GetGlobalCommandLine()));
}

bool AveroApp::OnAlreadyRunningAppRelaunch(
    CefRefPtr<CefCommandLine> command_line,
    const CefString& current_directory) {
  // Повторный запуск Avero: открываем ссылки во вкладках уже запущенного окна.
  CefRefPtr<BrowserWindow> win = BrowserWindow::Get();
  if (!win) {
    BrowserWindow::Create(UrlsFromCommandLine(command_line));
    return true;
  }
  std::vector<std::string> urls = UrlsFromCommandLine(command_line);
  if (urls.empty()) {
    win->NewTab(std::string(), true);
  } else {
    win->OpenUrls(urls);
  }
  return true;
}

CefRefPtr<CefClient> AveroApp::GetDefaultClient() {
  // Для браузеров, которые Chrome создаёт сам.
  return TabClient::Get();
}
