#include "chrome/browser/avero/avero_agent_bridge.h"

#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/rand_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/avero/avero_browser.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace avero {

namespace {

constexpr char kBridgeFile[] = "Avero Bridge.json";
constexpr int kDefaultPort = 18472;
constexpr size_t kMaxRequestBodyBytes = 4 * 1024 * 1024;  // 4 MB
constexpr int kRpcTimeoutSeconds = 25;
constexpr int64_t kConnectedWindowMs = 60 * 1000;

struct BridgeState {
  base::Lock lock;
  bool enabled = false;
  int port = kDefaultPort;
  std::string scope = "all";  // "all" | "active"
  std::string token;
  base::FilePath profile_dir;
  base::WeakPtr<Profile> profile;

  std::atomic<bool> running{false};
  std::atomic<bool> stop_requested{false};
  std::atomic<int64_t> commands_count{0};
  std::atomic<int64_t> last_activity_ms{0};

#if BUILDFLAG(IS_WIN)
  SOCKET listen_socket = INVALID_SOCKET;
#endif
  std::thread server_thread;

  // Monotonic tab ID registry (UI thread only).
  int next_tab_id = 1;
  std::map<int, base::WeakPtr<content::WebContents>> tab_ids;
};

BridgeState& GetState() {
  static base::NoDestructor<BridgeState> state;
  return *state;
}

int64_t NowEpochMs() {
  return (base::Time::Now() - base::Time::UnixEpoch()).InMilliseconds();
}

std::string GenerateToken() {
  std::array<uint8_t, 16> bytes{};
  base::RandBytes(bytes);
  return "avero_" + base::ToLowerASCII(base::HexEncode(bytes));
}

bool ConstantTimeEquals(std::string_view a, std::string_view b) {
  if (a.size() != b.size() || a.empty()) {
    return false;
  }
  uint8_t diff = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    diff |= static_cast<uint8_t>(a[i]) ^ static_cast<uint8_t>(b[i]);
  }
  return diff == 0;
}

std::string GetMcpExePath() {
  base::FilePath exe_dir;
  if (!base::PathService::Get(base::DIR_EXE, &exe_dir)) {
    return "avero-mcp\\avero-mcp.exe";
  }
  return exe_dir.AppendASCII("avero-mcp")
      .AppendASCII("avero-mcp.exe")
      .AsUTF8Unsafe();
}

void SaveConfigLocked(const BridgeState& st) {
  if (st.profile_dir.empty()) {
    return;
  }
  base::DictValue d;
  d.Set("enabled", st.enabled);
  d.Set("port", st.port);
  d.Set("scope", st.scope);
  d.Set("token", st.token);
  if (auto json = base::WriteJson(d)) {
    base::WriteFile(st.profile_dir.AppendASCII(kBridgeFile), *json);
  }
}

void LoadConfigLocked(BridgeState& st, Profile* profile) {
  if (!profile) {
    return;
  }
  st.profile_dir = profile->GetPath();
  st.profile = profile->GetWeakPtr();
  std::string raw;
  if (!base::ReadFileToString(st.profile_dir.AppendASCII(kBridgeFile), &raw)) {
    return;
  }
  std::optional<base::DictValue> d =
      base::JSONReader::ReadDict(raw, base::JSON_PARSE_RFC);
  if (!d) {
    return;
  }
  st.enabled = d->FindBool("enabled").value_or(false);
  int port = d->FindInt("port").value_or(kDefaultPort);
  st.port = (port >= 1024 && port <= 65535) ? port : kDefaultPort;
  if (const std::string* scope = d->FindString("scope")) {
    st.scope = (*scope == "active") ? "active" : "all";
  }
  if (const std::string* tok = d->FindString("token")) {
    st.token = *tok;
  }
}

std::string MakeErrorJson(std::string_view message) {
  base::DictValue d;
  d.Set("ok", false);
  d.Set("error", std::string(message));
  return base::WriteJson(d).value_or("{\"ok\":false,\"error\":\"internal\"}");
}

bool IsSensitiveUrl(const GURL& url) {
  if (!url.is_valid()) {
    return false;
  }
  const std::string spec = base::ToLowerASCII(url.spec());
  if (base::StartsWith(spec, "javascript:")) {
    return true;
  }
  if (url.SchemeIs("chrome")) {
    const std::string_view host = url.host();
    const std::string_view path = url.path();
    if (host == "password-manager" || host == "wallet" || host == "flags") {
      return true;
    }
    if (host == "settings" &&
        (base::StartsWith(path, "/passwords") ||
         base::StartsWith(path, "/payments"))) {
      return true;
    }
  }
  return false;
}

