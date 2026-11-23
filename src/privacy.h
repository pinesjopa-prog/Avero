// Avero — настройки приватности.
#ifndef AVERO_SRC_PRIVACY_H_
#define AVERO_SRC_PRIVACY_H_

#include "include/cef_command_line.h"
#include "include/cef_request_context.h"

namespace avero {

// Отключает фоновые обращения Chromium к серверам Google и телеметрию.
// Вызывается до запуска Chromium (флаги командной строки).
void ApplyPrivacySwitches(CefRefPtr<CefCommandLine> command_line);

// Защитные настройки профиля по умолчанию (cookies, HTTPS, WebRTC и т.д.).
// Применяются один раз для нового профиля, чтобы не перезаписывать то,
// что пользователь потом изменит в настройках сам.
void ApplyPrivacyDefaults(CefRefPtr<CefRequestContext> context);

}  // namespace avero

#endif  // AVERO_SRC_PRIVACY_H_
