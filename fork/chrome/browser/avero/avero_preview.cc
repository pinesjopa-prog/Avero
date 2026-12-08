#include "chrome/browser/avero/avero_preview.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "content/public/common/referrer.h"
#include "content/public/common/url_constants.h"
#include "net/base/filename_util.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_content_disposition.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/pdfium/public/fpdfview.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "ui/gfx/codec/png_codec.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <knownfolders.h>
#include <shellapi.h>
#include <shlobj.h>
#endif

namespace avero {

namespace {

constexpr size_t kMaxPreviewBytes = 50 * 1024 * 1024;  // 50 MB cap
constexpr size_t kMaxCachedSessions = 12;

std::atomic<bool> g_file_preview_enabled{true};

constexpr net::NetworkTrafficAnnotationTag kPreviewFetchAnnotation =
    net::DefineNetworkTrafficAnnotation("avero_file_preview", R"(
      semantics {
        sender: "Avero Local File Preview"
        description: "Downloads the document opened by the user so Avero can render a local preview in a dedicated window and save it on request."
        trigger: "User clicks a link to a PDF, Word, Excel, PowerPoint, or text document."
        data: "Standard HTTP request with session cookies for the user-clicked URL."
        destination: WEBSITE
      }
      policy {
        cookies_allowed: YES
        cookies_store: "user"
        setting: "Enabled by default; toggleable in Avero Browser settings."
        policy_exception_justification: "Not applicable for independent fork."
      })");

constexpr auto kPreviewUiAssets = std::to_array<std::string_view>({
    "preview.html",
    "preview.css",
    "preview.js",
    "icon.png",
});

// Extensions that always trigger preview on file:// and non-HTML http(s)://
constexpr auto kDocExtensions = std::to_array<std::string_view>({
    "pdf",  "docx", "doc",  "xlsx", "xls",  "pptx", "odt",  "ods",
    "odp",  "rtf",  "csv",  "tsv",  "md",   "markdown", "txt", "log",
    "json", "xml",
});

// Strong document extensions intercepted even without Content-Disposition
constexpr auto kStrongDocExtensions = std::to_array<std::string_view>({
    "pdf", "docx", "doc", "xlsx", "xls", "pptx", "odt", "ods", "odp", "rtf",
    "csv", "tsv",
});

bool IsInList(std::string_view ext, base::span<const std::string_view> list) {
  for (std::string_view item : list) {
    if (ext == item) {
      return true;
    }
  }
  return false;
}

std::string NormalizeExtension(std::string_view filename_or_path) {
  const size_t slash = filename_or_path.find_last_of("/\\");
  std::string_view base = (slash == std::string_view::npos)
                              ? filename_or_path
                              : filename_or_path.substr(slash + 1);
  const size_t dot = base.rfind('.');
  if (dot == std::string_view::npos || dot + 1 >= base.size()) {
    return "";
  }
  return base::ToLowerASCII(base.substr(dot + 1));
}

std::string ExtensionFromMime(std::string_view mime_raw) {
  std::string mime = base::ToLowerASCII(mime_raw);
  const size_t semi = mime.find(';');
  if (semi != std::string::npos) {
    mime.resize(semi);
  }
  base::TrimWhitespaceASCII(mime, base::TRIM_ALL, &mime);

  if (mime == "application/pdf") return "pdf";
  if (mime ==
      "application/vnd.openxmlformats-officedocument.wordprocessingml.document")
    return "docx";
  if (mime == "application/msword") return "doc";
  if (mime ==
      "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet")
    return "xlsx";
  if (mime == "application/vnd.ms-excel") return "xls";
  if (mime ==
      "application/vnd.openxmlformats-officedocument.presentationml.presentation")
    return "pptx";
  if (mime == "application/vnd.oasis.opendocument.text") return "odt";
  if (mime == "application/vnd.oasis.opendocument.spreadsheet") return "ods";
  if (mime == "application/vnd.oasis.opendocument.presentation") return "odp";
  if (mime == "application/rtf" || mime == "text/rtf") return "rtf";
  if (mime == "text/csv" || mime == "application/csv") return "csv";
  if (mime == "text/tab-separated-values") return "tsv";
  if (mime == "text/markdown" || mime == "text/x-markdown") return "md";
  return "";
}

std::string SanitizeFilename(std::string name, std::string_view fallback_ext) {
  // Strip any directory components.
  const size_t slash = name.find_last_of("/\\");
  if (slash != std::string::npos) {
    name = name.substr(slash + 1);
  }
  // Replace invalid Windows filename chars.
  for (char& ch : name) {
    const unsigned char u = static_cast<unsigned char>(ch);
    if (u < 32 || ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
        ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*') {
      ch = '_';
    }
  }
  base::TrimWhitespaceASCII(name, base::TRIM_ALL, &name);
  while (!name.empty() && (name.back() == '.' || name.back() == ' ')) {
    name.pop_back();
  }
  if (name.empty() || name == "." || name == "..") {
    name = "document";
    if (!fallback_ext.empty()) {
      name.push_back('.');
      name.append(fallback_ext);
    }
  } else if (!fallback_ext.empty() && NormalizeExtension(name).empty()) {
    name.push_back('.');
    name.append(fallback_ext);
  }
  return name;
}

std::string ExtractFilenameFromUrl(const GURL& url,
                                   std::string_view fallback_ext) {
  std::string_view path = url.path();
  const size_t slash = path.rfind('/');
  std::string_view raw =
      (slash == std::string_view::npos) ? path : path.substr(slash + 1);
  std::string decoded = base::UnescapeURLComponent(
      raw, base::UnescapeRule::SPACES |
               base::UnescapeRule::URL_SPECIAL_CHARS_EXCEPT_PATH_SEPARATORS |
               base::UnescapeRule::PATH_SEPARATORS);
  return SanitizeFilename(std::move(decoded), fallback_ext);
}

base::FilePath GetDownloadsDir() {
#if BUILDFLAG(IS_WIN)
  PWSTR path = nullptr;
  if (SUCCEEDED(
          ::SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &path)) &&
      path) {
    base::FilePath result(path);
    ::CoTaskMemFree(path);
    return result;
  }
#endif
  base::FilePath home;
  base::PathService::Get(base::DIR_HOME, &home);
  return home.AppendASCII("Downloads");
}

base::FilePath MakeUniquePath(const base::FilePath& dir,
                              const std::string& filename_utf8) {
  base::FilePath base_name = base::FilePath::FromUTF8Unsafe(filename_utf8);
  base::FilePath candidate = dir.Append(base_name);
  if (!base::PathExists(candidate)) {
    return candidate;
  }
  const base::FilePath stem = base_name.RemoveExtension();
  const base::FilePath::StringType ext = base_name.Extension();
  for (int i = 1; i < 1000; ++i) {
    base::FilePath numbered = dir.Append(
        stem.value() +
        base::FilePath::FromUTF8Unsafe(base::StringPrintf(" (%d)", i)).value() +
        ext);
    if (!base::PathExists(numbered)) {
      return numbered;
    }
  }
  return candidate;
}

// Serialized PDFium worker: pdf.cc uses ScopedSdkInitializer (global PDFium
// SDK state), so all chrome_pdf::* calls MUST run sequentially.
scoped_refptr<base::SequencedTaskRunner> GetPdfTaskRunner() {
  static base::NoDestructor<scoped_refptr<base::SequencedTaskRunner>> runner(
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE}));
  return *runner;
}