bool IsAllowedCdpMethod(std::string_view method) {
  static constexpr auto kPrefixes = std::to_array<std::string_view>({
      "Page.",
      "DOM.",
      "Runtime.",
      "Input.",
      "Emulation.",
      "Network.",
      "Console.",
      "Performance.",
      "Log.",
      "Accessibility.",
  });
  for (std::string_view prefix : kPrefixes) {
    if (base::StartsWith(method, prefix)) {
      return true;
    }
  }
  return false;
}

// UI thread only.
void PruneDeadTabs(BridgeState& st) {
  for (auto it = st.tab_ids.begin(); it != st.tab_ids.end();) {
    if (!it->second) {
      it = st.tab_ids.erase(it);
    } else {
      ++it;
    }
  }
}

// UI thread only.
int GetOrAssignTabId(BridgeState& st, content::WebContents* wc) {
  for (const auto& [id, ptr] : st.tab_ids) {
    if (ptr.get() == wc) {
      return id;
    }
  }
  int id = st.next_tab_id++;
  st.tab_ids[id] = wc->GetWeakPtr();
  return id;
}

struct TabLookupResult {
  raw_ptr<BrowserWindowInterface> browser = nullptr;
  raw_ptr<content::WebContents> web_contents = nullptr;
  int index = -1;
  bool active = false;
};

// UI thread only. Collects all normal non-Incognito tabs (or just the active
// one when scope == "active").
std::vector<TabLookupResult> CollectAllowedTabs(const std::string& scope) {
  std::vector<TabLookupResult> out;
  bool got_active_window = false;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (!browser || browser->IsDeleteScheduled()) {
          return true;
        }
        Profile* prof = browser->GetProfile();
        if (!prof || prof->IsOffTheRecord()) {
          return true;
        }
        if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
          return true;
        }
        TabStripModel* strip = browser->GetTabStripModel();
        if (!strip) {
          return true;
        }
        const int active_idx = strip->active_index();
        if (scope == "active") {
          if (!got_active_window && active_idx >= 0 &&
              active_idx < strip->count()) {
            content::WebContents* wc = strip->GetWebContentsAt(active_idx);
            if (wc) {
              out.push_back({browser, wc, active_idx, true});
              got_active_window = true;
            }
          }
          return !got_active_window;
        }
        for (int i = 0; i < strip->count(); ++i) {
          content::WebContents* wc = strip->GetWebContentsAt(i);
          if (wc) {
            out.push_back({browser, wc, i, i == active_idx});
          }
        }
        return true;
      });
  return out;
}

BrowserWindowInterface* GetLastActiveNormalBrowser() {
  BrowserWindowInterface* result = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (!browser || browser->IsDeleteScheduled()) {
          return true;
        }
        Profile* prof = browser->GetProfile();
        if (!prof || prof->IsOffTheRecord()) {
          return true;
        }
        if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
          return true;
        }
        result = browser;
        return false;
      });
  return result;
}

TabLookupResult FindAllowedTabById(BridgeState& st,
                                   const std::string& scope,
                                   int tab_id) {
  PruneDeadTabs(st);
  std::vector<TabLookupResult> tabs = CollectAllowedTabs(scope);
  if (tab_id <= 0) {
    for (const auto& t : tabs) {
      if (t.active) {
        return t;
      }
    }
    return tabs.empty() ? TabLookupResult{} : tabs.front();
  }
  auto it = st.tab_ids.find(tab_id);
  if (it == st.tab_ids.end() || !it->second) {
    return {};
  }
  content::WebContents* target = it->second.get();
  for (const auto& t : tabs) {
    if (t.web_contents == target) {
      return t;
    }
  }
  return {};
}

// Short-lived on-demand DevTools client that sends one CDP command, delivers
// the response to `on_done`, detaches, and deletes itself.
class BridgeCdpRequest : public content::DevToolsAgentHostClient {
 public:
  using DoneCallback = base::OnceCallback<void(std::string json_response)>;
  using TransformCallback =
      base::OnceCallback<std::string(const base::DictValue& cdp_message)>;

