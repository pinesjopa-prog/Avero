// Avero MCP Server — native zero-dependency stdio-to-loopback bridge.
// Speaks MCP (JSON-RPC 2.0, newline-delimited) over stdin/stdout and forwards
// tool calls to Avero's local HTTP RPC server on http://127.0.0.1:<port>/rpc
// using WinHTTP with Bearer token authentication.
//
// Build (MSVC x64):
//   cl.exe /O2 /EHsc /std:c++17 /MT avero_mcp.cpp winhttp.lib /Fe:avero-mcp.exe

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

namespace {

constexpr int kDefaultPort = 18472;

std::string GetEnvString(const char* name) {
  const char* v = std::getenv(name);
  return v ? std::string(v) : std::string();
}

std::string JsonEscape(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  return out;
}

// Minimal JSON helpers for top-level / simple nested extraction.
void SkipWs(std::string_view s, size_t& i) {
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) {
    ++i;
  }
}

bool ParseJsonString(std::string_view s, size_t& i, std::string& out) {
  if (i >= s.size() || s[i] != '"') return false;
  ++i;
  out.clear();
  while (i < s.size()) {
    char c = s[i++];
    if (c == '"') return true;
    if (c == '\\' && i < s.size()) {
      char e = s[i++];
      switch (e) {
        case '"': out.push_back('"'); break;
        case '\\': out.push_back('\\'); break;
        case '/': out.push_back('/'); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u':
          if (i + 4 <= s.size()) {
            unsigned int cp = 0;
            for (int k = 0; k < 4; ++k) {
              char h = s[i + k];
              cp <<= 4;
              if (h >= '0' && h <= '9') cp |= (h - '0');
              else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
              else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
            }
            i += 4;
            if (cp < 0x80) out.push_back(static_cast<char>(cp));
            else if (cp < 0x800) {
              out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
              out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
              out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
              out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
              out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
          }
          break;
        default: out.push_back(e); break;
      }
    } else {
      out.push_back(c);
    }
  }
  return false;
}

// Extracts the raw JSON value slice for `key` from a JSON object string `obj`.
bool FindRawJsonField(std::string_view obj, std::string_view key, std::string_view& out) {
  size_t i = 0;
  SkipWs(obj, i);
  if (i >= obj.size() || obj[i] != '{') return false;
  ++i;
  while (i < obj.size()) {
    SkipWs(obj, i);
    if (i < obj.size() && obj[i] == '}') return false;
    std::string k;
    if (!ParseJsonString(obj, i, k)) return false;
    SkipWs(obj, i);
    if (i >= obj.size() || obj[i] != ':') return false;
    ++i;
    SkipWs(obj, i);
    size_t start = i;
    int depth = 0;
    bool in_str = false;
    bool esc = false;
    if (i < obj.size() && (obj[i] == '{' || obj[i] == '[')) {
      while (i < obj.size()) {
        char c = obj[i++];
        if (in_str) {
          if (esc) esc = false;
          else if (c == '\\') esc = true;
          else if (c == '"') in_str = false;
        } else {
          if (c == '"') in_str = true;
          else if (c == '{' || c == '[') ++depth;
          else if (c == '}' || c == ']') {
            --depth;
            if (depth == 0) break;
          }
        }
      }
    } else if (i < obj.size() && obj[i] == '"') {
      std::string dummy;
      ParseJsonString(obj, i, dummy);
    } else {
      while (i < obj.size() && obj[i] != ',' && obj[i] != '}') ++i;
    }
    size_t end = i;
    while (end > start && (obj[end - 1] == ' ' || obj[end - 1] == '\t' || obj[end - 1] == '\r' || obj[end - 1] == '\n')) {
      --end;
    }
    if (k == key) {
      out = obj.substr(start, end - start);
      return true;
    }
    SkipWs(obj, i);
    if (i < obj.size() && obj[i] == ',') ++i;
  }
  return false;
}

std::string UnquoteIfString(std::string_view raw) {
  if (raw.size() >= 2 && raw.front() == '"' && raw.back() == '"') {
    size_t i = 0;
    std::string out;
    if (ParseJsonString(raw, i, out)) return out;
  }
  return std::string(raw);
}

std::wstring Utf8ToWide(std::string_view s) {
  if (s.empty()) return {};
  int len = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring out(len, L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
  return out;
}

bool HttpPostRpc(int port, const std::string& token, const std::string& body,
                 DWORD& status_out, std::string& resp_out) {
  status_out = 0;
  resp_out.clear();

  HINTERNET hSession = ::WinHttpOpen(L"Avero-MCP/1.2.0",
                                     WINHTTP_ACCESS_TYPE_NO_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSession) return false;
  ::WinHttpSetTimeouts(hSession, 3000, 3000, 25000, 25000);

  HINTERNET hConnect = ::WinHttpConnect(hSession, L"127.0.0.1",
                                        static_cast<INTERNET_PORT>(port), 0);
  if (!hConnect) {
    ::WinHttpCloseHandle(hSession);
    return false;
  }

  HINTERNET hRequest = ::WinHttpOpenRequest(hConnect, L"POST", L"/rpc", nullptr,
                                            WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
  if (!hRequest) {
    ::WinHttpCloseHandle(hConnect);
    ::WinHttpCloseHandle(hSession);
    return false;
  }

  std::wstring headers = L"Content-Type: application/json\r\nAuthorization: Bearer " +
                         Utf8ToWide(token) + L"\r\n";
  BOOL ok = ::WinHttpSendRequest(
      hRequest, headers.c_str(), static_cast<DWORD>(headers.size()),
      const_cast<char*>(body.data()), static_cast<DWORD>(body.size()),
      static_cast<DWORD>(body.size()), 0);

  if (ok) ok = ::WinHttpReceiveResponse(hRequest, nullptr);
  if (ok) {
    DWORD status_size = sizeof(status_out);
    ::WinHttpQueryHeaders(hRequest,
                          WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                          WINHTTP_HEADER_NAME_BY_INDEX, &status_out,
                          &status_size, WINHTTP_NO_HEADER_INDEX);
    DWORD avail = 0;
    while (::WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
      std::string chunk(avail, '\0');
      DWORD read = 0;
      if (!::WinHttpReadData(hRequest, chunk.data(), avail, &read) || read == 0) {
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

void WriteLine(const std::string& json) {
  std::fwrite(json.data(), 1, json.size(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
}

const char* kToolsListJson = R"JSON({"tools":[
{"name":"avero_list_tabs","description":"List open normal tabs in Avero (Incognito is always excluded).","inputSchema":{"type":"object","properties":{}}},
{"name":"avero_open_tab","description":"Open a new tab in Avero.","inputSchema":{"type":"object","properties":{"url":{"type":"string"},"active":{"type":"boolean"}},"required":["url"]}},
{"name":"avero_close_tab","description":"Close a tab by ID.","inputSchema":{"type":"object","properties":{"tab_id":{"type":"integer"}},"required":["tab_id"]}},
{"name":"avero_activate_tab","description":"Switch focus to a tab by ID.","inputSchema":{"type":"object","properties":{"tab_id":{"type":"integer"}},"required":["tab_id"]}},
{"name":"avero_navigate","description":"Navigate a tab to a URL.","inputSchema":{"type":"object","properties":{"tab_id":{"type":"integer"},"url":{"type":"string"}},"required":["url"]}},
{"name":"avero_reload","description":"Reload a tab.","inputSchema":{"type":"object","properties":{"tab_id":{"type":"integer"},"ignore_cache":{"type":"boolean"}}}},
{"name":"avero_get_page_content","description":"Get title, URL, visible text, and links from a tab.","inputSchema":{"type":"object","properties":{"tab_id":{"type":"integer"},"max_length":{"type":"integer"}}}},
{"name":"avero_click","description":"Click an element matching a CSS selector.","inputSchema":{"type":"object","properties":{"tab_id":{"type":"integer"},"selector":{"type":"string"}},"required":["selector"]}},
{"name":"avero_type","description":"Type text into an input or textarea matching a CSS selector.","inputSchema":{"type":"object","properties":{"tab_id":{"type":"integer"},"selector":{"type":"string"},"text":{"type":"string"},"clear":{"type":"boolean"},"submit":{"type":"boolean"}},"required":["selector","text"]}},
{"name":"avero_eval_js","description":"Evaluate JavaScript in a tab and return the value.","inputSchema":{"type":"object","properties":{"tab_id":{"type":"integer"},"expression":{"type":"string"}},"required":["expression"]}},
{"name":"avero_screenshot","description":"Capture a PNG screenshot of a tab.","inputSchema":{"type":"object","properties":{"tab_id":{"type":"integer"},"full_page":{"type":"boolean"}}}},
{"name":"avero_cdp","description":"Run an allow-listed Chrome DevTools Protocol command on a tab.","inputSchema":{"type":"object","properties":{"tab_id":{"type":"integer"},"method":{"type":"string"},"params":{"type":"object"}},"required":["method"]}},
{"name":"avero_get_settings","description":"Read current Avero browser settings (token redacted).","inputSchema":{"type":"object","properties":{}}}
]})JSON";

}  // namespace

int main(int argc, char** argv) {
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);

  std::string token = GetEnvString("AVERO_TOKEN");
  int port = kDefaultPort;
  std::string port_env = GetEnvString("AVERO_PORT");
  if (!port_env.empty()) {
    int p = std::atoi(port_env.c_str());
    if (p >= 1024 && p <= 65535) port = p;
  }

  for (int i = 1; i + 1 < argc; ++i) {
    std::string_view arg = argv[i];
    if (arg == "--token") token = argv[++i];
    else if (arg == "--port") {
      int p = std::atoi(argv[++i]);
      if (p >= 1024 && p <= 65535) port = p;
    }
  }

  std::string line;
  while (std::getline(std::cin, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
      line.pop_back();
    }
    if (line.empty()) continue;

    std::string_view method_raw;
    if (!FindRawJsonField(line, "method", method_raw)) continue;
    std::string method = UnquoteIfString(method_raw);

    std::string_view id_raw;
    bool has_id = FindRawJsonField(line, "id", id_raw);
    std::string id_str = has_id ? std::string(id_raw) : "null";

    if (method == "notifications/initialized" || !has_id) {
      continue;
    }
    if (method == "initialize") {
      WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + id_str +
                ",\"result\":{\"protocolVersion\":\"2024-11-05\","
                "\"capabilities\":{\"tools\":{}},"
                "\"serverInfo\":{\"name\":\"avero-browser\",\"version\":\"1.2.0\"}}}");
      continue;
    }
    if (method == "ping") {
      WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + id_str + ",\"result\":{}}");
      continue;
    }
    if (method == "tools/list") {
      std::string tools_compact(kToolsListJson);
      tools_compact.erase(std::remove(tools_compact.begin(), tools_compact.end(), '\n'), tools_compact.end());
      WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + id_str + ",\"result\":" + tools_compact + "}");
      continue;
    }
    if (method == "tools/call") {
      std::string_view params_raw;
      std::string_view name_raw;
      std::string_view args_raw = "{}";
      if (FindRawJsonField(line, "params", params_raw)) {
        FindRawJsonField(params_raw, "name", name_raw);
        if (!FindRawJsonField(params_raw, "arguments", args_raw)) {
          args_raw = "{}";
        }
      }
      std::string tool_name = UnquoteIfString(name_raw);
      std::string rpc_method = tool_name;
      if (rpc_method.rfind("avero_", 0) == 0) {
        rpc_method = rpc_method.substr(6);
      }

      if (token.empty()) {
        WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + id_str +
                  ",\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"AVERO_TOKEN is not set. Copy the config from Avero Settings -> Browser -> AI Agent Bridge.\"}],\"isError\":true}}");
        continue;
      }

      std::string req_body = "{\"method\":\"" + JsonEscape(rpc_method) +
                             "\",\"params\":" + std::string(args_raw) + "}";
      DWORD http_status = 0;
      std::string resp_body;
      bool ok = HttpPostRpc(port, token, req_body, http_status, resp_body);
      if (!ok || http_status != 200) {
        std::string err = ok
            ? ("Avero bridge HTTP " + std::to_string(http_status) + ": " + resp_body)
            : "Cannot connect to Avero on 127.0.0.1:" + std::to_string(port) +
              ". Make sure Avero is running and the AI Agent Bridge is enabled.";
        WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + id_str +
                  ",\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"" +
                  JsonEscape(err) + "\"}],\"isError\":true}}");
        continue;
      }

      if (rpc_method == "screenshot") {
        std::string_view b64_raw;
        if (FindRawJsonField(resp_body, "data_base64", b64_raw)) {
          std::string b64 = UnquoteIfString(b64_raw);
          WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + id_str +
                    ",\"result\":{\"content\":[{\"type\":\"image\",\"data\":\"" +
                    JsonEscape(b64) + "\",\"mimeType\":\"image/png\"}]}}");
          continue;
        }
      }

      WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + id_str +
                ",\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"" +
                JsonEscape(resp_body) + "\"}]}}");
      continue;
    }

    WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + id_str +
              ",\"error\":{\"code\":-32601,\"message\":\"Method not found\"}}");
  }
  return 0;
}
