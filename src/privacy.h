// Avero — настройки приватности уровня Chromium.
#ifndef AVERO_SRC_PRIVACY_H_
#define AVERO_SRC_PRIVACY_H_

#include "include/cef_command_line.h"

namespace avero {

// Отключает фоновые обращения Chromium к серверам Google и телеметрию.
void ApplyPrivacySwitches(CefRefPtr<CefCommandLine> command_line);

}  // namespace avero

#endif  // AVERO_SRC_PRIVACY_H_