  BridgeCdpRequest(content::WebContents* wc,
                   std::string method,
                   base::DictValue params,
                   DoneCallback on_done,
                   TransformCallback transform)
      : host_(content::DevToolsAgentHost::GetOrCreateFor(wc)),
        on_done_(std::move(on_done)),
        transform_(std::move(transform)) {
    host_->AttachClient(this);
    base::DictValue msg;
    msg.Set("id", 1);
    msg.Set("method", std::move(method));
    msg.Set("params", std::move(params));
    const std::string json = base::WriteJson(msg).value_or("{}");
    host_->DispatchProtocolMessage(this, base::as_byte_span(json));
  }

  ~BridgeCdpRequest() override = default;

  void DispatchProtocolMessage(content::DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {
    std::string_view sv = base::as_string_view(message);
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(sv, base::JSON_PARSE_RFC);
    if (!dict || dict->FindInt("id").value_or(0) != 1) {
      return;
    }
    std::string out = transform_
                          ? std::move(transform_).Run(*dict)
                          : base::WriteJson(*dict).value_or("{}");
    FinishAndDelete(std::move(out));
  }

  void AgentHostClosed(content::DevToolsAgentHost* agent_host) override {
    FinishAndDelete(MakeErrorJson("Tab closed during CDP call"));
  }

 private:
  void FinishAndDelete(std::string response) {
    if (finished_) {
      return;
    }
    finished_ = true;
    host_->DetachClient(this);
    if (on_done_) {
      std::move(on_done_).Run(std::move(response));
    }
    delete this;
  }

  bool finished_ = false;
  scoped_refptr<content::DevToolsAgentHost> host_;
  DoneCallback on_done_;
  TransformCallback transform_;
};

std::string JsStringLiteral(std::string_view s) {
  return base::WriteJson(base::Value(s)).value_or("\"\"");
}

void ExecuteRpcOnUiThread(const std::string& method,
                          base::DictValue params,
                          std::shared_ptr<std::string> out_json,
                          base::WaitableEvent* done) {
  auto finish = [out_json, done](std::string json) {
    *out_json = std::move(json);
    done->Signal();
  };
  auto make_done_cb = [out_json, done]() {
    return base::BindOnce(
        [](std::shared_ptr<std::string> out, base::WaitableEvent* ev,
           std::string json) {
          *out = std::move(json);
          ev->Signal();
        },
        out_json, done);
  };

  BridgeState& st = GetState();
  std::string scope;
  base::WeakPtr<Profile> profile_weak;
  {
    base::AutoLock lock(st.lock);
    scope = st.scope;
    profile_weak = st.profile;
  }

  if (method == "ping") {
    auto tabs = CollectAllowedTabs(scope);
    base::DictValue d;
    d.Set("ok", true);
    d.Set("version", "1.2.0");
    d.Set("scope", scope);
    d.Set("tab_count", static_cast<int>(tabs.size()));
    finish(base::WriteJson(d).value_or("{\"ok\":true}"));
    return;
  }

  if (method == "list_tabs") {
    PruneDeadTabs(st);
    auto tabs = CollectAllowedTabs(scope);
    base::ListValue list;
    for (const auto& t : tabs) {
      base::DictValue item;
      item.Set("id", GetOrAssignTabId(st, t.web_contents));
      item.Set("index", t.index);
      item.Set("active", t.active);
      item.Set("title", base::UTF16ToUTF8(t.web_contents->GetTitle()));
      item.Set("url", t.web_contents->GetLastCommittedURL().spec());
      list.Append(std::move(item));
    }
    base::DictValue res;
    res.Set("ok", true);
    res.Set("tabs", std::move(list));
    finish(base::WriteJson(res).value_or("{\"ok\":true,\"tabs\":[]}"));
    return;
  }

  if (method == "open_tab") {
    const std::string* url_str = params.FindString("url");
    if (!url_str || url_str->empty()) {
      finish(MakeErrorJson("Missing url"));
      return;
    }
    GURL url(*url_str);
    if (!url.is_valid()) {
      url = GURL("https://" + *url_str);
    }
    if (!url.is_valid() || IsSensitiveUrl(url)) {
      finish(MakeErrorJson("URL is invalid or blocked"));
      return;
    }
    BrowserWindowInterface* browser = GetLastActiveNormalBrowser();
    if (!browser) {
      finish(MakeErrorJson("No active Avero window"));
      return;
    }
    const bool active = params.FindBool("active").value_or(true);
    browser->OpenGURL(url, active
                               ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
                               : ui::mojom::WindowOpenDisposition::kNewBackgroundTab);
    TabStripModel* strip = browser->GetTabStripModel();
    int id = 0;
    if (strip && strip->count() > 0) {
      int idx = active ? strip->active_index() : (strip->count() - 1);
      if (content::WebContents* wc = strip->GetWebContentsAt(idx)) {
        id = GetOrAssignTabId(st, wc);
      }
    }
    base::DictValue res;
    res.Set("ok", true);
    res.Set("id", id);
    res.Set("url", url.spec());
    finish(base::WriteJson(res).value_or("{\"ok\":true}"));
    return;
  }

  if (method == "get_settings") {
    Profile* prof = profile_weak.get();
    std::string raw = HandleSettingsCall(prof, "get", "");
    std::optional<base::DictValue> d =
        base::JSONReader::ReadDict(raw, base::JSON_PARSE_RFC);
    if (d) {
      if (base::DictValue* b = d->FindDict("bridge")) {
        b->Set("token", "[redacted]");
      }
      base::DictValue res;
      res.Set("ok", true);
      res.Set("settings", std::move(*d));
      finish(base::WriteJson(res).value_or("{\"ok\":true}"));
      return;
    }
    finish(MakeErrorJson("Failed to read settings"));
    return;
  }

  const int tab_id = params.FindInt("tab_id").value_or(0);
  TabLookupResult target = FindAllowedTabById(st, scope, tab_id);
  if (!target.web_contents) {
    finish(MakeErrorJson("Tab not found or not allowed by scope"));
    return;
  }

  if (method == "close_tab") {
    target.browser->GetTabStripModel()->CloseWebContentsAt(
        target.index, TabCloseTypes::CLOSE_USER_GESTURE);
    finish("{\"ok\":true}");
    return;
  }

  if (method == "activate_tab") {
    target.browser->GetTabStripModel()->ActivateTabAt(target.index);
    if (target.browser->GetWindow()) {
      target.browser->GetWindow()->Activate();
    }
    finish("{\"ok\":true}");
    return;
  }

  if (method == "navigate") {
    const std::string* url_str = params.FindString("url");
    if (!url_str || url_str->empty()) {
      finish(MakeErrorJson("Missing url"));
      return;
    }
    GURL url(*url_str);
    if (!url.is_valid()) {
      url = GURL("https://" + *url_str);
    }
    if (!url.is_valid() || IsSensitiveUrl(url)) {
      finish(MakeErrorJson("URL is invalid or blocked"));
      return;
    }
    target.web_contents->GetController().LoadURL(
        url, content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
    base::DictValue res;
    res.Set("ok", true);
    res.Set("url", url.spec());
    finish(base::WriteJson(res).value_or("{\"ok\":true}"));
    return;
  }

  if (method == "reload") {
    const bool ignore_cache = params.FindBool("ignore_cache").value_or(false);
    target.web_contents->GetController().Reload(
        ignore_cache ? content::ReloadType::BYPASSING_CACHE
                     : content::ReloadType::NORMAL,
        true);
    finish("{\"ok\":true}");
    return;
  }

  if (IsSensitiveUrl(target.web_contents->GetLastCommittedURL())) {
    finish(MakeErrorJson("Access to this sensitive page is blocked"));
    return;
  }

  auto eval_transform = [](const base::DictValue& msg) -> std::string {
    if (const base::DictValue* err = msg.FindDict("error")) {
      const std::string* m = err->FindString("message");
      return MakeErrorJson(m ? *m : "CDP error");
    }
    const base::DictValue* res = msg.FindDict("result");
    if (!res) {
      return MakeErrorJson("Empty CDP result");
    }
    if (const base::DictValue* ex = res->FindDict("exceptionDetails")) {
      const std::string* txt = ex->FindString("text");
      return MakeErrorJson(txt ? *txt : "JS exception");
    }
    base::DictValue out;
    out.Set("ok", true);
    if (const base::DictValue* r = res->FindDict("result")) {
      if (const base::Value* val = r->Find("value")) {
        out.Set("value", val->Clone());
      }
    }
    return base::WriteJson(out).value_or("{\"ok\":true}");
  };

  if (method == "get_page_content") {
    const int max_len = std::clamp(
        params.FindInt("max_length").value_or(12000), 100, 100000);
    const std::string expr =
        "(() => {"
        "const max = " + base::NumberToString(max_len) + ";"
        "const text = (document.body && document.body.innerText || '').slice(0, max);"
        "const links = Array.from(document.querySelectorAll('a[href]')).slice(0, 40)"
        ".map(a => ({ text: (a.innerText || '').trim().slice(0, 80), href: a.href }));"
        "return { title: document.title, url: location.href, text, links };"
        "})()";
    base::DictValue cdp_params;
    cdp_params.Set("expression", expr);
    cdp_params.Set("returnByValue", true);
    new BridgeCdpRequest(target.web_contents, "Runtime.evaluate",
                         std::move(cdp_params), make_done_cb(),
                         base::BindOnce(eval_transform));
    return;
  }

  if (method == "click") {
    const std::string* selector = params.FindString("selector");
    if (!selector || selector->empty()) {
      finish(MakeErrorJson("Missing selector"));
      return;
    }
    const std::string expr =
        "(() => {"
        "const el = document.querySelector(" + JsStringLiteral(*selector) + ");"
        "if (!el) return { found: false };"
        "el.scrollIntoView({ block: 'center', inline: 'center' });"
        "el.click();"
        "return { found: true, tag: el.tagName.toLowerCase(), text: (el.innerText || el.value || '').trim().slice(0, 120) };"
        "})()";
    base::DictValue cdp_params;
    cdp_params.Set("expression", expr);
    cdp_params.Set("returnByValue", true);
    new BridgeCdpRequest(target.web_contents, "Runtime.evaluate",
                         std::move(cdp_params), make_done_cb(),
                         base::BindOnce(eval_transform));
    return;
  }

  if (method == "type") {
    const std::string* selector = params.FindString("selector");
    const std::string* text = params.FindString("text");
    if (!selector || selector->empty() || !text) {
      finish(MakeErrorJson("Missing selector or text"));
      return;
    }
    const bool clear = params.FindBool("clear").value_or(true);
    const bool submit = params.FindBool("submit").value_or(false);
    const std::string expr =
        "(() => {"
        "const el = document.querySelector(" + JsStringLiteral(*selector) + ");"
        "if (!el) return { found: false };"
        "el.focus();"
        "const next = " + (clear ? std::string() : "(el.value || '') + ") + JsStringLiteral(*text) + ";"
        "const proto = el.tagName === 'TEXTAREA' ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;"
        "const setter = Object.getOwnPropertyDescriptor(proto, 'value')?.set;"
        "if (setter) setter.call(el, next); else el.value = next;"
        "el.dispatchEvent(new Event('input', { bubbles: true }));"
        "el.dispatchEvent(new Event('change', { bubbles: true }));"
        + (submit ? "if (el.form) el.form.requestSubmit();" : "") +
        "return { found: true, value: el.value };"
        "})()";
    base::DictValue cdp_params;
    cdp_params.Set("expression", expr);
    cdp_params.Set("returnByValue", true);
    new BridgeCdpRequest(target.web_contents, "Runtime.evaluate",
                         std::move(cdp_params), make_done_cb(),
                         base::BindOnce(eval_transform));
    return;
  }

  if (method == "eval_js") {
    const std::string* expression = params.FindString("expression");
    if (!expression) {
      finish(MakeErrorJson("Missing expression"));
      return;
    }
    base::DictValue cdp_params;
    cdp_params.Set("expression", *expression);
    cdp_params.Set("returnByValue", true);
    cdp_params.Set("awaitPromise", true);
    new BridgeCdpRequest(target.web_contents, "Runtime.evaluate",
                         std::move(cdp_params), make_done_cb(),
                         base::BindOnce(eval_transform));
    return;
  }

  if (method == "screenshot") {
    const bool full_page = params.FindBool("full_page").value_or(false);
    base::DictValue cdp_params;
    cdp_params.Set("format", "png");
    cdp_params.Set("captureBeyondViewport", full_page);
    new BridgeCdpRequest(
        target.web_contents, "Page.captureScreenshot", std::move(cdp_params),
        make_done_cb(),
        base::BindOnce([](const base::DictValue& msg) -> std::string {
          if (const base::DictValue* res = msg.FindDict("result")) {
            if (const std::string* b64 = res->FindString("data")) {
              base::DictValue out;
              out.Set("ok", true);
              out.Set("mime_type", "image/png");
              out.Set("data_base64", *b64);
              return base::WriteJson(out).value_or("{\"ok\":true}");
            }
          }
          return MakeErrorJson("Failed to capture screenshot");
        }));
    return;
  }

  if (method == "cdp") {
    const std::string* cdp_method = params.FindString("method");
    if (!cdp_method || !IsAllowedCdpMethod(*cdp_method)) {
      finish(MakeErrorJson("CDP method is missing or not allow-listed"));
      return;
    }
    base::DictValue cdp_params;
    if (const base::DictValue* p = params.FindDict("params")) {
      cdp_params = p->Clone();
    }
    new BridgeCdpRequest(target.web_contents, *cdp_method,
                         std::move(cdp_params), make_done_cb(),
                         BridgeCdpRequest::TransformCallback());
    return;
  }

  finish(MakeErrorJson("Unknown method: " + method));
}

#if BUILDFLAG(IS_WIN)
void SendHttpResponse(SOCKET client,
                      int status,
                      const char* reason,
                      const std::string& body) {
  std::string hdr =
      "HTTP/1.1 " + base::NumberToString(status) + " " + reason +
      "\r\nContent-Type: application/json; charset=utf-8\r\n"
      "Content-Length: " + base::NumberToString(body.size()) +
      "\r\nConnection: close\r\n\r\n" + body;
  size_t sent = 0;
  std::string_view remaining = hdr;
  while (!remaining.empty()) {
    int n = ::send(client, remaining.data(),
                   static_cast<int>(remaining.size()), 0);
    if (n <= 0) {
      break;
    }
    remaining.remove_prefix(static_cast<size_t>(n));
    sent += static_cast<size_t>(n);
  }
  (void)sent;
}

void HandleHttpClient(SOCKET client, int port) {
  DWORD timeout_ms = 5000;
  ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));

