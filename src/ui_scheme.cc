#include "src/ui_scheme.h"

#include "include/base/cef_callback.h"
#include "include/cef_parser.h"
#include "include/cef_path_util.h"
#include "include/cef_scheme.h"
#include "include/cef_stream.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_stream_resource_handler.h"
#include "src/browser_window.h"

namespace avero {

const char kNewTabUrl[] = "avero://ui/newtab.html";
const char kStripUrl[] = "avero://ui/strip.html";

namespace {

#if defined(OS_WIN)
const char kSep = '\\';
#else
const char kSep = '/';
#endif

CefRefPtr<CefResourceHandler> TextResponse(int status, const std::string& t) {
  CefRefPtr<CefStreamReader> stream = CefStreamReader::CreateForData(
      const_cast<char*>(t.data()), t.size());
  // CreateForData не копирует данные, поэтому |t| должна жить всё время
  // (ниже передаются только статические строки).
  return new CefStreamResourceHandler(status, "OK", "text/plain",
                                      CefResponse::HeaderMap(), stream);
}

void RunCommandOnUI(int browser_id, std::string action, std::string arg) {
  CefRefPtr<BrowserWindow> win = BrowserWindow::Get();
  // Команды принимаем только от полосы вкладок, а не от веб-страниц.
  if (win && win->IsStripBrowser(browser_id)) {
    win->HandleUICommand(action, arg);
  }
}

class UISchemeHandlerFactory : public CefSchemeHandlerFactory {
 public:
  CefRefPtr<CefResourceHandler> Create(CefRefPtr<CefBrowser> browser,
                                       CefRefPtr<CefFrame> frame,
                                       const CefString& scheme_name,
                                       CefRefPtr<CefRequest> request) override {
    CefURLParts parts;
    if (!CefParseURL(request->GetURL(), parts)) {
      return nullptr;
    }
    std::string path = CefString(&parts.path).ToString();  // "/strip.html"
    if (!path.empty() && path[0] == '/') {
      path.erase(0, 1);
    }

    static const std::string kOk = "ok";
    static const std::string kNotFound = "not found";

    // ---- Команды ----
    if (path.rfind("cmd/", 0) == 0) {
      std::string rest = path.substr(4);
      std::string action = rest, arg;
      const size_t slash = rest.find('/');
      if (slash != std::string::npos) {
        action = rest.substr(0, slash);
        arg = CefURIDecode(rest.substr(slash + 1), true,
                           UU_SPACES).ToString();
      }
      const int id = browser ? browser->GetIdentifier() : 0;
      CefPostTask(TID_UI, base::BindOnce(&RunCommandOnUI, id, action, arg));
      return TextResponse(200, kOk);
    }

    // ---- Файлы интерфейса ----
    if (path.empty() || path.find("..") != std::string::npos ||
        path.find('\\') != std::string::npos) {
      return TextResponse(404, kNotFound);
    }
    std::string file = UIDirectory() + kSep + path;
#if defined(OS_WIN)
    for (char& c : file) {
      if (c == '/') {
        c = '\\';
      }
    }
#endif
    CefRefPtr<CefStreamReader> stream = CefStreamReader::CreateForFile(file);
    if (!stream) {
      return TextResponse(404, kNotFound);
    }
    std::string ext;
    const size_t dot = path.rfind('.');
    if (dot != std::string::npos) {
      ext = path.substr(dot + 1);
    }
    std::string mime = CefGetMimeType(ext).ToString();
    if (mime.empty()) {
      mime = "application/octet-stream";
    }
    CefResponse::HeaderMap headers;
    headers.insert(std::make_pair("Cache-Control", "no-store"));
    return new CefStreamResourceHandler(200, "OK", mime, headers, stream);
  }

 private:
  IMPLEMENT_REFCOUNTING(UISchemeHandlerFactory);
};

}  // namespace

std::string UIDirectory() {
  CefString exe_dir;
  CefGetPath(PK_DIR_EXE, exe_dir);
  return exe_dir.ToString() + kSep + "avero_ui";
}

void RegisterUISchemeHandler() {
  CefRegisterSchemeHandlerFactory("avero", "ui", new UISchemeHandlerFactory());
}

}  // namespace avero
