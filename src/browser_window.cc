#include "src/browser_window.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>

#include "include/base/cef_callback.h"
#include "include/cef_app.h"
#include "include/cef_id_mappers.h"
#include "include/cef_image.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_fill_layout.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"
#include "src/tab_client.h"
#include "src/ui_scheme.h"

namespace {

constexpr int kStripHeight = 40;  // высота полосы вкладок (совпадает с ui/strip.css)

// Идентификаторы своих горячих клавиш окна (работают, когда фокус на полосе вкладок).
enum Accel {
  kAccelNewTab = 1001,
  kAccelCloseTab,
  kAccelNextTab,
  kAccelPrevTab,
  kAccelFocusLocation,
};

CefRefPtr<BrowserWindow> g_window;
std::set<int> g_open_browsers;  // все живые браузеры, созданные окном

// Полоса вкладок: лёгкий Alloy-браузер фиксированной высоты.
class StripViewDelegate : public CefBrowserViewDelegate {
 public:
  void OnBrowserCreated(CefRefPtr<CefBrowserView> view,
                        CefRefPtr<CefBrowser> browser) override {
    g_open_browsers.insert(browser->GetIdentifier());
  }
  CefSize GetPreferredSize(CefRefPtr<CefView> view) override {
    return CefSize(800, kStripHeight);
  }
  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

 private:
  IMPLEMENT_REFCOUNTING(StripViewDelegate);
};

// Отдельное окно для инструментов разработчика (F12).
class DevToolsWindowDelegate : public CefWindowDelegate {
 public:
  explicit DevToolsWindowDelegate(CefRefPtr<CefBrowserView> view)
      : view_(view) {}
  void OnWindowCreated(CefRefPtr<CefWindow> window) override {
    window->AddChildView(view_);
    window->CenterWindow(CefSize(1000, 700));
    window->Show();
  }
  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override {
    view_ = nullptr;
  }
  bool CanClose(CefRefPtr<CefWindow> window) override {
    CefRefPtr<CefBrowser> b = view_ ? view_->GetBrowser() : nullptr;
    return b ? b->GetHost()->TryCloseBrowser() : true;
  }
  cef_runtime_style_t GetWindowRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_CHROME;
  }

 private:
  CefRefPtr<CefBrowserView> view_;
  IMPLEMENT_REFCOUNTING(DevToolsWindowDelegate);
};

int CommandId(const char* name) {
  return cef_id_for_command_id_name(name);
}

}  // namespace

// static
void BrowserWindow::Create(const std::vector<std::string>& urls) {
  CEF_REQUIRE_UI_THREAD();
  g_window = new BrowserWindow(urls);
  CefWindow::CreateTopLevelWindow(g_window);
}

// static
CefRefPtr<BrowserWindow> BrowserWindow::Get() {
  return g_window;
}

BrowserWindow::BrowserWindow(const std::vector<std::string>& urls)
    : initial_urls_(urls) {
  // Первые вкладки создаём до окна (как в примерах CEF); показываются они
  // в OnWindowCreated.
  tab_client_ = TabClient::Get();
  if (initial_urls_.empty()) {
    NewTab(std::string(), true);
  } else {
    OpenUrls(initial_urls_);
  }
}

// ============================== Окно =======================================

