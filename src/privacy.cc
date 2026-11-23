#include "src/privacy.h"

#include <cstdio>
#include <string>

#include "include/base/cef_logging.h"
#include "include/cef_values.h"

namespace avero {

namespace {

// Версия набора настроек по умолчанию. Увеличивается, когда добавляются новые
// защитные настройки, — тогда они применятся и к существующим профилям.
constexpr int kDefaultsVersion = 1;

// Файл-отметка в папке профиля: "настройки версии N уже применены".
std::FILE* OpenMarker(const CefString& profile_dir, const char* mode) {
#if defined(OS_WIN)
  // Широкие символы — чтобы работали пути с кириллицей (имя пользователя).
  std::wstring path = profile_dir.ToWString() + L"\\Avero Privacy Defaults";
  std::wstring wmode(mode, mode + std::char_traits<char>::length(mode));
  return _wfopen(path.c_str(), wmode.c_str());
#else
  std::string path = profile_dir.ToString() + "/Avero Privacy Defaults";
  return std::fopen(path.c_str(), mode);
#endif
}

int AppliedVersion(const CefString& profile_dir) {
  int version = 0;
  if (std::FILE* f = OpenMarker(profile_dir, "r")) {
    if (std::fscanf(f, "%d", &version) != 1) {
      version = 0;
    }
    std::fclose(f);
  }
  return version;
}

void SaveVersion(const CefString& profile_dir) {
  if (std::FILE* f = OpenMarker(profile_dir, "w")) {
    std::fprintf(f, "%d\n", kDefaultsVersion);
    std::fclose(f);
  }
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
  if (profile_dir.empty() || AppliedVersion(profile_dir) >= kDefaultsVersion) {
    return;
  }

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