  std::string raw;
  raw.reserve(4096);
  char buf[4096];
  size_t header_end = std::string::npos;
  size_t content_length = 0;

  while (raw.size() < kMaxRequestBodyBytes + 16384) {
    int n = ::recv(client, buf, sizeof(buf), 0);
    if (n <= 0) {
      break;
    }
    raw.append(buf, static_cast<size_t>(n));
    if (header_end == std::string::npos) {
      header_end = raw.find("\r\n\r\n");
      if (header_end != std::string::npos) {
        std::string_view hdrs(raw.data(), header_end);
        for (std::string_view line : base::SplitStringPiece(
                 hdrs, "\r\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
          if (base::StartsWith(line, "content-length:",
                               base::CompareCase::INSENSITIVE_ASCII)) {
            size_t cl = 0;
            if (base::StringToSizeT(
                    base::TrimWhitespaceASCII(line.substr(15), base::TRIM_ALL),
                    &cl)) {
              content_length = cl;
            }
          }
        }
        if (content_length > kMaxRequestBodyBytes) {
          SendHttpResponse(client, 413, "Payload Too Large",
                           MakeErrorJson("Request too large"));
          return;
        }
      }
    }
    if (header_end != std::string::npos &&
        raw.size() >= header_end + 4 + content_length) {
      break;
    }
  }

  if (header_end == std::string::npos) {
    SendHttpResponse(client, 400, "Bad Request", MakeErrorJson("Bad HTTP"));
    return;
  }

  std::string_view hdrs(raw.data(), header_end);
  std::vector<std::string_view> lines = base::SplitStringPiece(
      hdrs, "\r\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  if (lines.empty() || !base::StartsWith(lines[0], "POST /rpc ")) {
    SendHttpResponse(client, 404, "Not Found", MakeErrorJson("Use POST /rpc"));
    return;
  }

  bool has_origin = false;
  std::string host;
  std::string auth;
  for (size_t i = 1; i < lines.size(); ++i) {
    const size_t colon = lines[i].find(':');
    if (colon == std::string_view::npos) {
      continue;
    }
    std::string key = base::ToLowerASCII(lines[i].substr(0, colon));
    std::string_view val =
        base::TrimWhitespaceASCII(lines[i].substr(colon + 1), base::TRIM_ALL);
    if (key == "origin") {
      has_origin = true;
    } else if (key == "host") {
      host = base::ToLowerASCII(val);
    } else if (key == "authorization") {
      auth = std::string(val);
    }
  }

  if (has_origin) {
    SendHttpResponse(client, 403, "Forbidden",
                     MakeErrorJson("Origin header rejected"));
    return;
  }
  const std::string port_s = base::NumberToString(port);
  if (host != ("127.0.0.1:" + port_s) && host != ("localhost:" + port_s)) {
    SendHttpResponse(client, 403, "Forbidden",
                     MakeErrorJson("Invalid Host header"));
    return;
  }

  std::string expected_token;
  {
    base::AutoLock lock(GetState().lock);
    expected_token = GetState().token;
  }
  std::string_view bearer;
  if (base::StartsWith(auth, "Bearer ", base::CompareCase::INSENSITIVE_ASCII)) {
    bearer = base::TrimWhitespaceASCII(std::string_view(auth).substr(7),
                                       base::TRIM_ALL);
  }
  if (!ConstantTimeEquals(bearer, expected_token)) {
    SendHttpResponse(client, 401, "Unauthorized",
                     MakeErrorJson("Invalid token"));
    return;
  }

  std::string_view body =
      std::string_view(raw).substr(header_end + 4, content_length);
  std::optional<base::DictValue> rpc =
      base::JSONReader::ReadDict(body, base::JSON_PARSE_RFC);
  if (!rpc) {
    SendHttpResponse(client, 400, "Bad Request", MakeErrorJson("Invalid JSON"));
    return;
  }
  const std::string* method = rpc->FindString("method");
  if (!method || method->empty()) {
    SendHttpResponse(client, 400, "Bad Request",
                     MakeErrorJson("Missing method"));
    return;
  }
  base::DictValue params;
  if (const base::DictValue* p = rpc->FindDict("params")) {
    params = p->Clone();
  }

  auto out_json = std::make_shared<std::string>();
  base::WaitableEvent done(base::WaitableEvent::ResetPolicy::MANUAL,
                           base::WaitableEvent::InitialState::NOT_SIGNALED);
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&ExecuteRpcOnUiThread, *method,
                                std::move(params), out_json, &done));
  if (!done.TimedWait(base::Seconds(kRpcTimeoutSeconds))) {
    SendHttpResponse(client, 504, "Gateway Timeout",
                     MakeErrorJson("Browser UI thread timeout"));
    return;
  }

  BridgeState& st = GetState();
  st.commands_count.fetch_add(1, std::memory_order_relaxed);
  st.last_activity_ms.store(NowEpochMs(), std::memory_order_relaxed);
  SendHttpResponse(client, 200, "OK", *out_json);
}

