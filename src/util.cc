#include "src/util.h"

#include <cstdio>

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

}  // namespace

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