// ---- Session & Bypass Store ----

struct PdfInfoResult {
  int pages = 0;
  std::vector<std::pair<float, float>> sizes;
};

struct PreviewSession {
  std::string id;
  GURL source_url;
  std::string filename;
  std::string ext;
  std::string mime;
  bool is_local = false;
  bool is_off_the_record = false;
  bool loaded = false;
  bool too_large = false;
  int64_t expected_size = -1;
  std::string error;
  std::shared_ptr<std::string> bytes;
  PdfInfoResult pdf_info;
};

class PreviewStore {
 public:
  static PreviewStore& Get() {
    static base::NoDestructor<PreviewStore> instance;
    return *instance;
  }

  std::string CreateSession(const GURL& url,
                            std::string filename,
                            std::string ext,
                            std::string mime,
                            bool is_local,
                            bool is_off_the_record,
                            int64_t expected_size) {
    base::AutoLock lock(lock_);
    const uint64_t seq = ++next_id_;
    const std::string id = base::NumberToString(seq);
    auto session = std::make_shared<PreviewSession>();
    session->id = id;
    session->source_url = url;
    session->filename = std::move(filename);
    session->ext = std::move(ext);
    session->mime = std::move(mime);
    session->is_local = is_local;
    session->is_off_the_record = is_off_the_record;
    session->expected_size = expected_size;

    sessions_[id] = std::move(session);
    order_.push_back(id);
    while (order_.size() > kMaxCachedSessions) {
      sessions_.erase(order_.front());
      order_.pop_front();
    }
    return id;
  }

  std::shared_ptr<PreviewSession> GetSession(const std::string& id) {
    base::AutoLock lock(lock_);
    auto it = sessions_.find(id);
    return (it == sessions_.end()) ? nullptr : it->second;
  }

  void AddBypass(const GURL& url) {
    base::AutoLock lock(lock_);
    const base::TimeTicks now = base::TimeTicks::Now();
    // Prune expired entries.
    for (auto it = bypass_.begin(); it != bypass_.end();) {
      if (it->second <= now) {
        it = bypass_.erase(it);
      } else {
        ++it;
      }
    }
    bypass_[url.spec()] = now + base::Seconds(20);
  }

  bool ConsumeBypass(const GURL& url) {
    base::AutoLock lock(lock_);
    auto it = bypass_.find(url.spec());
    if (it == bypass_.end()) {
      return false;
    }
    const bool valid = it->second > base::TimeTicks::Now();
    bypass_.erase(it);
    return valid;
  }

 private:
  base::Lock lock_;
  uint64_t next_id_ = 0;
  std::map<std::string, std::shared_ptr<PreviewSession>> sessions_;
  std::deque<std::string> order_;
  std::map<std::string, base::TimeTicks> bypass_;
};

