#include "src/util.h"

#include <cstdio>
#include <filesystem>
#include <random>

namespace avero {

namespace {

std::FILE* OpenProfileFile(const CefString& profile_dir,
                           const char* name,
                           bool write) {
#if defined(OS_WIN)
  std::wstring path = profile_dir.ToWString() + L"\\" + CefString(name).ToWString();
  return _wfopen(path.c_str(), write ? L"wb" : L"rb");
#else
  std::string path = profile_dir.ToString() + "/" + name;
  return std::fopen(path.c_str(), write ? "wb" : "rb");
#endif
}

std::filesystem::path ToPath(const std::string& utf8) {
#if defined(OS_WIN)
  return std::filesystem::path(CefString(utf8).ToWString());
#else
  return std::filesystem::path(utf8);
#endif
}

}  // namespace

bool CopyDirectory(const std::string& from, const std::string& to) {
  std::error_code ec;
  std::filesystem::create_directories(ToPath(to), ec);
  std::filesystem::copy(ToPath(from), ToPath(to),
                        std::filesystem::copy_options::recursive |
                            std::filesystem::copy_options::overwrite_existing,
                        ec);
  return !ec;
}

bool MakeDirs(const std::string& path) {
  std::error_code ec;
  std::filesystem::create_directories(ToPath(path), ec);
  return !ec;
}

bool WriteFileUtf8Path(const std::string& path, const std::string& contents) {
#if defined(OS_WIN)
  std::FILE* f = _wfopen(CefString(path).ToWString().c_str(), L"wb");
#else
  std::FILE* f = std::fopen(path.c_str(), "wb");
#endif
  if (!f) {
    return false;
  }
  const bool ok =
      std::fwrite(contents.data(), 1, contents.size(), f) == contents.size();
  return std::fclose(f) == 0 && ok;
}

std::string RandomToken() {
  std::random_device rd;  // криптографический источник ОС
  static const char kHex[] = "0123456789abcdef";
  std::string token;
  for (int i = 0; i < 8; ++i) {
    unsigned v = rd();
    for (int j = 0; j < 8; ++j) {
      token += kHex[v & 0xf];
      v >>= 4;
    }
  }
  return token;
}

bool ReadProfileFile(const CefString& profile_dir,
                     const char* name,
                     std::string& contents) {
  std::FILE* f = OpenProfileFile(profile_dir, name, false);
  if (!f) {
    return false;
  }
  contents.clear();
  char buf[4096];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
    contents.append(buf, n);
  }
  std::fclose(f);
  return true;
}

bool WriteProfileFile(const CefString& profile_dir,
                      const char* name,
                      const std::string& contents) {
  std::FILE* f = OpenProfileFile(profile_dir, name, true);
  if (!f) {
    return false;
  }
  const bool ok =
      std::fwrite(contents.data(), 1, contents.size(), f) == contents.size();
  return std::fclose(f) == 0 && ok;
}

}  // namespace avero
