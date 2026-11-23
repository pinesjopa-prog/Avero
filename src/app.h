// Avero — уровень приложения: настройки Chromium, тема, первое окно.
#ifndef AVERO_SRC_APP_H_
#define AVERO_SRC_APP_H_

#include "include/cef_app.h"

class AveroApp : public CefApp, public CefBrowserProcessHandler {
 public:
  AveroApp() = default;

  // Папка профиля (root_cache_path). Задаётся до CefInitialize.
  void SetProfileDir(const CefString& dir) { profile_dir_ = dir; }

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
  CefRefPtr<CefClient> GetDefaultClient() override;

 private:
  CefString profile_dir_;

  IMPLEMENT_REFCOUNTING(AveroApp);
};

#endif  // AVERO_SRC_APP_H_