// ---- Helper: Open dedicated preview popup window ----

void OpenPreviewPopupWindow(base::WeakPtr<content::WebContents> source_wc,
                            GURL preview_url,
                            bool close_empty_source_tab) {
  if (!source_wc) {
    return;
  }
  content::OpenURLParams params(
      preview_url, content::Referrer(), WindowOpenDisposition::kNewPopup,
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, /*is_renderer_initiated=*/false);
  source_wc->OpenURL(params, base::NullCallback());

  if (close_empty_source_tab && source_wc) {
    source_wc->Close();
  }
}

// ---- NavigationThrottle for intercepting previewable files ----

class AveroPreviewThrottle : public content::NavigationThrottle {
 public:
  explicit AveroPreviewThrottle(content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}
  ~AveroPreviewThrottle() override = default;

  ThrottleCheckResult WillStartRequest() override {
    if (!IsFilePreviewEnabled()) {
      return PROCEED;
    }
    content::NavigationHandle* handle = navigation_handle();
    if (!handle || !handle->IsInPrimaryMainFrame()) {
      return PROCEED;
    }
    const GURL& url = handle->GetURL();
    if (!url.SchemeIsFile()) {
      return PROCEED;
    }
    if (PreviewStore::Get().ConsumeBypass(url)) {
      return PROCEED;
    }
    base::FilePath local_path;
    if (!net::FileURLToFilePath(url, &local_path)) {
      return PROCEED;
    }
    const std::string ext =
        NormalizeExtension(local_path.AsUTF8Unsafe());
    if (!IsInList(ext, kDocExtensions)) {
      return PROCEED;
    }

    content::WebContents* wc = handle->GetWebContents();
    if (!wc) {
      return PROCEED;
    }
    Profile* profile = Profile::FromBrowserContext(wc->GetBrowserContext());
    const bool is_otr = profile && profile->IsOffTheRecord();
    const std::string fname =
        SanitizeFilename(local_path.BaseName().AsUTF8Unsafe(), ext);

    const std::string id = PreviewStore::Get().CreateSession(
        url, fname, ext, /*mime=*/"", /*is_local=*/true, is_otr, -1);
    LaunchPopupForSession(wc, id);
    return CANCEL_AND_IGNORE;
  }

  ThrottleCheckResult WillProcessResponse() override {
    if (!IsFilePreviewEnabled()) {
      return PROCEED;
    }
    content::NavigationHandle* handle = navigation_handle();
    if (!handle || !handle->IsInPrimaryMainFrame() || handle->IsPost()) {
      return PROCEED;
    }
    const GURL& url = handle->GetURL();
    if (!url.SchemeIsHTTPOrHTTPS()) {
      return PROCEED;
    }
    if (PreviewStore::Get().ConsumeBypass(url)) {
      return PROCEED;
    }
    const net::HttpResponseHeaders* headers = handle->GetResponseHeaders();
    if (!headers) {
      return PROCEED;
    }
    const int status = headers->response_code();
    if (status < 200 || status >= 300) {
      return PROCEED;
    }

    std::string mime;
    headers->GetMimeType(&mime);
    mime = base::ToLowerASCII(mime);

    // Never hijack regular HTML web pages.
    if (mime == "text/html" || mime == "application/xhtml+xml") {
      return PROCEED;
    }

    std::string cd_filename;
    bool is_attachment = false;
    if (std::optional<std::string> cd_header =
            headers->GetNormalizedHeader("Content-Disposition")) {
      net::HttpContentDisposition cd(*cd_header, "");
      is_attachment = cd.is_attachment();
      cd_filename = cd.filename();
    }

    std::string ext = ExtensionFromMime(mime);
    if (ext.empty() && !cd_filename.empty()) {
      const std::string cd_ext = NormalizeExtension(cd_filename);
      if (IsInList(cd_ext, kDocExtensions)) {
        ext = cd_ext;
      }
    }
    if (ext.empty()) {
      const std::string url_ext = NormalizeExtension(url.path());
      if (IsInList(url_ext, kStrongDocExtensions)) {
        ext = url_ext;
      } else if (IsInList(url_ext, kDocExtensions) &&
                 (is_attachment || mime == "text/plain" ||
                  mime == "application/octet-stream" ||
                  mime == "application/json" || mime == "application/xml" ||
                  mime == "text/xml")) {
        ext = url_ext;
      }
    }

    if (ext.empty()) {
      return PROCEED;
    }

    content::WebContents* wc = handle->GetWebContents();
    if (!wc) {
      return PROCEED;
    }
    Profile* profile = Profile::FromBrowserContext(wc->GetBrowserContext());
    const bool is_otr = profile && profile->IsOffTheRecord();
    const std::string fname =
        cd_filename.empty() ? ExtractFilenameFromUrl(url, ext)
                            : SanitizeFilename(cd_filename, ext);
    const auto content_len_opt = headers->GetContentLength();
    const int64_t content_len =
        content_len_opt.has_value()
            ? static_cast<int64_t>(content_len_opt->InBytes())
            : -1;

    const std::string id = PreviewStore::Get().CreateSession(
        url, fname, ext, mime, /*is_local=*/false, is_otr, content_len);
    LaunchPopupForSession(wc, id);
    return CANCEL_AND_IGNORE;
  }