void RunServerLoop(int port) {
  BridgeState& st = GetState();
  SOCKET listen_sock = INVALID_SOCKET;
  {
    base::AutoLock lock(st.lock);
    listen_sock = st.listen_socket;
  }
  while (!st.stop_requested.load(std::memory_order_relaxed) &&
         listen_sock != INVALID_SOCKET) {
    fd_set fds;
    FD_ZERO(&fds);
    UNSAFE_TODO(FD_SET(listen_sock, &fds));
    timeval tv{0, 250000};
    int rc = ::select(0, &fds, nullptr, nullptr, &tv);
    if (rc < 0) {
      break;
    }
    if (rc == 0) {
      continue;
    }
    SOCKET client = ::accept(listen_sock, nullptr, nullptr);
    if (client == INVALID_SOCKET) {
      continue;
    }
    HandleHttpClient(client, port);
    ::closesocket(client);
  }
  st.running.store(false, std::memory_order_relaxed);
}
#endif

void StopBridgeServer() {
  BridgeState& st = GetState();
  st.stop_requested.store(true, std::memory_order_relaxed);
#if BUILDFLAG(IS_WIN)
  SOCKET s = INVALID_SOCKET;
  {
    base::AutoLock lock(st.lock);
    s = st.listen_socket;
    st.listen_socket = INVALID_SOCKET;
  }
  if (s != INVALID_SOCKET) {
    ::closesocket(s);
  }
#endif
  if (st.server_thread.joinable()) {
    st.server_thread.join();
  }
  st.running.store(false, std::memory_order_relaxed);
}