void BrowserWindow::OnWindowCreated(CefRefPtr<CefWindow> window) {
  window_ = window;
  window_->SetTitle("Avero");

  // Иконка окна и панели задач.
  std::ifstream f(avero::UIDirectory() + "/icon.png", std::ios::binary);
  std::string png((std::istreambuf_iterator<char>(f)),
                  std::istreambuf_iterator<char>());
  if (!png.empty()) {
    CefRefPtr<CefImage> icon = CefImage::CreateImage();
    icon->AddPNG(1.0f, png.data(), png.size());
    window_->SetWindowIcon(icon);
    window_->SetWindowAppIcon(icon);
  }

  strip_client_ = new StripClient();

  // Сверху — полоса вкладок, ниже — панель для браузера активной вкладки.
  CefBoxLayoutSettings layout_settings;
  layout_settings.horizontal = false;
  CefRefPtr<CefBoxLayout> layout = window_->SetToBoxLayout(layout_settings);

  // Важно: CEF требует, чтобы Chrome-браузер был прямым дочерним элементом окна
  // и попал в окно раньше Alloy-браузера полосы вкладок. Поэтому сначала первая
  // вкладка, потом полоса над ней (индекс 0).
  layout_ = layout;

  if (tabs_.empty()) {
    NewTab(std::string(), true);
  }
  ActivateTab(active_id_ ? active_id_ : tabs_.front().id);

  CefBrowserSettings strip_settings;
  strip_settings.background_color = CefColorSetARGB(255, 0xf4, 0xf4, 0xf6);
  strip_view_ = CefBrowserView::CreateBrowserView(
      strip_client_, avero::kStripUrl, strip_settings, nullptr, nullptr,
      new StripViewDelegate());
  window_->AddChildViewAt(strip_view_, 0);

  RegisterAccelerators();

  window_->CenterWindow(CefSize(1280, 820));
  window_->Show();
}

void BrowserWindow::OnWindowDestroyed(CefRefPtr<CefWindow> window) {
  tabs_.clear();
  strip_view_ = nullptr;
  shown_view_ = nullptr;
  shown_toolbar_ = nullptr;
  layout_ = nullptr;
  window_ = nullptr;
  MaybeQuit();
}

bool BrowserWindow::CanClose(CefRefPtr<CefWindow> window) {
  closing_ = true;
  if (!tabs_.empty()) {
    // Сначала закрываем вкладки (с обработкой onbeforeunload), затем окно.
    std::vector<int> ids;
    for (const auto& t : tabs_) {
      ids.push_back(t.id);
    }
    for (int id : ids) {
      CloseTab(id);
    }
    return false;
  }
  if (strip_browser_) {
    return strip_browser_->GetHost()->TryCloseBrowser();
  }
  return true;
}

CefRect BrowserWindow::GetInitialBounds(CefRefPtr<CefWindow> window) {
  return CefRect();
}

void BrowserWindow::OnWindowBoundsChanged(CefRefPtr<CefWindow> window,
                                          const CefRect& new_bounds) {
  SendState();  // кнопка "развернуть/восстановить" зависит от состояния окна
}

void BrowserWindow::RegisterAccelerators() {
  // Код клавиши — Windows virtual key code.
  window_->SetAccelerator(kAccelNewTab, 'T', false, true, false, false);
  window_->SetAccelerator(kAccelCloseTab, 'W', false, true, false, false);
  window_->SetAccelerator(kAccelNextTab, 0x09, false, true, false, false);
  window_->SetAccelerator(kAccelPrevTab, 0x09, true, true, false, false);
  window_->SetAccelerator(kAccelFocusLocation, 'L', false, true, false, false);
}

bool BrowserWindow::OnAccelerator(CefRefPtr<CefWindow> window,
                                  int command_id) {
  switch (command_id) {
    case kAccelNewTab:
      NewTab(std::string(), true);
      return true;
    case kAccelCloseTab:
      CloseActiveTab();
      return true;
    case kAccelNextTab:
      CycleTab(1);
      return true;
    case kAccelPrevTab:
      CycleTab(-1);
      return true;
    case kAccelFocusLocation:
      FocusAddressBar();
      return true;
  }
  return false;
}

void BrowserWindow::OnDraggableRegionsChanged(
    const std::vector<CefDraggableRegion>& regions) {
  // Полоса вкладок находится в точке (0,0) окна, поэтому координаты совпадают.
  if (window_) {
    window_->SetDraggableRegions(regions);
  }
}

// ============================== Вкладки ====================================

int BrowserWindow::NewTab(const std::string& url, bool activate) {
  CefBrowserSettings settings;
  const std::string target = url.empty() ? avero::kNewTabUrl : url;
  CefRefPtr<CefBrowserView> view = CefBrowserView::CreateBrowserView(
      tab_client_, target, settings, nullptr, nullptr, this);
  const int id = AddTab(view, target, activate);
  if (url.empty()) {
    FindTab(id)->focus_location = true;  // в новой вкладке — сразу адресная строка
  }
  return id;
}