  const char* GetNameForLogging() override { return "AveroPreviewThrottle"; }

 private:
  void LaunchPopupForSession(content::WebContents* wc, const std::string& id) {
    const GURL preview_url(
        base::StringPrintf("chrome://%s/?id=%s", kAveroPreviewHost, id.c_str()));
    // Close empty target="_blank" tab that has no history so we don't leave a
    // blank tab behind next to the popup window.
    const bool close_empty =
        wc->HasOpener() && wc->GetController().GetEntryCount() == 0;
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&OpenPreviewPopupWindow, wc->GetWeakPtr(),
                                  preview_url, close_empty));
  }
};

// ---- PDFium background helpers (V8 disabled, 100% browser-process safe) ----

void EnsurePdfiumInitialized() {
  static bool initialized = false;
  if (initialized) {
    return;
  }
  FPDF_LIBRARY_CONFIG config{};
  config.version = 2;
  config.m_pUserFontPaths = nullptr;
  config.m_pIsolate = nullptr;
  config.m_v8EmbedderSlot = 0;
  FPDF_InitLibraryWithConfig(&config);
  initialized = true;
}

PdfInfoResult InspectPdfOnSeq(std::shared_ptr<std::string> bytes) {
  PdfInfoResult info;
  if (!bytes || bytes->empty()) {
    return info;
  }
  EnsurePdfiumInitialized();
  FPDF_DOCUMENT doc =
      FPDF_LoadMemDocument64(bytes->data(), bytes->size(), nullptr);
  if (!doc) {
    return info;
  }
  const int pages = FPDF_GetPageCount(doc);
  if (pages > 0) {
    info.pages = pages;
    const int capped = std::min(pages, 300);
    info.sizes.reserve(capped);
    for (int i = 0; i < capped; ++i) {
      double w = 595.0;
      double h = 842.0;
      if (FPDF_GetPageSizeByIndex(doc, i, &w, &h) && w > 0 && h > 0) {
        info.sizes.emplace_back(static_cast<float>(w), static_cast<float>(h));
      } else {
        info.sizes.emplace_back(595.0f, 842.0f);
      }
    }
  }
  FPDF_CloseDocument(doc);
  return info;
}

