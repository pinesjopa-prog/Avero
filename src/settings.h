// Avero — настройки внешнего вида, которые применяет сам браузер (C++):
// режим (светлый/тёмный/авто) и цвет окна. По ним создаётся тема Chrome
// «в один цвет»; тему Chrome читает при запуске, поэтому смена цвета
// применяется после перезапуска. Остальное (фон новой вкладки, шрифты)
// хранит и применяет встроенное расширение Avero.
//
// Окно настроек (popup расширения) обращается к браузеру через
//   POST avero://settings/get      — текущие настройки (JSON);
//   POST avero://settings/set      — сохранить (тело — JSON);
//   POST avero://settings/economy  — изменить экономию памяти (см. economy.h);
//   POST avero://settings/restart  — перезапустить Avero.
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

// До запуска Chromium: читает настройки из профиля и создаёт по ним тему
// Chrome «Avero Theme» (окно в один цвет). Возвращает папку темы для
// --load-extension (или пустую строку, если создать не удалось).
std::string PrepareSettings(const std::string& profile_root);

// После инициализации CEF (UI-поток): режим светлый/тёмный для меню и
// страниц Chrome, обработчик avero://settings.
void InitSettings(CefRefPtr<CefRequestContext> context);

// Пользователь нажал «Перезапустить» в настройках: после выхода из цикла
// сообщений main() должна запустить программу заново.
bool RestartRequested();

}  // namespace avero

#endif  // AVERO_SRC_SETTINGS_H_
