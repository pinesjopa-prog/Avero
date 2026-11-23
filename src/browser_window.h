// Avero — главное окно: своя полоса вкладок сверху (HTML, Alloy-браузер) и
// под ней Chrome-браузер активной вкладки с родной панелью Chrome
// (адресная строка + кнопки расширений).
//
// Ограничение CEF: в окне может быть только один Chrome-браузер одновременно,
// поэтому при переключении вкладок мы подменяем его в панели контента.
#ifndef AVERO_SRC_BROWSER_WINDOW_H_
#define AVERO_SRC_BROWSER_WINDOW_H_

#include <string>
#include <vector>

#include "include/views/cef_browser_view.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_window.h"
#include "src/tab_client.h"

class BrowserWindow : public CefWindowDelegate, public CefBrowserViewDelegate {
 public:
  // Создаёт главное окно и открывает переданные адреса (или новую вкладку).
  static void Create(const std::vector<std::string>& urls);
  // Текущее главное окно (или nullptr).
  static CefRefPtr<BrowserWindow> Get();

  // ---- Вкладки ----
  int NewTab(const std::string& url, bool activate);
  void ActivateTab(int id);
  void CloseTab(int id);
  void CycleTab(int delta);
  void SelectTabIndex(int index);  // -1 = последняя
  void CloseActiveTab();
  void FocusAddressBar();

  // Команда от полосы вкладок (avero://ui/cmd/<action>/<arg>).
  void HandleUICommand(const std::string& action, const std::string& arg);
  // Открыть адреса во вкладках (повторный запуск программы с аргументами).
  void OpenUrls(const std::vector<std::string>& urls);

  // ---- События от браузеров вкладок (TabClient) ----
  void OnTabTitleChange(CefRefPtr<CefBrowser> browser, const std::string& t);
  void OnTabAddressChange(CefRefPtr<CefBrowser> browser,
                          const std::string& url);
  void OnTabFaviconChange(CefRefPtr<CefBrowser> browser,
                          const std::string& url);
  void OnTabLoadingChange(CefRefPtr<CefBrowser> browser, bool loading);
  void OnTabFullscreen(CefRefPtr<CefBrowser> browser, bool fullscreen);
  void SetPendingPopupDisposition(cef_window_open_disposition_t d) {
    pending_popup_disposition_ = d;
  }
  // DoClose браузера вкладки: убираем вкладку из окна.
  bool OnTabDoClose(CefRefPtr<CefBrowser> browser);
  void OnBrowserClosed(CefRefPtr<CefBrowser> browser);

  // ---- События от полосы вкладок (StripClient) ----
  void OnStripReady(CefRefPtr<CefBrowser> browser);
  void OnDraggableRegionsChanged(const std::vector<CefDraggableRegion>& r);
  bool IsStripBrowser(int browser_id) const;

  // ---- CefWindowDelegate ----
  void OnWindowCreated(CefRefPtr<CefWindow> window) override;
  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override;
  bool CanClose(CefRefPtr<CefWindow> window) override;
  bool IsFrameless(CefRefPtr<CefWindow> window) override { return true; }
  CefRect GetInitialBounds(CefRefPtr<CefWindow> window) override;
  void OnWindowBoundsChanged(CefRefPtr<CefWindow> window,
                             const CefRect& new_bounds) override;
  bool OnAccelerator(CefRefPtr<CefWindow> window, int command_id) override;
  cef_runtime_style_t GetWindowRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_CHROME;
  }
  CefSize GetMinimumSize(CefRefPtr<CefView> view) override {
    return CefSize(480, 320);
  }

  // ---- CefBrowserViewDelegate (для браузеров вкладок) ----
  void OnBrowserCreated(CefRefPtr<CefBrowserView> browser_view,
                        CefRefPtr<CefBrowser> browser) override;
  CefRefPtr<CefBrowserViewDelegate> GetDelegateForPopupBrowserView(
      CefRefPtr<CefBrowserView> browser_view,
      const CefBrowserSettings& settings,
      CefRefPtr<CefClient> client,
      bool is_devtools) override;
  bool OnPopupBrowserViewCreated(CefRefPtr<CefBrowserView> browser_view,
                                 CefRefPtr<CefBrowserView> popup_browser_view,
                                 bool is_devtools) override;
  ChromeToolbarType GetChromeToolbarType(
      CefRefPtr<CefBrowserView> browser_view) override {
    return CEF_CTT_NORMAL;
  }
  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_CHROME;
  }
  // Панель Chrome (адресная строка, расширения) появляется после добавления
  // браузера вкладки в окно — тогда и вставляем её под полосу вкладок.
  void OnWindowChanged(CefRefPtr<CefView> view, bool added) override;

 private:
  struct Tab {
    int id = 0;
    CefRefPtr<CefBrowserView> view;
    int browser_id = 0;  // 0 — браузер ещё не создан (вкладка не открывалась)
    std::string title;
    std::string url;
    std::string favicon;
    bool loading = false;
    bool focus_location = false;  // поставить фокус в адресную строку
  };

  BrowserWindow(const std::vector<std::string>& urls);

  int AddTab(CefRefPtr<CefBrowserView> view, const std::string& url,
             bool activate);
  Tab* FindTab(int id);
  Tab* FindTabByBrowser(int browser_id);
  int IndexOf(int id) const;
  void RemoveTab(int id);
  void ShowActiveTab();
  void SendState();
  void RegisterAccelerators();
  void MaybeQuit();

  std::vector<std::string> initial_urls_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefBrowserView> strip_view_;
  CefRefPtr<CefBoxLayout> layout_;
  CefRefPtr<CefBrowserView> shown_view_;  // view активной вкладки в окне
  CefRefPtr<CefView> shown_toolbar_;      // панель Chrome активной вкладки
  CefRefPtr<CefBrowser> strip_browser_;
  CefRefPtr<TabClient> tab_client_;
  CefRefPtr<StripClient> strip_client_;

  std::vector<Tab> tabs_;
  int active_id_ = 0;
  int next_id_ = 1;
  int open_browsers_ = 0;
  bool closing_ = false;
  bool fullscreen_ = false;
  cef_window_open_disposition_t pending_popup_disposition_ =
      CEF_WOD_NEW_FOREGROUND_TAB;

  IMPLEMENT_REFCOUNTING(BrowserWindow);
};

#endif  // AVERO_SRC_BROWSER_WINDOW_H_