std::string RenderPdfPageDataUrlOnSeq(std::shared_ptr<std::string> bytes,
                                      int page_index,
                                      int dpi) {
  if (!bytes || bytes->empty() || page_index < 0) {
    return "";
  }
  EnsurePdfiumInitialized();
  FPDF_DOCUMENT doc =
      FPDF_LoadMemDocument64(bytes->data(), bytes->size(), nullptr);
  if (!doc) {
    return "";
  }
  double pt_w = 595.0;
  double pt_h = 842.0;
  if (!FPDF_GetPageSizeByIndex(doc, page_index, &pt_w, &pt_h) || pt_w <= 0 ||
      pt_h <= 0) {
    FPDF_CloseDocument(doc);
    return "";
  }
  FPDF_PAGE page = FPDF_LoadPage(doc, page_index);
  if (!page) {
    FPDF_CloseDocument(doc);
    return "";
  }

  dpi = std::clamp(dpi, 72, 240);
  const double scale = static_cast<double>(dpi) / 72.0;
  const int px_w =
      std::clamp(static_cast<int>(std::lround(pt_w * scale)), 100, 2600);
  const int px_h =
      std::clamp(static_cast<int>(std::lround(pt_h * scale)), 100, 3600);

  SkBitmap bitmap;
  bitmap.allocPixels(
      SkImageInfo::Make(px_w, px_h, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
  bitmap.eraseColor(SK_ColorWHITE);

  FPDF_BITMAP fpdf_bmp = FPDFBitmap_CreateEx(
      px_w, px_h, FPDFBitmap_BGRA, bitmap.getPixels(),
      static_cast<int>(bitmap.rowBytes()));
  if (fpdf_bmp) {
    FPDF_RenderPageBitmap(fpdf_bmp, page, 0, 0, px_w, px_h, 0,
                          FPDF_ANNOT | FPDF_LCD_TEXT);
    FPDFBitmap_Destroy(fpdf_bmp);
  }
  FPDF_ClosePage(page);
  FPDF_CloseDocument(doc);

  auto png = gfx::PNGCodec::FastEncodeBGRASkBitmap(
      bitmap, /*discard_transparency=*/true);
  if (!png) {
    return "";
  }
  return "data:image/png;base64," + base::Base64Encode(*png);
}

std::string EncodeBytesBase64OnPool(std::shared_ptr<std::string> bytes) {
  if (!bytes || bytes->empty()) {
    return "";
  }
  return base::Base64Encode(base::as_byte_span(*bytes));
}

// ---- Disk I/O helpers ----

struct LocalReadResult {
  bool ok = false;
  bool too_large = false;
  int64_t file_size = -1;
  std::string data;
  std::string error;
};

LocalReadResult ReadLocalFileOnPool(const GURL& file_url) {
  LocalReadResult out;
  base::FilePath path;
  if (!net::FileURLToFilePath(file_url, &path)) {
    out.error = "Некорректный путь к файлу";
    return out;
  }
  std::optional<int64_t> sz = base::GetFileSize(path);
  if (!sz.has_value()) {
    out.error = "Не удалось открыть файл на диске";
    return out;
  }
  out.file_size = *sz;
  if (*sz > static_cast<int64_t>(kMaxPreviewBytes)) {
    out.too_large = true;
    out.error = "Файл больше 50 МБ — откройте или скачайте его напрямую";
    return out;
  }
  if (!base::ReadFileToStringWithMaxSize(path, &out.data, kMaxPreviewBytes)) {
    out.error = "Ошибка чтения локального файла";
    return out;
  }
  out.ok = true;
  return out;
}

struct SaveDownloadResult {
  bool ok = false;
  std::string filename;
  std::string path;
  std::string error;
};

SaveDownloadResult SaveBytesToDownloadsOnPool(
    const std::string& filename_utf8,
    std::shared_ptr<std::string> bytes) {
  SaveDownloadResult out;
  if (!bytes) {
    out.error = "Данные файла ещё не загружены";
    return out;
  }
  const base::FilePath dir = GetDownloadsDir();
  base::CreateDirectory(dir);
  const base::FilePath dest = MakeUniquePath(dir, filename_utf8);
  if (!base::WriteFile(dest, base::as_byte_span(*bytes))) {
    out.error = "Не удалось сохранить файл в папку «Загрузки»";
    return out;
  }
  out.ok = true;
  out.filename = dest.BaseName().AsUTF8Unsafe();
  out.path = dest.AsUTF8Unsafe();
  return out;
}

void RevealInExplorerOnPool(const std::string& path_utf8) {
#if BUILDFLAG(IS_WIN)
  if (path_utf8.empty()) {
    return;
  }
  std::wstring wpath = base::UTF8ToWide(path_utf8);
  std::wstring args = L"/select,\"" + wpath + L"\"";
  ::ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr,
                  SW_SHOWNORMAL);
#endif
}

// ---- WebUI DataSource serving static assets + raw.bin + pdf-page.png ----

std::string StripQuery(std::string_view raw_path) {
  const size_t cut = raw_path.find_first_of("?#");
  std::string_view p =
      (cut == std::string_view::npos) ? raw_path : raw_path.substr(0, cut);
  while (!p.empty() && p.front() == '/') {
    p.remove_prefix(1);
  }
  if (p.empty() || p == "index.html") {
    return "preview.html";
  }
  return std::string(p);
}

bool ShouldHandlePreviewRequest(const std::string& path) {
  const std::string clean = StripQuery(path);
  for (std::string_view allowed : kPreviewUiAssets) {
    if (clean == allowed) {
      return true;
    }
  }
  return false;
}

scoped_refptr<base::RefCountedMemory> ReadUiAssetOnPool(
    const base::FilePath& file_path) {
  std::string data;
  if (!base::ReadFileToString(file_path, &data)) {
    return base::MakeRefCounted<base::RefCountedString>();
  }
  return base::MakeRefCounted<base::RefCountedString>(std::move(data));
}

void HandlePreviewAssetRequest(
    const std::string& path,
    content::WebUIDataSource::GotDataCallback callback) {
  const std::string clean = StripQuery(path);
  base::FilePath exe_dir;
  if (!base::PathService::Get(base::DIR_EXE, &exe_dir)) {
    std::move(callback).Run(base::MakeRefCounted<base::RefCountedString>());
    return;
  }
  const base::FilePath asset =
      exe_dir.AppendASCII("avero_ui").AppendASCII(clean);
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ReadUiAssetOnPool, asset), std::move(callback));
}

// ---- WebUI Message Handler (chrome.send IPC) ----

base::DictValue BuildMetaDict(const PreviewSession& s) {
  base::DictValue out;
  out.Set("ok", s.loaded && s.error.empty());
  out.Set("id", s.id);
  out.Set("filename", s.filename);
  out.Set("ext", s.ext);
  out.Set("mime", s.mime);
  out.Set("sourceUrl", s.source_url.spec());
  out.Set("host", s.is_local ? "Локальный файл" : std::string(s.source_url.host()));
  out.Set("isLocal", s.is_local);
  out.Set("tooLarge", s.too_large);
  out.Set("error", s.error);
  const double size_val =
      s.bytes ? static_cast<double>(s.bytes->size())
              : (s.expected_size >= 0 ? static_cast<double>(s.expected_size) : -1.0);
  out.Set("size", size_val);

  if (s.ext == "pdf" && s.pdf_info.pages > 0) {
    out.Set("pdfPages", s.pdf_info.pages);
    base::ListValue sizes;
    for (const auto& [w, h] : s.pdf_info.sizes) {
      base::ListValue pair;
      pair.Append(w);
      pair.Append(h);
      sizes.Append(std::move(pair));
    }
    out.Set("pdfSizes", std::move(sizes));
  }
  return out;
}