bool StartBridgeServer() {
  StopBridgeServer();
#if BUILDFLAG(IS_WIN)
  static bool wsa_ok = []() {
    WSADATA wsa{};
    return ::WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
  }();
  if (!wsa_ok) {
    return false;
  }

  BridgeState& st = GetState();
  int port = kDefaultPort;
  {
    base::AutoLock lock(st.lock);
    port = st.port;
  }

  SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) {
    return false;
  }
  BOOL reuse = TRUE;
  ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&reuse), sizeof(reuse));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
  addr.sin_port = ::htons(static_cast<u_short>(port));

  if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0 ||
      ::listen(s, SOMAXCONN) != 0) {
    ::closesocket(s);
    return false;
  }

  {
    base::AutoLock lock(st.lock);
    st.listen_socket = s;
  }
  st.stop_requested.store(false, std::memory_order_relaxed);
  st.running.store(true, std::memory_order_relaxed);
  st.server_thread = std::thread(&RunServerLoop, port);
  return true;
#else
  return false;
#endif
}

}  // namespace

void InitAgentBridge(Profile* profile) {
  if (!profile || profile->IsOffTheRecord()) {
    return;
  }
  BridgeState& st = GetState();
  bool should_start = false;
  {
    base::AutoLock lock(st.lock);
    LoadConfigLocked(st, profile);
    should_start = st.enabled;
    if (should_start && st.token.empty()) {
      st.token = GenerateToken();
      SaveConfigLocked(st);
    }
  }
  if (should_start) {
    StartBridgeServer();
  }
}

