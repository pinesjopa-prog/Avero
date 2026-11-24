// Avero — точка входа для Linux (используется для разработки и тестов).
#include <X11/Xlib.h>

#include <cstdlib>
#include <unistd.h>
#include <string>
#include <vector>

#include "include/cef_app.h"
#include "include/cef_command_line.h"
#include "src/app.h"
#include "src/economy.h"
#include "src/settings.h"

namespace {

int XErrorHandlerImpl(Display*, XErrorEvent*) {
  return 0;
}
int XIOErrorHandlerImpl(Display*) {
  return 0;
}

std::string ProfileDir() {
  const char* xdg = std::getenv("XDG_CONFIG_HOME");
  const char* home = std::getenv("HOME");
  std::string base = xdg && *xdg ? xdg : std::string(home ? home : "/tmp") + "/.config";
  return base + "/avero";
}

}  // namespace

NO_STACK_PROTECTOR
int main(int argc, char* argv[]) {
  CefMainArgs main_args(argc, argv);
  CefRefPtr<AveroApp> app(new AveroApp);

  // Дочерние процессы (рендеры, GPU и т.д.) запускают тот же файл.
  const int exit_code = CefExecuteProcess(main_args, app.get(), nullptr);
  if (exit_code >= 0) {
    return exit_code;
  }

  XSetErrorHandler(XErrorHandlerImpl);
  XSetIOErrorHandler(XIOErrorHandlerImpl);

  CefRefPtr<CefCommandLine> command_line = CefCommandLine::CreateCommandLine();
  command_line->InitFromArgv(argc, argv);

  CefSettings settings;
#if !defined(CEF_USE_SANDBOX)
  settings.no_sandbox = true;
#endif
  const std::string profile = command_line->HasSwitch("profile-dir")
                                  ? command_line->GetSwitchValue("profile-dir").ToString()
                                  : ProfileDir();
  CefString(&settings.root_cache_path) = profile;
  app->SetProfileDir(profile);
  CefString(&settings.cache_path) = profile;
  settings.persist_session_cookies = true;

  if (!CefInitialize(main_args, settings, app.get(), nullptr)) {
    return CefGetExitCode();
  }
  CefRunMessageLoop();
  avero::ShutdownEconomy();
  CefShutdown();
  if (avero::RestartRequested()) {
    // «Перезапустить» в настройках Avero: запускаем программу заново.
    // Переносим только известные безопасные параметры (белый список), а не
    // всю командную строку: в ней может быть ссылка, составленная так, чтобы
    // часть её выглядела как параметр браузера. Вкладки восстановит сеанс.
    std::vector<std::string> keep = {argv[0]};
    for (const char* name : {"profile-dir", "no-sandbox", "disable-gpu"}) {
      if (!command_line->HasSwitch(name)) {
        continue;
      }
      const std::string value = command_line->GetSwitchValue(name).ToString();
      keep.push_back(std::string("--") + name +
                     (value.empty() ? std::string() : "=" + value));
    }
    std::vector<char*> args;
    for (std::string& a : keep) {
      args.push_back(a.data());
    }
    args.push_back(nullptr);
    execv("/proc/self/exe", args.data());
  }
  return 0;
}