void BrowserWindow::OpenUrls(const std::vector<std::string>& urls) {
  for (size_t i = 0; i < urls.size(); ++i) {
    NewTab(urls[i], i == 0);
  }
}

int BrowserWindow::AddTab(CefRefPtr<CefBrowserView> view,
                          const std::string& url,
                          bool activate) {
  Tab tab;
  tab.id = next_id_++;
  tab.view = view;
  tab.url = url;
  tab.title = "Новая вкладка";
  if (CefRefPtr<CefBrowser> b = view->GetBrowser()) {
    tab.browser_id = b->GetIdentifier();
  }

  // Новая вкладка открывается справа от текущей.
  const int active_index = IndexOf(active_id_);
  if (active_index >= 0) {
    tabs_.insert(tabs_.begin() + active_index + 1, tab);
  } else {
    tabs_.push_back(tab);
  }

  if (activate || active_id_ == 0) {
    ActivateTab(tab.id);
  } else {
    SendState();
  }
  return tab.id;
}

void BrowserWindow::ActivateTab(int id) {
  if (!FindTab(id) || !window_) {
    return;
  }
  active_id_ = id;
  ShowActiveTab();
  SendState();
}

void BrowserWindow::ShowActiveTab() {
  Tab* tab = FindTab(active_id_);
  if (!tab || !window_) {
    return;
  }
  // В окне может быть только один Chrome-браузер: подменяем view вкладки.
  if (shown_view_ && shown_view_->IsSame(tab->view)) {
    return;
  }
  if (shown_toolbar_) {
    window_->RemoveChildView(shown_toolbar_);
    shown_toolbar_ = nullptr;
  }
  if (shown_view_) {
    window_->RemoveChildView(shown_view_);
  }
  shown_view_ = tab->view;
  window_->AddChildView(shown_view_);
  layout_->SetFlexForView(shown_view_, 1);
  window_->Layout();
  if (tab->focus_location && tab->browser_id) {
    FocusAddressBar();
  } else {
    shown_view_->RequestFocus();
  }
}

void BrowserWindow::CloseTab(int id) {
  Tab* tab = FindTab(id);
  if (!tab) {
    return;
  }
  CefRefPtr<CefBrowser> browser = tab->view->GetBrowser();
  if (browser) {
    // Закрытие с обработкой onbeforeunload; дальше DoClose -> OnTabDoClose.
    browser->GetHost()->CloseBrowser(false);
  } else {
    RemoveTab(id);  // вкладку ни разу не открывали — браузера ещё нет
  }
}

void BrowserWindow::CloseActiveTab() {
  if (active_id_) {
    CloseTab(active_id_);
  }
}

void BrowserWindow::CycleTab(int delta) {
  if (tabs_.size() < 2) {
    return;
  }
  const int n = static_cast<int>(tabs_.size());
  const int i = IndexOf(active_id_);
  ActivateTab(tabs_[((i + delta) % n + n) % n].id);
}

void BrowserWindow::SelectTabIndex(int index) {
  if (tabs_.empty()) {
    return;
  }
  if (index < 0 || index >= static_cast<int>(tabs_.size())) {
    index = static_cast<int>(tabs_.size()) - 1;
  }
  ActivateTab(tabs_[index].id);
}

void BrowserWindow::FocusAddressBar() {
  Tab* tab = FindTab(active_id_);
  if (!tab) {
    return;
  }
  if (CefRefPtr<CefBrowser> b = tab->view->GetBrowser()) {
    tab->focus_location = false;
    tab->view->RequestFocus();
    b->GetHost()->ExecuteChromeCommand(CommandId("IDC_FOCUS_LOCATION"),
                                       CEF_WOD_CURRENT_TAB);
  } else {
    tab->focus_location = true;  // сделаем, когда браузер создастся
  }
}

