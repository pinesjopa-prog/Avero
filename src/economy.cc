#include "src/economy.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

#include "include/base/cef_callback.h"
#include "include/base/cef_logging.h"
#include "include/cef_parser.h"
#include "include/cef_preference.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"
#include "src/util.h"

namespace avero {

namespace {

// ---- Настройки Chrome ----
// Общие для всего браузера (Local State):
// «Экономия памяти»: 0 — выключена, 2 — включена.
constexpr char kSleepState[] = "performance_tuning.high_efficiency_mode.state";
// Как скоро засыпают вкладки: 0 — реже, 1 — оптимально, 2 — чаще.
constexpr char kSleepLevel[] =
    "performance_tuning.high_efficiency_mode.aggressiveness";
// «Энергосбережение»: 0 — выключено, 1 — при заряде ниже 20%,
// 2 — всегда от батареи.
constexpr char kBattery[] = "performance_tuning.battery_saver_mode.state";
// Работа в фоне после закрытия окон.
constexpr char kBackgroundMode[] = "background_mode.enabled";
// Профиля:
// Сайты, которые не засыпают: { "сайт": "время добавления" }.
constexpr char kExceptions[] =
    "performance_tuning.tab_discarding.exceptions_with_time";
// Память вкладки в подсказке при наведении.
constexpr char kHoverMemory[] = "browser.hovercard.memory_usage_enabled";

// Размер кэша на диске: 256 МБ (по умолчанию Chrome занимает до нескольких ГБ).
constexpr char kDiskCacheSize[] = "268435456";

constexpr int kDefaultsVersion = 1;
constexpr char kMarkerFile[] = "Avero Economy Defaults";
constexpr size_t kMaxExceptions = 200;

// UI-поток.
CefRefPtr<CefRequestContext> g_ctx;
std::vector<CefRefPtr<CefRegistration>> g_observers;
// IO-поток: последнее известное состояние (JSON) для окна настроек.
std::string g_state = "{}";

CefRefPtr<CefPreferenceManager> Global() {
  return CefPreferenceManager::GetGlobalPreferenceManager();
}

CefRefPtr<CefValue> IntValue(int i) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetInt(i);
  return v;
}

CefRefPtr<CefValue> BoolValue(bool b) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetBool(b);
  return v;
}

void Set(CefRefPtr<CefPreferenceManager> prefs,
         const char* name,
         CefRefPtr<CefValue> value) {
  CefString error;
  if (!prefs || !prefs->HasPreference(name) || !prefs->CanSetPreference(name) ||
      !prefs->SetPreference(name, value, error)) {
    LOG(WARNING) << "Avero: не удалось задать " << name << ": "
                 << error.ToString();
  }
}

int GetInt(CefRefPtr<CefPreferenceManager> prefs, const char* name, int def) {
  CefRefPtr<CefValue> v = prefs ? prefs->GetPreference(name) : nullptr;
  return v && v->GetType() == VTYPE_INT ? v->GetInt() : def;
}

bool GetBool(CefRefPtr<CefPreferenceManager> prefs, const char* name, bool def) {
  CefRefPtr<CefValue> v = prefs ? prefs->GetPreference(name) : nullptr;
  return v && v->GetType() == VTYPE_BOOL ? v->GetBool() : def;
}

CefRefPtr<CefDictionaryValue> GetDict(CefRefPtr<CefPreferenceManager> prefs,
                                      const char* name) {
  CefRefPtr<CefValue> v = prefs ? prefs->GetPreference(name) : nullptr;
  return v && v->GetType() == VTYPE_DICTIONARY ? v->GetDictionary()->Copy(false)
                                               : CefDictionaryValue::Create();
}

std::string ToJson(CefRefPtr<CefDictionaryValue> d) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetDictionary(d);
  return CefWriteJSON(v, JSON_WRITER_DEFAULT).ToString();
}

CefRefPtr<CefDictionaryValue> FromJson(const std::string& json) {
  CefRefPtr<CefValue> v = CefParseJSON(json, JSON_PARSER_RFC);
  return v && v->GetType() == VTYPE_DICTIONARY ? v->GetDictionary()->Copy(false)
                                               : CefDictionaryValue::Create();
}

// Время в формате Chrome: микросекунды с 1601 года, строкой.
std::string ChromeNow() {
  using namespace std::chrono;
  const long long unix_us =
      duration_cast<microseconds>(system_clock::now().time_since_epoch())
          .count();
  return std::to_string(unix_us + 11644473600LL * 1000000LL);
}

