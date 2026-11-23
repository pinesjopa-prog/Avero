// Avero — точка входа для Windows.
// С песочницей (по умолчанию) код собирается в Avero.dll и запускается через
// Avero.exe (bootstrap.exe из CEF), который вызывает RunWinMain.
#include <windows.h>

#include <shellapi.h>
#include <shlobj.h>

#include <string>

#include "include/cef_app.h"
#include "include/cef_command_line.h"
#include "include/cef_sandbox_win.h"
#include "include/cef_version_info.h"
#include "src/app.h"
#include "src/economy.h"
#include "src/settings.h"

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
  avero::ShutdownEconomy();
  CefShutdown();
  if (avero::RestartRequested()) {
    // «Перезапустить» в настройках Avero: запускаем Avero.exe заново
    // с той же командной строкой (CefShutdown уже освободил профиль).
    // Те же параметры, но без адресов (вкладки восстановит сеанс).
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\"";
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(::GetCommandLineW(), &argc)) {
      for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a.rfind(L"--", 0) == 0) {
          cmd += L" \"" + a + L"\"";
        }
      }
      LocalFree(argv);
    }
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    if (CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       nullptr, &si, &pi)) {
      CloseHandle(pi.hThread);
      CloseHandle(pi.hProcess);
    }
  }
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
