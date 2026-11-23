// Avero — уровень приложения: настройки Chromium, регистрация схемы avero://,
// создание главного окна после инициализации CEF.
#ifndef AVERO_SRC_APP_H_
#define AVERO_SRC_APP_H_

#include "include/cef_app.h"

class AveroApp : public CefApp, public CefBrowserProcessHandler {
 public:
  AveroApp() = default;

  // CefApp
  CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override {
    return this;
  }
  void OnRegisterCustomSchemes(
      CefRawPtr<CefSchemeRegistrar> registrar) override;
  void OnBeforeCommandLineProcessing(
      const CefString& process_type,
      CefRefPtr<CefCommandLine> command_line) override;

  // CefBrowserProcessHandler
  void OnContextInitialized() override;
  bool OnAlreadyRunningAppRelaunch(
      CefRefPtr<CefCommandLine> command_line,
      const CefString& current_directory) override;
  CefRefPtr<CefClient> GetDefaultClient() override;

 private:
  IMPLEMENT_REFCOUNTING(AveroApp);
};

#endif  // AVERO_SRC_APP_H_