// "https://Music.Yandex.ru/album/1" → "music.yandex.ru". Пустая строка —
// если это не похоже на адрес сайта.
std::string NormalizeSite(std::string s) {
  auto space = [](unsigned char c) { return c <= ' '; };
  s.erase(s.begin(), std::find_if_not(s.begin(), s.end(), space));
  s.erase(std::find_if_not(s.rbegin(), s.rend(), space).base(), s.end());
  for (const char* scheme : {"https://", "http://"}) {
    if (s.rfind(scheme, 0) == 0) {
      s = s.substr(std::char_traits<char>::length(scheme));
    }
  }
  s = s.substr(0, s.find_first_of("/?#"));
  if (s.rfind("www.", 0) == 0) {
    s = s.substr(4);
  }
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
  });
  if (s.empty() || s.size() > 253) {
    return std::string();
  }
  for (unsigned char c : s) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '.' || c == '-' || c == '*' || c == ':' || c == '_' ||
                    c == '[' || c == ']';
    if (!ok) {
      return std::string();
    }
  }
  return s;
}

// Оставляет из запроса окна настроек только допустимые поля и значения.
CefRefPtr<CefDictionaryValue> Sanitize(const std::string& json) {
  CefRefPtr<CefDictionaryValue> in = FromJson(json);
  CefRefPtr<CefDictionaryValue> out = CefDictionaryValue::Create();
  for (const char* key : {"sleep", "hover_memory"}) {
    if (in->GetType(key) == VTYPE_BOOL) {
      out->SetBool(key, in->GetBool(key));
    }
  }
  if (in->GetType("level") == VTYPE_INT) {
    out->SetInt("level", std::clamp(in->GetInt("level"), 0, 2));
  }
  if (in->GetType("battery") == VTYPE_INT) {
    out->SetInt("battery", std::clamp(in->GetInt("battery"), 0, 2));
  }
  if (in->GetType("exceptions") == VTYPE_LIST) {
    CefRefPtr<CefListValue> list = in->GetList("exceptions");
    CefRefPtr<CefListValue> sites = CefListValue::Create();
    std::set<std::string> seen;
    for (size_t i = 0; i < list->GetSize() && seen.size() < kMaxExceptions;
         ++i) {
      if (list->GetType(i) != VTYPE_STRING) {
        continue;
      }
      const std::string site = NormalizeSite(list->GetString(i).ToString());
      if (!site.empty() && seen.insert(site).second) {
        sites->SetString(sites->GetSize(), site);
      }
    }
    out->SetList("exceptions", sites);
  }
  return out;
}

// ---- UI-поток ----

// Состояние для окна настроек из настроек Chrome.
std::string ReadState() {
  CefRefPtr<CefPreferenceManager> global = Global();
  CefRefPtr<CefDictionaryValue> d = CefDictionaryValue::Create();
  d->SetBool("sleep", GetInt(global, kSleepState, 0) != 0);
  d->SetInt("level", std::clamp(GetInt(global, kSleepLevel, 1), 0, 2));
  d->SetInt("battery", std::clamp(GetInt(global, kBattery, 1), 0, 3));
  d->SetBool("hover_memory", GetBool(g_ctx, kHoverMemory, false));
  CefRefPtr<CefListValue> sites = CefListValue::Create();
  CefDictionaryValue::KeyList keys;
  GetDict(g_ctx, kExceptions)->GetKeys(keys);
  std::sort(keys.begin(), keys.end());
  for (const CefString& k : keys) {
    sites->SetString(sites->GetSize(), k);
  }
  d->SetList("exceptions", sites);
  return ToJson(d);
}

void StoreState(const std::string& json) {
  CEF_REQUIRE_IO_THREAD();
  g_state = json;
}

void Refresh() {
  CEF_REQUIRE_UI_THREAD();
  CefPostTask(TID_IO, base::BindOnce(&StoreState, ReadState()));
}