base::DictValue ReadAgentBridgeDict(Profile* profile) {
  BridgeState& st = GetState();
  base::DictValue d;
  {
    base::AutoLock lock(st.lock);
    if (st.profile_dir.empty() && profile) {
      LoadConfigLocked(st, profile);
    }
    const int64_t last_ms = st.last_activity_ms.load(std::memory_order_relaxed);
    const bool running = st.running.load(std::memory_order_relaxed);
    const bool connected =
        running && last_ms > 0 && (NowEpochMs() - last_ms) < kConnectedWindowMs;

    d.Set("enabled", st.enabled);
    d.Set("port", st.port);
    d.Set("scope", st.scope);
    d.Set("token", st.token);
    d.Set("running", running);
    d.Set("connected", connected);
    d.Set("commands_count",
          static_cast<double>(st.commands_count.load(std::memory_order_relaxed)));
    d.Set("last_activity_ms", static_cast<double>(last_ms));
    d.Set("mcp_exe_path", GetMcpExePath());
  }
  return d;
}

base::DictValue UpdateAgentBridgeDict(Profile* profile,
                                      const std::string& json_body) {
  std::optional<base::DictValue> in =
      base::JSONReader::ReadDict(json_body, base::JSON_PARSE_RFC);
  if (!in) {
    return ReadAgentBridgeDict(profile);
  }

  BridgeState& st = GetState();
  bool restart_needed = false;
  bool should_run = false;
  {
    base::AutoLock lock(st.lock);
    if (profile && st.profile_dir.empty()) {
      LoadConfigLocked(st, profile);
    }
    if (std::optional<bool> en = in->FindBool("enabled")) {
      if (st.enabled != *en) {
        st.enabled = *en;
        restart_needed = true;
      }
      if (st.enabled && st.token.empty()) {
        st.token = GenerateToken();
      }
    }
    if (std::optional<int> port = in->FindInt("port")) {
      int clamped = (*port >= 1024 && *port <= 65535) ? *port : kDefaultPort;
      if (st.port != clamped) {
        st.port = clamped;
        restart_needed = true;
      }
    }
    if (const std::string* scope = in->FindString("scope")) {
      st.scope = (*scope == "active") ? "active" : "all";
    }
    if (in->FindBool("regenerate_token").value_or(false)) {
      st.token = GenerateToken();
      st.last_activity_ms.store(0, std::memory_order_relaxed);
    }
    if (in->FindBool("disconnect").value_or(false)) {
      st.token = GenerateToken();
      st.last_activity_ms.store(0, std::memory_order_relaxed);
    }
    SaveConfigLocked(st);
    should_run = st.enabled;
  }

  if (restart_needed || (should_run && !st.running.load())) {
    if (should_run) {
      StartBridgeServer();
    } else {
      StopBridgeServer();
      st.last_activity_ms.store(0, std::memory_order_relaxed);
    }
  }
  return ReadAgentBridgeDict(profile);
}

}  // namespace avero