class AveroPreviewMessageHandler : public content::WebUIMessageHandler {
 public:
  AveroPreviewMessageHandler() = default;
  ~AveroPreviewMessageHandler() override = default;

  void RegisterMessages() override {
    web_ui()->RegisterMessageCallback(
        "averoPreviewLoad",
        base::BindRepeating(&AveroPreviewMessageHandler::HandleLoad,
                            base::Unretained(this)));
    web_ui()->RegisterMessageCallback(
        "averoPreviewGetData",
        base::BindRepeating(&AveroPreviewMessageHandler::HandleGetData,
                            base::Unretained(this)));
    web_ui()->RegisterMessageCallback(
        "averoPreviewPdfPage",
        base::BindRepeating(&AveroPreviewMessageHandler::HandlePdfPage,
                            base::Unretained(this)));
    web_ui()->RegisterMessageCallback(
        "averoPreviewDownload",
        base::BindRepeating(&AveroPreviewMessageHandler::HandleDownload,
                            base::Unretained(this)));
    web_ui()->RegisterMessageCallback(
        "averoPreviewReveal",
        base::BindRepeating(&AveroPreviewMessageHandler::HandleReveal,
                            base::Unretained(this)));
    web_ui()->RegisterMessageCallback(
        "averoPreviewOpenOriginal",
        base::BindRepeating(&AveroPreviewMessageHandler::HandleOpenOriginal,
                            base::Unretained(this)));
  }

 private:
  void SendCallback(int cb_id, const base::DictValue& dict) {
    if (!IsJavascriptAllowed()) {
      return;
    }
    CallJavascriptFunction("window.__averoPreviewCb", base::Value(cb_id),
                           base::Value(base::WriteJson(dict).value_or("{}")));
  }

  void HandleLoad(const base::ListValue& args) {
    AllowJavascript();
    if (args.size() < 2 || !args[0].is_int() || !args[1].is_string()) {
      return;
    }
    const int cb_id = args[0].GetInt();
    const std::string id = args[1].GetString();
    auto session = PreviewStore::Get().GetSession(id);
    if (!session) {
      base::DictValue err;
      err.Set("ok", false);
      err.Set("error", "Сессия предпросмотра не найдена или истекла");
      SendCallback(cb_id, err);
      return;
    }
    if (session->loaded) {
      SendCallback(cb_id, BuildMetaDict(*session));
      return;
    }
    if (session->expected_size > static_cast<int64_t>(kMaxPreviewBytes)) {
      session->loaded = true;
      session->too_large = true;
      session->error =
          "Файл больше 50 МБ — нажмите «Скачать файл», чтобы загрузить его";
      SendCallback(cb_id, BuildMetaDict(*session));
      return;
    }

    if (session->is_local) {
      base::ThreadPool::PostTaskAndReplyWithResult(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
          base::BindOnce(&ReadLocalFileOnPool, session->source_url),
          base::BindOnce(&AveroPreviewMessageHandler::OnLocalReadDone,
                         weak_factory_.GetWeakPtr(), cb_id, session));
      return;
    }

    Profile* profile = Profile::FromWebUI(web_ui());
    if (!profile) {
      session->loaded = true;
      session->error = "Профиль браузера недоступен";
      SendCallback(cb_id, BuildMetaDict(*session));
      return;
    }
    auto factory =
        profile->GetDefaultStoragePartition()->GetURLLoaderFactoryForBrowserProcess();
    if (!factory) {
      session->loaded = true;
      session->error = "Сетевой загрузчик недоступен";
      SendCallback(cb_id, BuildMetaDict(*session));
      return;
    }

    auto request = std::make_unique<network::ResourceRequest>();
    request->url = session->source_url;
    request->method = "GET";
    // Include profile cookies so authenticated university/work portals load.
    request->credentials_mode = network::mojom::CredentialsMode::kInclude;
    request->site_for_cookies =
        net::SiteForCookies::FromUrl(session->source_url);

    loader_ = network::SimpleURLLoader::Create(std::move(request),
                                               kPreviewFetchAnnotation);
    loader_->SetTimeoutDuration(base::Seconds(30));
    loader_->SetAllowHttpErrorResults(false);
    loader_->DownloadToString(
        factory.get(),
        base::BindOnce(&AveroPreviewMessageHandler::OnHttpDownloadDone,
                       weak_factory_.GetWeakPtr(), cb_id, session),
        kMaxPreviewBytes);
  }

  void OnLocalReadDone(int cb_id,
                       std::shared_ptr<PreviewSession> session,
                       LocalReadResult res) {
    if (!res.ok) {
      session->loaded = true;
      session->too_large = res.too_large;
      session->expected_size = res.file_size;
      session->error = std::move(res.error);
      SendCallback(cb_id, BuildMetaDict(*session));
      return;
    }
    FinishLoadWithBytes(cb_id, std::move(session), std::move(res.data));
  }

