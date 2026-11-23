// Avero — схема avero://
//   avero://ui/<файл>          — страницы интерфейса из папки avero_ui рядом с программой
//   avero://ui/cmd/<действие>/<аргумент> — команды от полосы вкладок (только от неё)
#ifndef AVERO_SRC_UI_SCHEME_H_
#define AVERO_SRC_UI_SCHEME_H_

#include <string>

namespace avero {

// Адрес страницы новой вкладки.
extern const char kNewTabUrl[];
// Адрес полосы вкладок.
extern const char kStripUrl[];

// Регистрирует обработчик схемы (вызывать после инициализации CEF).
void RegisterUISchemeHandler();

// Папка avero_ui рядом с исполняемым файлом.
std::string UIDirectory();

}  // namespace avero

#endif  // AVERO_SRC_UI_SCHEME_H_
