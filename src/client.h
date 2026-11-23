// Avero — обработчик всех браузеров (вкладок). Окна, вкладки, панель и
// расширения — родные Chrome; здесь только настройка и учёт браузеров.
#ifndef AVERO_SRC_CLIENT_H_
#define AVERO_SRC_CLIENT_H_

#include <vector>

#include "include/cef_client.h"

class AveroClient : public CefClient,
                    public CefLifeSpanHandler,
                    public CefCommandHandler {
 public:
  // Единый экземпляр: его же CEF использует для вкладок, созданных самим Chrome.
  static CefRefPtr<AveroClient> Get();

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefCommandHandler> GetCommandHandler() override { return this; }

  // Любой открытый браузер (для команд Chrome, например выхода) или nullptr.
  CefRefPtr<CefBrowser> AnyBrowser() const {
    return browsers_.empty() ? nullptr : browsers_.front();
  }

  // CefLifeSpanHandler
  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;

  // CefCommandHandler
  bool IsChromeToolbarButtonVisible(
      cef_chrome_toolbar_button_type_t button_type) override;
  bool IsChromePageActionIconVisible(
      cef_chrome_page_action_icon_type_t icon_type) override;

 private:
  AveroClient() = default;

  std::vector<CefRefPtr<CefBrowser>> browsers_;

  IMPLEMENT_REFCOUNTING(AveroClient);
};

#endif  // AVERO_SRC_CLIENT_H_
