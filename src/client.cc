#include "src/client.h"

#include <algorithm>

#include "include/cef_app.h"
#include "include/wrapper/cef_helpers.h"

// static
CefRefPtr<AveroClient> AveroClient::Get() {
  static CefRefPtr<AveroClient> instance(new AveroClient());
  return instance;
}

void AveroClient::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  browser_ids_.push_back(browser->GetIdentifier());
}

void AveroClient::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  browser_ids_.erase(std::remove(browser_ids_.begin(), browser_ids_.end(),
                                 browser->GetIdentifier()),
                     browser_ids_.end());
  // Закрыта последняя вкладка последнего окна — выходим из программы.
  if (browser_ids_.empty()) {
    CefQuitMessageLoop();
  }
}

bool AveroClient::IsChromeToolbarButtonVisible(
    cef_chrome_toolbar_button_type_t button_type) {
  // Минимализм: без кнопки профиля Google и режима энергосбережения.
  // (Остальными кнопками в текущем API CEF управляет Chrome.)
  switch (button_type) {
    case CEF_CTBT_AVATAR:
    case CEF_CTBT_BATTERY_SAVER:
      return false;
    default:
      return true;
  }
}

bool AveroClient::IsChromePageActionIconVisible(
    cef_chrome_page_action_icon_type_t icon_type) {
  // В адресной строке оставляем только полезные значки.
  switch (icon_type) {
    case CEF_CPAIT_BOOKMARK_STAR:
    case CEF_CPAIT_ZOOM:
    case CEF_CPAIT_FIND:
    case CEF_CPAIT_COOKIE_CONTROLS:
    case CEF_CPAIT_FILE_SYSTEM_ACCESS:
    case CEF_CPAIT_MANAGE_PASSWORDS:
    case CEF_CPAIT_MEMORY_SAVER:
      return true;
    default:
      return false;
  }
}
