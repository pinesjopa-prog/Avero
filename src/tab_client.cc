#include "src/tab_client.h"

#include "include/cef_id_mappers.h"
#include "include/wrapper/cef_helpers.h"
#include "src/browser_window.h"

namespace {

CefRefPtr<BrowserWindow> Win() {
  return BrowserWindow::Get();
}

}  // namespace

// ============================== TabClient ==================================

CefRefPtr<TabClient> TabClient::Get() {
  static CefRefPtr<TabClient> instance(new TabClient());
  return instance;
}

void TabClient::OnAddressChange(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                const CefString& url) {
  if (frame->IsMain() && Win()) {
    Win()->OnTabAddressChange(browser, url.ToString());
  }
}

void TabClient::OnTitleChange(CefRefPtr<CefBrowser> browser,
                              const CefString& title) {
  if (Win()) {
    Win()->OnTabTitleChange(browser, title.ToString());
  }
}

void TabClient::OnFaviconURLChange(CefRefPtr<CefBrowser> browser,
                                   const std::vector<CefString>& icon_urls) {
  if (Win()) {
    Win()->OnTabFaviconChange(
        browser, icon_urls.empty() ? std::string() : icon_urls[0].ToString());
  }
}

void TabClient::OnFullscreenModeChange(CefRefPtr<CefBrowser> browser,
                                       bool fullscreen) {
  if (Win()) {
    Win()->OnTabFullscreen(browser, fullscreen);
  }
}

void TabClient::OnLoadingStateChange(CefRefPtr<CefBrowser> browser,
                                     bool isLoading,
                                     bool canGoBack,
                                     bool canGoForward) {
  if (Win()) {
    Win()->OnTabLoadingChange(browser, isLoading);
  }
}

bool TabClient::OnBeforePopup(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    int popup_id,
    const CefString& target_url,
    const CefString& target_frame_name,
    CefLifeSpanHandler::WindowOpenDisposition target_disposition,
    bool user_gesture,
    const CefPopupFeatures& popupFeatures,
    CefWindowInfo& windowInfo,
    CefRefPtr<CefClient>& client,
    CefBrowserSettings& settings,
    CefRefPtr<CefDictionaryValue>& extra_info,
    bool* no_javascript_access) {
  // Разрешаем: новое окно станет вкладкой в OnPopupBrowserViewCreated.
  if (Win()) {
    Win()->SetPendingPopupDisposition(target_disposition);
  }
  return false;
}

bool TabClient::DoClose(CefRefPtr<CefBrowser> browser) {
  // Вкладка закрывается: сами убираем её из окна (окно при этом не закрываем).
  return Win() && Win()->OnTabDoClose(browser);
}

void TabClient::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  if (Win()) {
    Win()->OnBrowserClosed(browser);
  }
}

bool TabClient::OnChromeCommand(CefRefPtr<CefBrowser> browser,
                                int command_id,
                                cef_window_open_disposition_t disposition) {
  CEF_DECLARE_COMMAND_ID(IDC_NEW_TAB);
  CEF_DECLARE_COMMAND_ID(IDC_NEW_WINDOW);
  CEF_DECLARE_COMMAND_ID(IDC_CLOSE_TAB);
  CEF_DECLARE_COMMAND_ID(IDC_SELECT_NEXT_TAB);
  CEF_DECLARE_COMMAND_ID(IDC_SELECT_PREVIOUS_TAB);
  CEF_DECLARE_COMMAND_ID(IDC_SELECT_TAB_0);
  CEF_DECLARE_COMMAND_ID(IDC_SELECT_TAB_7);
  CEF_DECLARE_COMMAND_ID(IDC_SELECT_LAST_TAB);

  auto win = Win();
  if (!win) {
    return false;
  }
  if (command_id == IDC_NEW_TAB || command_id == IDC_NEW_WINDOW) {
    win->NewTab(std::string(), true);
    return true;
  }
  if (command_id == IDC_CLOSE_TAB) {
    win->CloseActiveTab();
    return true;
  }
  if (command_id == IDC_SELECT_NEXT_TAB) {
    win->CycleTab(1);
    return true;
  }
  if (command_id == IDC_SELECT_PREVIOUS_TAB) {
    win->CycleTab(-1);
    return true;
  }
  if (command_id >= IDC_SELECT_TAB_0 && command_id <= IDC_SELECT_TAB_7) {
    win->SelectTabIndex(command_id - IDC_SELECT_TAB_0);
    return true;
  }
  if (command_id == IDC_SELECT_LAST_TAB) {
    win->SelectTabIndex(-1);
    return true;
  }
  return false;  // остальное (назад, обновить, масштаб...) делает сам Chrome
}

bool TabClient::IsChromeAppMenuItemVisible(CefRefPtr<CefBrowser> browser,
                                           int command_id) {
  // Скрываем пункты, которые в Avero не нужны или не работают.
  CEF_DECLARE_COMMAND_ID(IDC_NEW_WINDOW);
  CEF_DECLARE_COMMAND_ID(IDC_NEW_INCOGNITO_WINDOW);
  return command_id != IDC_NEW_WINDOW &&
         command_id != IDC_NEW_INCOGNITO_WINDOW;
}

bool TabClient::IsChromePageActionIconVisible(
    cef_chrome_page_action_icon_type_t icon_type) {
  // Минимализм: в адресной строке только полезные значки.
  switch (icon_type) {
    case CEF_CPAIT_BOOKMARK_STAR:
    case CEF_CPAIT_ZOOM:
    case CEF_CPAIT_FIND:
    case CEF_CPAIT_COOKIE_CONTROLS:
    case CEF_CPAIT_FILE_SYSTEM_ACCESS:
    case CEF_CPAIT_MANAGE_PASSWORDS:
      return true;
    default:
      return false;
  }
}

bool TabClient::IsChromeToolbarButtonVisible(
    cef_chrome_toolbar_button_type_t button_type) {
  // В текущем API CEF управлять можно только этими кнопками.
  switch (button_type) {
    case CEF_CTBT_AVATAR:          // профиль/вход в аккаунт Google
    case CEF_CTBT_BATTERY_SAVER:   // режим энергосбережения
      return false;
    default:
      return true;  // медиа, загрузки и кнопки расширений оставляем
  }
}

// ============================== StripClient ================================

void StripClient::OnDraggableRegionsChanged(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    const std::vector<CefDraggableRegion>& regions) {
  if (BrowserWindow::Get()) {
    BrowserWindow::Get()->OnDraggableRegionsChanged(regions);
  }
}

void StripClient::OnLoadEnd(CefRefPtr<CefBrowser> browser,
                            CefRefPtr<CefFrame> frame,
                            int httpStatusCode) {
  if (frame->IsMain() && BrowserWindow::Get()) {
    BrowserWindow::Get()->OnStripReady(browser);
  }
}

void StripClient::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  if (BrowserWindow::Get()) {
    BrowserWindow::Get()->OnBrowserClosed(browser);
  }
}

bool StripClient::OnBeforeBrowse(CefRefPtr<CefBrowser> browser,
                                 CefRefPtr<CefFrame> frame,
                                 CefRefPtr<CefRequest> request,
                                 bool user_gesture,
                                 bool is_redirect) {
  // Разрешаем только собственные страницы интерфейса.
  const std::string url = request->GetURL().ToString();
  return url.rfind("avero://ui/", 0) != 0;
}
