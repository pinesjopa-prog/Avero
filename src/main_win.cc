// Avero — точка входа для Windows.
// С песочницей (по умолчанию) код собирается в Avero.dll и запускается через
// Avero.exe (bootstrap.exe из CEF), который вызывает RunWinMain.
#include <windows.h>

#include <shlobj.h>

#include <string>

#include "include/cef_app.h"
#include "include/cef_command_line.h"
#include "include/cef_sandbox_win.h"
#include "include/cef_version_info.h"
#include "src/app.h"

namespace {

// %LOCALAPPDATA%\Avero\User Data — профиль: вкладки, cookies, расширения.
std::wstring ProfileDir() {
  PWSTR local = nullptr;
  std::wstring dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr,
                                     &local))) {
    dir = std::wstring(local) + L"\\Avero\\User Data";
    CoTaskMemFree(local);
  }
  return dir;
}

int RunMain(HINSTANCE hInstance, void* sandbox_info) {
  CefMainArgs main_args(hInstance);
  CefRefPtr<AveroApp> app(new AveroApp);

  const int exit_code = CefExecuteProcess(main_args, app.get(), sandbox_info);
  if (exit_code >= 0) {
    return exit_code;
  }

  CefRefPtr<CefCommandLine> command_line = CefCommandLine::CreateCommandLine();
  command_line->InitFromString(::GetCommandLineW());

  CefSettings settings;
  if (!sandbox_info) {
    settings.no_sandbox = true;
  }
  const std::wstring profile =
      command_line->HasSwitch("profile-dir")
          ? command_line->GetSwitchValue("profile-dir").ToWString()
          : ProfileDir();
  CefString(&settings.root_cache_path) = profile;
  app->SetProfileDir(profile);
  CefString(&settings.cache_path) = profile;
  settings.persist_session_cookies = true;

  if (!CefInitialize(main_args, settings, app.get(), sandbox_info)) {
    return CefGetExitCode();
  }
  CefRunMessageLoop();
  CefShutdown();
  return 0;
}

}  // namespace

#if defined(CEF_USE_BOOTSTRAP)

CEF_BOOTSTRAP_EXPORT int RunWinMain(HINSTANCE hInstance,
                                    LPWSTR lpCmdLine,
                                    int nCmdShow,
                                    void* sandbox_info,
                                    cef_version_info_t* /*version_info*/) {
  return RunMain(hInstance, sandbox_info);
}

#else  // !defined(CEF_USE_BOOTSTRAP)

int APIENTRY wWinMain(HINSTANCE hInstance,
                      HINSTANCE hPrevInstance,
                      LPWSTR lpCmdLine,
                      int nCmdShow) {
  void* sandbox_info = nullptr;
#if defined(CEF_USE_SANDBOX)
  CefScopedSandboxInfo scoped_sandbox;
  sandbox_info = scoped_sandbox.sandbox_info();
#endif
  return RunMain(hInstance, sandbox_info);
}

#endif  // !defined(CEF_USE_BOOTSTRAP)
