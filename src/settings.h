// Avero — настройки внешнего вида, которые применяет сам браузер (C++):
// режим темы и акцентный цвет окна. Остальное (фон новой вкладки, шрифты)
// хранит и применяет встроенное расширение Avero.
//
// Окно настроек (popup расширения) обращается к браузеру через
//   POST avero://settings/get  — текущие настройки (JSON);
//   POST avero://settings/set  — сохранить и применить (тело — JSON).
// Запросы принимаются только от расширения Avero (по ключу запуска, см. ниже).
#ifndef AVERO_SRC_SETTINGS_H_
#define AVERO_SRC_SETTINGS_H_

#include <string>

#include "include/cef_request_context.h"
#include "include/cef_scheme.h"

namespace avero {

// ID встроенного расширения Avero (задаётся ключом "key" в его manifest.json).
extern const char kAveroExtensionId[];

// Регистрирует схему avero:// (вызывается во всех процессах).
void RegisterAveroScheme(CefRawPtr<CefSchemeRegistrar> registrar);

// Ключ текущего запуска: запросы к avero://settings принимаются, только если
// в заголовке X-Avero-Token передан этот ключ. Ключ знает только встроенное
// расширение Avero (файл token.js в его копии в папке профиля) — сайты, их
// фоновые скрипты и другие расширения его не знают.
void SetSettingsToken(const std::string& token);

// Загружает сохранённые настройки, применяет тему и подключает avero://settings.
// Вызывается после инициализации CEF в UI-потоке.
void InitSettings(CefRefPtr<CefRequestContext> context);

}  // namespace avero

#endif  // AVERO_SRC_SETTINGS_H_