void BrowserWindow::RemoveTab(int id) {
  const int index = IndexOf(id);
  if (index < 0) {
    return;
  }
  const bool was_active = (id == active_id_);
  // Держим ссылку на view, пока не уберём его из панели.
  CefRefPtr<CefBrowserView> view = tabs_[index].view;
  tabs_.erase(tabs_.begin() + index);

  if (was_active) {
    active_id_ = 0;
    if (shown_toolbar_ && window_) {
      window_->RemoveChildView(shown_toolbar_);
    }
    if (shown_view_ && window_) {
      window_->RemoveChildView(shown_view_);
    }
    shown_toolbar_ = nullptr;
    shown_view_ = nullptr;
  }

  if (tabs_.empty()) {
    // Закрыли последнюю вкладку — закрываем окно (как в Chrome).
    closing_ = true;
    if (window_) {
      CefRefPtr<CefWindow> w = window_;
      CefPostTask(TID_UI, base::BindOnce(&CefWindow::Close, w));
    }
    return;
  }
  if (was_active && !closing_) {
    const int next = std::min(index, static_cast<int>(tabs_.size()) - 1);
    ActivateTab(tabs_[next].id);
  } else {
    SendState();
  }
}

BrowserWindow::Tab* BrowserWindow::FindTab(int id) {
  for (auto& t : tabs_) {
    if (t.id == id) {
      return &t;
    }
  }
  return nullptr;
}

BrowserWindow::Tab* BrowserWindow::FindTabByBrowser(int browser_id) {
  for (auto& t : tabs_) {
    if (t.browser_id == browser_id) {
      return &t;
    }
  }
  return nullptr;
}