  void OnHttpDownloadDone(int cb_id,
                          std::shared_ptr<PreviewSession> session,
                          std::optional<std::string> body) {
    const int net_err = loader_ ? loader_->NetError() : -1;
    loader_.reset();
    if (!body) {
      session->loaded = true;
      if (net_err == net::ERR_INSUFFICIENT_RESOURCES) {
        session->too_large = true;
        session->error =
            "Файл больше 50 МБ — нажмите «Скачать файл», чтобы загрузить его";
      } else {
        session->error =
            "Не удалось загрузить файл для предпросмотра — вы можете скачать его напрямую";
      }
      SendCallback(cb_id, BuildMetaDict(*session));
      return;
    }
    FinishLoadWithBytes(cb_id, std::move(session), std::move(*body));
  }

  void FinishLoadWithBytes(int cb_id,
                           std::shared_ptr<PreviewSession> session,
                           std::string data) {
    session->bytes = std::make_shared<std::string>(std::move(data));
    // Detect PDF by magic header "%PDF-" even if URL/ext was generic.
    if (session->ext != "pdf" && session->bytes->size() >= 5 &&
        session->bytes->compare(0, 5, "%PDF-") == 0) {
      session->ext = "pdf";
    }
    if (session->ext == "pdf") {
      GetPdfTaskRunner()->PostTaskAndReplyWithResult(
          FROM_HERE, base::BindOnce(&InspectPdfOnSeq, session->bytes),
          base::BindOnce(&AveroPreviewMessageHandler::OnPdfInspectDone,
                         weak_factory_.GetWeakPtr(), cb_id, session));
      return;
    }
    session->loaded = true;
    SendCallback(cb_id, BuildMetaDict(*session));
  }

  void OnPdfInspectDone(int cb_id,
                        std::shared_ptr<PreviewSession> session,
                        PdfInfoResult info) {
    session->pdf_info = std::move(info);
    session->loaded = true;
    if (session->pdf_info.pages <= 0) {
      session->error =
          "PDF защищён паролем или повреждён — вы можете скачать файл или открыть оригинал";
    }
    SendCallback(cb_id, BuildMetaDict(*session));
  }

  void HandleGetData(const base::ListValue& args) {
    AllowJavascript();
    if (args.size() < 2 || !args[0].is_int() || !args[1].is_string()) {
      return;
    }
    const int cb_id = args[0].GetInt();
    const std::string id = args[1].GetString();
    auto session = PreviewStore::Get().GetSession(id);
    if (!session || !session->bytes) {
      base::DictValue err;
      err.Set("ok", false);
      err.Set("error", "Данные файла недоступны");
      SendCallback(cb_id, err);
      return;
    }
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&EncodeBytesBase64OnPool, session->bytes),
        base::BindOnce(&AveroPreviewMessageHandler::OnBase64Done,
                       weak_factory_.GetWeakPtr(), cb_id));
  }

  void OnBase64Done(int cb_id, std::string b64) {
    base::DictValue out;
    out.Set("ok", !b64.empty());
    out.Set("base64", std::move(b64));
    SendCallback(cb_id, out);
  }

  void HandlePdfPage(const base::ListValue& args) {
    AllowJavascript();
    if (args.size() < 4 || !args[0].is_int() || !args[1].is_string() ||
        !args[2].is_int() || !args[3].is_int()) {
      return;
    }
    const int cb_id = args[0].GetInt();
    const std::string id = args[1].GetString();
    const int page = args[2].GetInt();
    const int dpi = args[3].GetInt();
    auto session = PreviewStore::Get().GetSession(id);
    if (!session || !session->bytes) {
      base::DictValue err;
      err.Set("ok", false);
      SendCallback(cb_id, err);
      return;
    }
    GetPdfTaskRunner()->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&RenderPdfPageDataUrlOnSeq, session->bytes, page, dpi),
        base::BindOnce(&AveroPreviewMessageHandler::OnPdfPageDone,
                       weak_factory_.GetWeakPtr(), cb_id));
  }

  void OnPdfPageDone(int cb_id, std::string data_url) {
    base::DictValue out;
    out.Set("ok", !data_url.empty());
    out.Set("dataUrl", std::move(data_url));
    SendCallback(cb_id, out);
  }

  void HandleDownload(const base::ListValue& args) {
    AllowJavascript();
    if (args.size() < 2 || !args[0].is_int() || !args[1].is_string()) {
      return;
    }
    const int cb_id = args[0].GetInt();
    const std::string id = args[1].GetString();
    auto session = PreviewStore::Get().GetSession(id);
    if (!session) {
      base::DictValue err;
      err.Set("ok", false);
      err.Set("error", "Сессия не найдена");
      SendCallback(cb_id, err);
      return;
    }

    // If bytes are already in RAM, save directly into Downloads (zero re-fetch!).
    if (session->bytes && !session->bytes->empty()) {
      base::ThreadPool::PostTaskAndReplyWithResult(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
          base::BindOnce(&SaveBytesToDownloadsOnPool, session->filename,
                         session->bytes),
          base::BindOnce(&AveroPreviewMessageHandler::OnSaveDone,
                         weak_factory_.GetWeakPtr(), cb_id));
      return;
    }

    // Fallback for >50 MB or failed preview fetch: bypass throttle & open URL.
    if (session->source_url.is_valid() && web_ui() &&
        web_ui()->GetWebContents()) {
      PreviewStore::Get().AddBypass(session->source_url);
      content::OpenURLParams params(
          session->source_url, content::Referrer(),
          WindowOpenDisposition::kNewBackgroundTab,
          ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/false);
      web_ui()->GetWebContents()->OpenURL(params, base::NullCallback());
      base::DictValue ok;
      ok.Set("ok", true);
      ok.Set("delegated", true);
      SendCallback(cb_id, ok);
      return;
    }

    base::DictValue err;
    err.Set("ok", false);
    err.Set("error", "Нет данных для скачивания");
    SendCallback(cb_id, err);
  }

  void OnSaveDone(int cb_id, SaveDownloadResult res) {
    base::DictValue out;
    out.Set("ok", res.ok);
    out.Set("filename", res.filename);
    out.Set("path", res.path);
    out.Set("error", res.error);
    SendCallback(cb_id, out);
  }

  void HandleReveal(const base::ListValue& args) {
    AllowJavascript();
    if (args.size() < 2 || !args[0].is_int() || !args[1].is_string()) {
      return;
    }
    const int cb_id = args[0].GetInt();
    const std::string path = args[1].GetString();
    base::ThreadPool::PostTask(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&RevealInExplorerOnPool, path));
    base::DictValue ok;
    ok.Set("ok", true);
    SendCallback(cb_id, ok);
  }

  void HandleOpenOriginal(const base::ListValue& args) {
    AllowJavascript();
    if (args.size() < 2 || !args[0].is_int() || !args[1].is_string()) {
      return;
    }
    const int cb_id = args[0].GetInt();
    const std::string id = args[1].GetString();
    auto session = PreviewStore::Get().GetSession(id);
    base::DictValue out;
    if (session && session->source_url.is_valid() && web_ui() &&
        web_ui()->GetWebContents()) {
      PreviewStore::Get().AddBypass(session->source_url);
      content::OpenURLParams params(
          session->source_url, content::Referrer(),
          WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/false);
      web_ui()->GetWebContents()->OpenURL(params, base::NullCallback());
      out.Set("ok", true);
    } else {
      out.Set("ok", false);
    }
    SendCallback(cb_id, out);
  }

  std::unique_ptr<network::SimpleURLLoader> loader_;
  base::WeakPtrFactory<AveroPreviewMessageHandler> weak_factory_{this};
};

