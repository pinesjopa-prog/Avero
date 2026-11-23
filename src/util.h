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

// Копирует папку целиком (с заменой файлов). Пути — в UTF-8.
bool CopyDirectory(const std::string& from, const std::string& to);

// Создаёт папку (и родительские). Путь — в UTF-8.
bool MakeDirs(const std::string& path);

// Записывает файл по полному пути (UTF-8).
bool WriteFileUtf8Path(const std::string& path, const std::string& contents);

// Случайная строка из 64 шестнадцатеричных символов (256 бит).
std::string RandomToken();

}  // namespace avero

#endif  // AVERO_SRC_UTIL_H_