void Apply(const std::string& json) {
  CEF_REQUIRE_UI_THREAD();
  CefRefPtr<CefDictionaryValue> d = FromJson(json);
  CefRefPtr<CefPreferenceManager> global = Global();
  if (d->GetType("sleep") == VTYPE_BOOL) {
    Set(global, kSleepState, IntValue(d->GetBool("sleep") ? 2 : 0));
  }
  if (d->GetType("level") == VTYPE_INT) {
    Set(global, kSleepLevel, IntValue(d->GetInt("level")));
  }
  if (d->GetType("battery") == VTYPE_INT) {
    Set(global, kBattery, IntValue(d->GetInt("battery")));
  }
  if (d->GetType("hover_memory") == VTYPE_BOOL) {
    Set(g_ctx, kHoverMemory, BoolValue(d->GetBool("hover_memory")));
  }
  if (d->GetType("exceptions") == VTYPE_LIST) {
    // Для уже добавленных сайтов сохраняем время добавления.
    CefRefPtr<CefDictionaryValue> old = GetDict(g_ctx, kExceptions);
    CefRefPtr<CefDictionaryValue> sites = CefDictionaryValue::Create();
    CefRefPtr<CefListValue> list = d->GetList("exceptions");
    const std::string now = ChromeNow();
    for (size_t i = 0; i < list->GetSize(); ++i) {
      const CefString site = list->GetString(i);
      sites->SetString(site, old->GetType(site) == VTYPE_STRING
                                 ? old->GetString(site)
                                 : CefString(now));
    }
    CefRefPtr<CefValue> v = CefValue::Create();
    v->SetDictionary(sites);
    Set(g_ctx, kExceptions, v);
  }
  Refresh();
}

class Observer : public CefPreferenceObserver {
 public:
  void OnPreferenceChanged(const CefString& name) override { Refresh(); }

 private:
  IMPLEMENT_REFCOUNTING(Observer);
};

void ApplyDefaults(CefRefPtr<CefRequestContext> ctx) {
  const CefString profile_dir = ctx->GetCachePath();
  std::string marker;
  if (profile_dir.empty() ||
      (ReadProfileFile(profile_dir, kMarkerFile, marker) &&
       std::atoi(marker.c_str()) >= kDefaultsVersion)) {
    return;
  }
  CefRefPtr<CefPreferenceManager> global = Global();
  // Усыплять неактивные вкладки (оптимально).
  Set(global, kSleepState, IntValue(2));
  Set(global, kSleepLevel, IntValue(1));
  // Показывать, сколько памяти занимает вкладка.
  Set(ctx, kHoverMemory, BoolValue(true));
  // Не работать в фоне после закрытия всех окон.
  if (global->HasPreference(kBackgroundMode)) {
    Set(global, kBackgroundMode, BoolValue(false));
  }
  WriteProfileFile(profile_dir, kMarkerFile,
                   std::to_string(kDefaultsVersion) + "\n");
}

}  // namespace

void ApplyEconomySwitches(CefRefPtr<CefCommandLine> command_line) {
  if (!command_line->HasSwitch("disk-cache-size")) {
    command_line->AppendSwitchWithValue("disk-cache-size", kDiskCacheSize);
  }
}

void InitEconomy(CefRefPtr<CefRequestContext> context) {
  CEF_REQUIRE_UI_THREAD();
  g_ctx = context;
  ApplyDefaults(context);
  CefRefPtr<CefPreferenceObserver> observer = new Observer();
  for (const char* name : {kSleepState, kSleepLevel, kBattery}) {
    g_observers.push_back(Global()->AddPreferenceObserver(name, observer));
  }
  for (const char* name : {kExceptions, kHoverMemory}) {
    g_observers.push_back(context->AddPreferenceObserver(name, observer));
  }
  Refresh();
}

void ShutdownEconomy() {
  g_observers.clear();
  g_ctx = nullptr;
}

std::string EconomyStateJson() {
  CEF_REQUIRE_IO_THREAD();
  return g_state;
}

std::string UpdateEconomy(const std::string& json) {
  CEF_REQUIRE_IO_THREAD();
  CefRefPtr<CefDictionaryValue> change = Sanitize(json);
  // Сразу отвечаем новым состоянием; Chrome применит его в UI-потоке.
  CefRefPtr<CefDictionaryValue> state = FromJson(g_state);
  CefDictionaryValue::KeyList keys;
  change->GetKeys(keys);
  for (const CefString& k : keys) {
    state->SetValue(k, change->GetValue(k));
  }
  g_state = ToJson(state);
  CefPostTask(TID_UI, base::BindOnce(&Apply, ToJson(change)));
  return g_state;
}

}  // namespace avero