int BrowserWindow::IndexOf(int id) const {
  for (size_t i = 0; i < tabs_.size(); ++i) {
    if (tabs_[i].id == id) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// ===================== CefBrowserViewDelegate (вкладки) ====================

void BrowserWindow::OnWindowChanged(CefRefPtr<CefView> view, bool added) {
  if (!added || !window_ || !shown_view_ || !view->IsSame(shown_view_)) {
    return;
  }
  CefRefPtr<CefView> toolbar = shown_view_->GetChromeToolbar();
  if (!toolbar || (shown_toolbar_ && shown_toolbar_->IsSame(toolbar))) {
    return;
  }
  shown_toolbar_ = toolbar;
  // Порядок в окне: полоса вкладок, панель Chrome, страница.
  window_->AddChildViewAt(shown_toolbar_, strip_view_ ? 1 : 0);
  window_->Layout();
}

void BrowserWindow::OnBrowserCreated(CefRefPtr<CefBrowserView> browser_view,
                                     CefRefPtr<CefBrowser> browser) {
  g_open_browsers.insert(browser->GetIdentifier());
  for (auto& t : tabs_) {
    if (t.view->IsSame(browser_view)) {
      t.browser_id = browser->GetIdentifier();
      if (t.focus_location && t.id == active_id_) {
        // Даём Chrome дорисовать панель, затем ставим фокус в адресную строку.
        CefRefPtr<BrowserWindow> self = this;
        CefPostDelayedTask(
            TID_UI, base::BindOnce(&BrowserWindow::FocusAddressBar, self), 150);
      }
      break;
    }
  }
}

CefRefPtr<CefBrowserViewDelegate> BrowserWindow::GetDelegateForPopupBrowserView(
    CefRefPtr<CefBrowserView> browser_view,
    const CefBrowserSettings& settings,
    CefRefPtr<CefClient> client,
    bool is_devtools) {
  return this;
}

bool BrowserWindow::OnPopupBrowserViewCreated(
    CefRefPtr<CefBrowserView> browser_view,
    CefRefPtr<CefBrowserView> popup_browser_view,
    bool is_devtools) {
  if (is_devtools) {
    CefWindow::CreateTopLevelWindow(
        new DevToolsWindowDelegate(popup_browser_view));
    return true;
  }
  // Ссылки target=_blank, window.open и т.п. — новой вкладкой.
  const bool activate =
      pending_popup_disposition_ != CEF_WOD_NEW_BACKGROUND_TAB;
  pending_popup_disposition_ = CEF_WOD_NEW_FOREGROUND_TAB;
  AddTab(popup_browser_view, std::string(), activate);
  return true;
}

// ======================= События браузеров вкладок =========================

void BrowserWindow::OnTabTitleChange(CefRefPtr<CefBrowser> browser,
                                     const std::string& title) {
  if (Tab* t = FindTabByBrowser(browser->GetIdentifier())) {
    t->title = title;
    SendState();
  }
}

void BrowserWindow::OnTabAddressChange(CefRefPtr<CefBrowser> browser,
                                       const std::string& url) {
  if (Tab* t = FindTabByBrowser(browser->GetIdentifier())) {
    if (t->url != url) {
      t->favicon.clear();
    }
    t->url = url;
    SendState();
  }
}

void BrowserWindow::OnTabFaviconChange(CefRefPtr<CefBrowser> browser,
                                       const std::string& url) {
  if (Tab* t = FindTabByBrowser(browser->GetIdentifier())) {
    t->favicon = url;
    SendState();
  }
}

void BrowserWindow::OnTabLoadingChange(CefRefPtr<CefBrowser> browser,
                                       bool loading) {
  if (Tab* t = FindTabByBrowser(browser->GetIdentifier())) {
    t->loading = loading;
    SendState();
  }
}

void BrowserWindow::OnTabFullscreen(CefRefPtr<CefBrowser> browser,
                                    bool fullscreen) {
  // Видео на весь экран: прячем полосу вкладок (окно разворачивает сам Chrome).
  fullscreen_ = fullscreen;
  if (strip_view_ && window_) {
    strip_view_->SetVisible(!fullscreen);
    window_->Layout();
  }
}

bool BrowserWindow::OnTabDoClose(CefRefPtr<CefBrowser> browser) {
  Tab* t = FindTabByBrowser(browser->GetIdentifier());
  if (!t) {
    return false;  // не вкладка (например, окно инструментов разработчика)
  }
  RemoveTab(t->id);
  return true;
}

void BrowserWindow::OnBrowserClosed(CefRefPtr<CefBrowser> browser) {
  const int id = browser->GetIdentifier();
  g_open_browsers.erase(id);
  if (strip_browser_ && strip_browser_->GetIdentifier() == id) {
    strip_browser_ = nullptr;
  }
  MaybeQuit();
}

void BrowserWindow::MaybeQuit() {
  if (!window_ && g_open_browsers.empty()) {
    CefQuitMessageLoop();
  }
}

// ========================== Полоса вкладок =================================

void BrowserWindow::OnStripReady(CefRefPtr<CefBrowser> browser) {
  strip_browser_ = browser;
  SendState();
}

bool BrowserWindow::IsStripBrowser(int browser_id) const {
  return strip_browser_ && strip_browser_->GetIdentifier() == browser_id;
}

void BrowserWindow::HandleUICommand(const std::string& action,
                                    const std::string& arg) {
  const int id = std::atoi(arg.c_str());
  if (action == "new") {
    NewTab(std::string(), true);
  } else if (action == "activate") {
    ActivateTab(id);
  } else if (action == "close") {
    CloseTab(id);
  } else if (action == "minimize") {
    window_->Minimize();
  } else if (action == "maximize") {
    if (window_->IsMaximized()) {
      window_->Restore();
    } else {
      window_->Maximize();
    }
  } else if (action == "quit") {
    window_->Close();
  }
}

void BrowserWindow::SendState() {
  if (!strip_browser_) {
    return;
  }
  CefRefPtr<CefListValue> list = CefListValue::Create();
  for (size_t i = 0; i < tabs_.size(); ++i) {
    const Tab& t = tabs_[i];
    CefRefPtr<CefDictionaryValue> d = CefDictionaryValue::Create();
    d->SetInt("id", t.id);
    std::string title = t.title;
    if (title.empty() || title == t.url) {
      title = t.url.rfind(avero::kNewTabUrl, 0) == 0 ? "Новая вкладка" : t.url;
    }
    d->SetString("title", title);
    d->SetString("favicon", t.favicon);
    d->SetBool("loading", t.loading);
    list->SetDictionary(i, d);
  }
  CefRefPtr<CefDictionaryValue> state = CefDictionaryValue::Create();
  state->SetList("tabs", list);
  state->SetInt("active", active_id_);
  state->SetBool("maximized", window_ && window_->IsMaximized());

  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetDictionary(state);
  const std::string json =
      CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
  strip_browser_->GetMainFrame()->ExecuteJavaScript(
      "window.averoState && window.averoState(" + json + ");",
      avero::kStripUrl, 0);
}
