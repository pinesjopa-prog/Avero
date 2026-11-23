#include "src/privacy.h"

#include <string>

namespace avero {

void ApplyPrivacySwitches(CefRefPtr<CefCommandLine> command_line) {
  // Не скачивать компоненты Chrome с серверов Google (dl.google.com и т.п.).
  command_line->AppendSwitch("disable-component-update");
  // Не отправлять отчёты о сбоях.
  command_line->AppendSwitch("disable-breakpad");
  // Не отправлять отчёты о надёжности доменов (Domain Reliability).
  command_line->AppendSwitch("disable-domain-reliability");
  // Не отправлять "пинги" при переходе по ссылкам с атрибутом ping.
  command_line->AppendSwitch("no-pings");
  // Не проверять браузер по умолчанию и не показывать "первый запуск".
  command_line->AppendSwitch("no-default-browser-check");
  command_line->AppendSwitch("no-first-run");
  // Функции Chrome, которые обращаются к серверам Google или собирают данные.
  // ВАЖНО: дописываем к списку, который уже задал CEF (там отключены функции,
  // несовместимые с CEF, например GlicActorUi). Перезапись этого списка
  // приводит к падению браузера при открытии вкладки.
  std::string features =
      command_line->GetSwitchValue("disable-features").ToString();
  if (!features.empty()) {
    features += ",";
  }
  features +=
      "OptimizationHints,OptimizationGuideModelDownloading,"
      "OptimizationHintsFetching,MediaRouter,DialMediaRouteProvider,"
      "InterestFeedContentSuggestions,Translate,CertificateTransparencyComponentUpdater,"
      "AutofillServerCommunication,PrivacySandboxSettings4,"
      "BrowsingTopics,Fledge,AttributionReportingCrossAppWeb,"
      // Нижняя панель Chrome на странице новой вкладки.
      "NtpFooter";
  command_line->AppendSwitchWithValue("disable-features", features);
}

}  // namespace avero
