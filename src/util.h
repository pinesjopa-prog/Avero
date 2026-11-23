// Avero — вспомогательные функции.
#ifndef AVERO_SRC_UTIL_H_
#define AVERO_SRC_UTIL_H_

#include <string>

#include "include/cef_base.h"

namespace avero {

// Чтение/запись небольшого файла в папке профиля. На Windows путь открывается
// в широких символах, чтобы работала кириллица в имени пользователя.
bool ReadProfileFile(const CefString& profile_dir,
                     const char* name,
                     std::string& contents);
bool WriteProfileFile(const CefString& profile_dir,
                      const char* name,
                      const std::string& contents);

}  // namespace avero

#endif  // AVERO_SRC_UTIL_H_