class AveroPreviewUI : public content::WebUIController {
 public:
  explicit AveroPreviewUI(content::WebUI* web_ui)
      : content::WebUIController(web_ui) {
    Profile* profile = Profile::FromWebUI(web_ui);
    web_ui->AddMessageHandler(std::make_unique<AveroPreviewMessageHandler>());
    content::WebUIDataSource* source =
        content::WebUIDataSource::CreateAndAdd(profile, kAveroPreviewHost);

    source->SetRequestFilter(
        base::BindRepeating(&ShouldHandlePreviewRequest),
        base::BindRepeating(&HandlePreviewAssetRequest));
    source->DisableTrustedTypesCSP();
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ScriptSrc, "script-src 'self';");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::StyleSrc,
        "style-src 'self' 'unsafe-inline';");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ImgSrc, "img-src 'self' data: blob:;");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ConnectSrc, "connect-src 'self';");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ObjectSrc, "object-src 'none';");
  }

  ~AveroPreviewUI() override = default;
};

class AveroPreviewUIConfig : public content::WebUIConfig {
 public:
  AveroPreviewUIConfig()
      : content::WebUIConfig(content::kChromeUIScheme, kAveroPreviewHost) {}
  ~AveroPreviewUIConfig() override = default;

  bool IsWebUIEnabled(content::BrowserContext* browser_context) override {
    return Profile::FromBrowserContext(browser_context) != nullptr;
  }

  std::unique_ptr<content::WebUIController> CreateWebUIController(
      content::WebUI* web_ui,
      const GURL& url) override {
    return std::make_unique<AveroPreviewUI>(web_ui);
  }
};

}  // namespace

void SetFilePreviewEnabled(bool enabled) {
  g_file_preview_enabled.store(enabled, std::memory_order_relaxed);
}

bool IsFilePreviewEnabled() {
  return g_file_preview_enabled.load(std::memory_order_relaxed);
}

void MaybeAddPreviewThrottle(content::NavigationThrottleRegistry& registry) {
  if (!IsFilePreviewEnabled()) {
    return;
  }
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  if (!handle.IsInPrimaryMainFrame()) {
    return;
  }
  const GURL& url = handle.GetURL();
  if (!url.SchemeIsFile() && !url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  registry.AddThrottle(std::make_unique<AveroPreviewThrottle>(registry));
}

std::unique_ptr<content::WebUIConfig> CreatePreviewUIConfig() {
  return std::make_unique<AveroPreviewUIConfig>();
}

}  // namespace avero
