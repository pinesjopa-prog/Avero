// Avero — экономия памяти и энергии.
//
// Используются встроенные механизмы Chrome:
//  • «Экономия памяти» (Memory Saver): неактивные вкладки засыпают —
//    выгружаются из памяти, но остаются на месте и загружаются снова при
//    переходе на них. Chrome сам не усыпляет вкладки, где играет звук или
//    видео, идёт звонок или есть несохранённый ввод в форме.
//  • «Энергосбережение» (Battery Saver): на ноутбуке от батареи снижает
//    частоту кадров и фоновую работу.
//  • Список сайтов, которые никогда не засыпают.
//  • Память вкладки в подсказке при наведении.
// Окно настроек Avero меняет эти настройки через avero://settings/economy
// (см. settings.h). Изменения применяются сразу, без перезапуска.
#ifndef AVERO_SRC_ECONOMY_H_
#define AVERO_SRC_ECONOMY_H_

#include <string>

#include "include/cef_command_line.h"
#include "include/cef_request_context.h"

namespace avero {

// До запуска Chromium: ограничение размера кэша на диске.
void ApplyEconomySwitches(CefRefPtr<CefCommandLine> command_line);

// UI-поток, после инициализации: настройки экономии по умолчанию (один раз
// для профиля) и слежение за их изменением (в том числе в chrome://settings).
void InitEconomy(CefRefPtr<CefRequestContext> context);

// UI-поток, после выхода из цикла сообщений и до CefShutdown.
void ShutdownEconomy();

// IO-поток: текущие настройки экономии (JSON-объект).
std::string EconomyStateJson();

// IO-поток: изменить настройки (JSON-объект, любые из полей
// sleep, level, exceptions, battery, hover_memory). Возвращает новое состояние.
std::string UpdateEconomy(const std::string& json);

}  // namespace avero

#endif  // AVERO_SRC_ECONOMY_H_
