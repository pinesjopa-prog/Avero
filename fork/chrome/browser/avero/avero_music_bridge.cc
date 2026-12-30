#include "chrome/browser/avero/avero_music_bridge.h"

#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#endif

#include <array>
#include <atomic>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace avero {

namespace {

constexpr size_t kMaxCoverBytes = 256 * 1024;

struct MusicBridgeDiscovery {
  int port = 0;
  std::string token;
};

struct CoverCache {
  base::Lock lock;
  std::string last_url;
  std::string last_data_url;
};

CoverCache& GetCoverCache() {
  static base::NoDestructor<CoverCache> cache;
  return *cache;
}

std::atomic<bool> g_smart_pause_enabled{true};

std::optional<MusicBridgeDiscovery> ReadDiscoveryFile() {
#if BUILDFLAG(IS_WIN)
  base::FilePath local_app_data;
  if (!base::PathService::Get(base::DIR_LOCAL_APP_DATA, &local_app_data)) {
    return std::nullopt;
  }
  const base::FilePath path =
      local_app_data.AppendASCII("Avero").AppendASCII("music-bridge.json");
  std::string raw;
  if (!base::ReadFileToString(path, &raw)) {
    return std::nullopt;
  }
  std::optional<base::DictValue> d =
      base::JSONReader::ReadDict(raw, base::JSON_PARSE_RFC);
  if (!d) {
    return std::nullopt;
  }
  const int port = d->FindInt("port").value_or(0);
  const std::string* token = d->FindString("token");
  if (port < 1024 || port > 65535 || !token || token->empty()) {
    return std::nullopt;
  }
  return MusicBridgeDiscovery{port, *token};
#else
  return std::nullopt;
#endif
}

#if BUILDFLAG(IS_WIN)
bool WinHttpLocalRequest(const MusicBridgeDiscovery& disc,
                         const wchar_t* method,
                         const wchar_t* path,
                         const std::string& body,
                         DWORD& status_out,
                         std::string& resp_out) {
  status_out = 0;
  resp_out.clear();

  HINTERNET hSession = ::WinHttpOpen(L"Avero-Browser/1.5.0",
                                     WINHTTP_ACCESS_TYPE_NO_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSession) {
    return false;
  }
  ::WinHttpSetTimeouts(hSession, 600, 600, 1000, 1000);

  HINTERNET hConnect = ::WinHttpConnect(
      hSession, L"127.0.0.1", static_cast<INTERNET_PORT>(disc.port), 0);
  if (!hConnect) {
    ::WinHttpCloseHandle(hSession);
    return false;
  }

  HINTERNET hRequest = ::WinHttpOpenRequest(
      hConnect, method, path, nullptr, WINHTTP_NO_REFERER,
      WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
  if (!hRequest) {
    ::WinHttpCloseHandle(hConnect);
    ::WinHttpCloseHandle(hSession);
    return false;
  }

  std::wstring headers =
      L"X-Avero-Token: " + base::UTF8ToWide(disc.token) + L"\r\n";
  if (!body.empty()) {
    headers += L"Content-Type: application/json\r\n";
  }

  BOOL ok = ::WinHttpSendRequest(
      hRequest, headers.c_str(), static_cast<DWORD>(headers.size()),
      body.empty() ? WINHTTP_NO_REQUEST_DATA
                   : const_cast<char*>(body.data()),
      static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
  if (ok) {
    ok = ::WinHttpReceiveResponse(hRequest, nullptr);
  }
  if (ok) {
    DWORD sz = sizeof(status_out);
    ::WinHttpQueryHeaders(hRequest,
                          WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                          WINHTTP_HEADER_NAME_BY_INDEX, &status_out, &sz,
                          WINHTTP_NO_HEADER_INDEX);
    DWORD avail = 0;
    while (::WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0 &&
           resp_out.size() < 256 * 1024) {
      std::string chunk(avail, '\0');
      DWORD read = 0;
      if (!::WinHttpReadData(hRequest, chunk.data(), avail, &read) ||
          read == 0) {
        break;
      }
      resp_out.append(chunk.data(), read);
    }
  }

  ::WinHttpCloseHandle(hRequest);
  ::WinHttpCloseHandle(hConnect);
  ::WinHttpCloseHandle(hSession);
  return ok == TRUE;
}

std::string FetchCoverDataUrl(const std::string& url_str) {
  if (url_str.empty()) {
    return {};
  }
  {
    base::AutoLock lock(GetCoverCache().lock);
    if (GetCoverCache().last_url == url_str) {
      return GetCoverCache().last_data_url;
    }
  }
  GURL gurl(url_str);
  if (!gurl.is_valid() || !gurl.SchemeIs("https")) {
    return {};
  }
  const std::wstring host = base::UTF8ToWide(gurl.host());
  const std::wstring path = base::UTF8ToWide(gurl.PathForRequest());
  if (host.empty()) {
    return {};
  }

  HINTERNET hSession = ::WinHttpOpen(L"Avero-Browser/1.5.0",
                                     WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSession) {
    return {};
  }
  ::WinHttpSetTimeouts(hSession, 1500, 1500, 3000, 3000);
  HINTERNET hConnect =
      ::WinHttpConnect(hSession, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
  if (!hConnect) {
    ::WinHttpCloseHandle(hSession);
    return {};
  }
  HINTERNET hRequest = ::WinHttpOpenRequest(
      hConnect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
      WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
  if (!hRequest) {
    ::WinHttpCloseHandle(hConnect);
    ::WinHttpCloseHandle(hSession);
    return {};
  }

  std::string bytes;
  DWORD status = 0;
  BOOL ok = ::WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
  if (ok) {
    ok = ::WinHttpReceiveResponse(hRequest, nullptr);
  }
  if (ok) {
    DWORD sz = sizeof(status);
    ::WinHttpQueryHeaders(hRequest,
                          WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                          WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz,
                          WINHTTP_NO_HEADER_INDEX);
    if (status == 200) {
      DWORD avail = 0;
      while (::WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0 &&
             bytes.size() < kMaxCoverBytes) {
        std::string chunk(avail, '\0');
        DWORD read = 0;
        if (!::WinHttpReadData(hRequest, chunk.data(), avail, &read) ||
            read == 0) {
          break;
        }
        bytes.append(chunk.data(), read);
      }
    }
  }
  ::WinHttpCloseHandle(hRequest);
  ::WinHttpCloseHandle(hConnect);
  ::WinHttpCloseHandle(hSession);

  if (bytes.empty() || bytes.size() >= kMaxCoverBytes) {
    return {};
  }
  std::string mime = "image/jpeg";
  if (bytes.size() >= 8 && bytes.substr(0, 4) == "\x89PNG") {
    mime = "image/png";
  } else if (bytes.size() >= 12 && bytes.substr(0, 4) == "RIFF" &&
             bytes.substr(8, 4) == "WEBP") {
    mime = "image/webp";
  }
  std::string data_url = "data:" + mime + ";base64," + base::Base64Encode(bytes);
  {
    base::AutoLock lock(GetCoverCache().lock);
    GetCoverCache().last_url = url_str;
    GetCoverCache().last_data_url = data_url;
  }
  return data_url;
}
#endif

std::string FetchMusicStateOnPool() {
  std::optional<MusicBridgeDiscovery> disc = ReadDiscoveryFile();
  if (!disc) {
    return "{\"connected\":false}";
  }
#if BUILDFLAG(IS_WIN)
  DWORD status = 0;
  std::string resp;
  if (!WinHttpLocalRequest(*disc, L"GET", L"/v1/state", "", status, resp) ||
      status != 200) {
    return "{\"connected\":false}";
  }
  std::optional<base::DictValue> d =
      base::JSONReader::ReadDict(resp, base::JSON_PARSE_RFC);
  if (!d) {
    return "{\"connected\":false}";
  }
  d->Set("connected", true);
  if (const base::DictValue* tr = d->FindDict("track")) {
    if (const std::string* cover = tr->FindString("coverUrl")) {
      std::string data_url = FetchCoverDataUrl(*cover);
      if (!data_url.empty()) {
        d->Set("coverDataUrl", std::move(data_url));
      }
    }
  }
  return base::WriteJson(*d).value_or("{\"connected\":false}");
#else
  return "{\"connected\":false}";
#endif
}

std::string SendControlOnPool(std::string action) {
  static constexpr auto kAllowed = std::to_array<std::string_view>({
      "play", "pause", "toggle", "next", "prev", "like", "focus",
  });
  bool allowed = false;
  for (std::string_view a : kAllowed) {
    if (action == a) {
      allowed = true;
      break;
    }
  }
  if (!allowed) {
    return "{\"ok\":false,\"error\":\"invalid action\"}";
  }
  std::optional<MusicBridgeDiscovery> disc = ReadDiscoveryFile();
  if (!disc) {
    return "{\"ok\":false,\"connected\":false}";
  }
#if BUILDFLAG(IS_WIN)
  DWORD status = 0;
  std::string resp;
  const std::string body = "{\"action\":\"" + action + "\"}";
  if (!WinHttpLocalRequest(*disc, L"POST", L"/v1/control", body, status,
                           resp) ||
      status != 200) {
    return "{\"ok\":false}";
  }
  return resp.empty() ? "{\"ok\":true}" : resp;
#else
  return "{\"ok\":false}";
#endif
}

std::string SendSeekOnPool(uint64_t position_ms) {
  std::optional<MusicBridgeDiscovery> disc = ReadDiscoveryFile();
  if (!disc) {
    return "{\"ok\":false,\"connected\":false}";
  }
#if BUILDFLAG(IS_WIN)
  base::DictValue p;
  p.Set("positionMs", static_cast<double>(position_ms));
  const std::string body = base::WriteJson(p).value_or("{\"positionMs\":0}");
  DWORD status = 0;
  std::string resp;
  if (!WinHttpLocalRequest(*disc, L"POST", L"/v1/seek", body, status, resp) ||
      status != 200) {
    return "{\"ok\":false}";
  }
  return resp.empty() ? "{\"ok\":true}" : resp;
#else
  return "{\"ok\":false}";
#endif
}

void SendSmartPauseOnPool(bool active) {
  std::optional<MusicBridgeDiscovery> disc = ReadDiscoveryFile();
  if (!disc) {
    return;
  }
#if BUILDFLAG(IS_WIN)
  DWORD status = 0;
  std::string resp;
  const std::string body =
      active ? "{\"active\":true}" : "{\"active\":false}";
  WinHttpLocalRequest(*disc, L"POST", L"/v1/smart-pause", body, status, resp);
#endif
}

void PollAudioForSmartPause() {
  static bool s_sent_active = false;
  static int s_silent_ticks = 0;

  if (!g_smart_pause_enabled.load(std::memory_order_relaxed)) {
    if (s_sent_active) {
      s_sent_active = false;
      s_silent_ticks = 0;
      base::ThreadPool::PostTask(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
          base::BindOnce(&SendSmartPauseOnPool, false));
    }
    return;
  }

  bool any_audible = false;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (!browser || browser->IsDeleteScheduled()) {
          return true;
        }
        Profile* prof = browser->GetProfile();
        if (!prof || prof->IsOffTheRecord()) {
          return true;
        }
        TabStripModel* strip = browser->GetTabStripModel();
        if (!strip) {
          return true;
        }
        for (int i = 0; i < strip->count(); ++i) {
          content::WebContents* wc = strip->GetWebContentsAt(i);
          if (wc && wc->IsCurrentlyAudible()) {
            any_audible = true;
            return false;
          }
        }
        return true;
      });

  if (any_audible) {
    s_silent_ticks = 0;
    if (!s_sent_active) {
      s_sent_active = true;
      base::ThreadPool::PostTask(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
          base::BindOnce(&SendSmartPauseOnPool, true));
    }
  } else if (s_sent_active) {
    // 2 ticks (~2s) debounce to avoid flickering between videos.
    if (++s_silent_ticks >= 2) {
      s_sent_active = false;
      s_silent_ticks = 0;
      base::ThreadPool::PostTask(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
          base::BindOnce(&SendSmartPauseOnPool, false));
    }
  }
}

}  // namespace

void InitMusicBridge(Profile* profile, bool smart_pause_enabled) {
  if (!profile || profile->IsOffTheRecord()) {
    return;
  }
  g_smart_pause_enabled.store(smart_pause_enabled, std::memory_order_relaxed);
  static bool s_timer_started = false;
  if (!s_timer_started) {
    s_timer_started = true;
    static base::NoDestructor<base::RepeatingTimer> s_audio_timer;
    s_audio_timer->Start(FROM_HERE, base::Seconds(1),
                         base::BindRepeating(&PollAudioForSmartPause));
  }
}

void SetMusicSmartPauseEnabled(bool enabled) {
  g_smart_pause_enabled.store(enabled, std::memory_order_relaxed);
}

void FetchMusicStateAsync(base::OnceCallback<void(std::string json)> cb) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&FetchMusicStateOnPool), std::move(cb));
}

void SendMusicControlAsync(const std::string& action,
                           base::OnceCallback<void(std::string json)> cb) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&SendControlOnPool, action), std::move(cb));
}

void SendMusicSeekAsync(uint64_t position_ms,
                        base::OnceCallback<void(std::string json)> cb) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&SendSeekOnPool, position_ms), std::move(cb));
}

}  // namespace avero
