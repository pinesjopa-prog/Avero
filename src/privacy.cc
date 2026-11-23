#include "src/privacy.h"

#include <cstdlib>
#include <string>

#include "include/base/cef_logging.h"
#include "include/cef_values.h"
#include "src/settings.h"
#include "src/util.h"

namespace avero {

namespace {

// Версия набора настроек по умолчанию. Увеличивается, когда добавляются новые
// настройки по умолчанию, — тогда применяются только новые (см. ниже).
constexpr int kDefaultsVersion = 3;

// Файл-отметка в папке профиля: "настройки версии N уже применены".
constexpr char kMarkerFile[] = "Avero Privacy Defaults";

int AppliedVersion(const CefString& profile_dir) {
  std::string s;
  return ReadProfileFile(profile_dir, kMarkerFile, s) ? std::atoi(s.c_str())
                                                      : 0;
}

void SaveVersion(const CefString& profile_dir) {
  WriteProfileFile(profile_dir, kMarkerFile,
                   std::to_string(kDefaultsVersion) + "\n");
}

void Set(CefRefPtr<CefRequestContext> ctx,
         const char* name,
         CefRefPtr<CefValue> value) {
  CefString error;
  if (!ctx->CanSetPreference(name) || !ctx->SetPreference(name, value, error)) {
    LOG(WARNING) << "Avero: не удалось задать " << name << ": "
                 << error.ToString();
  }
}

CefRefPtr<CefValue> Bool(bool b) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetBool(b);
  return v;
}

CefRefPtr<CefValue> Int(int i) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetInt(i);
  return v;
}

CefRefPtr<CefValue> Str(const char* s) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetString(s);
  return v;
}

}  // namespace

void ApplyPrivacyDefaults(CefRefPtr<CefRequestContext> ctx) {
  const CefString profile_dir = ctx->GetCachePath();
  const int applied = profile_dir.empty() ? kDefaultsVersion
                                          : AppliedVersion(profile_dir);
  if (applied >= kDefaultsVersion) {
    return;
  }

  // ---- Версия 3: при запуске открывать вкладки прошлого сеанса ----
  // (нужно и для кнопки «Перезапустить» в настройках Avero).
  Set(ctx, "session.restore_on_startup", Int(1));
  if (applied >= 2) {
    SaveVersion(profile_dir);
    return;
  }

  // ---- Версия 2: кнопка настроек Avero закреплена на панели ----
  {
    CefRefPtr<CefListValue> pinned = CefListValue::Create();
    pinned->SetString(0, kAveroExtensionId);
    CefRefPtr<CefValue> v = CefValue::Create();
    v->SetList(pinned);
    Set(ctx, "extensions.pinned_extensions", v);
  }

  if (applied >= 1) {
    SaveVersion(profile_dir);
    return;  // настройки версии 1 уже применены раньше
  }

  // ---- Версия 1: защитные настройки ----
  // Блокировать сторонние cookies (слежка за пользователем между сайтами).
  Set(ctx, "profile.cookie_controls_mode", Int(1));
  // Режим «только HTTPS»: предупреждать перед открытием незащищённого сайта.
  Set(ctx, "https_only_mode_enabled", Bool(true));
  // Не загружать страницы заранее (предзагрузка раскрывает сайтам интерес).
  Set(ctx, "net.network_prediction_options", Int(2));
  // WebRTC не раскрывает локальный IP-адрес сайтам.
  Set(ctx, "webrtc.ip_handling_policy", Str("default_public_interface_only"));
  // Не отправлять адреса ненайденных страниц в Google за подсказками.
  Set(ctx, "alternate_error_pages.enabled", Bool(false));
  // Проверка орфографии — локально, без отправки текста в Google.
  Set(ctx, "spellcheck.use_spelling_service", Bool(false));
  // Не отправлять адреса посещённых страниц для «улучшения поиска».
  Set(ctx, "url_keyed_anonymized_data_collection.enabled", Bool(false));
  // Рекламные API Privacy Sandbox (темы интересов, аукционы, измерения).
  Set(ctx, "privacy_sandbox.m1.topics_enabled", Bool(false));
  Set(ctx, "privacy_sandbox.m1.fledge_enabled", Bool(false));
  Set(ctx, "privacy_sandbox.m1.ad_measurement_enabled", Bool(false));

  SaveVersion(profile_dir);
}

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
      // Сверка времени с серверами Google (clients2.google.com/time).
      "NetworkTimeServiceQuerying,"
      // Нижняя панель Chrome на странице новой вкладки.
      "NtpFooter";
  command_line->AppendSwitchWithValue("disable-features", features);
}

}  // namespace avero
