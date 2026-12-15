#include "netsync.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_sntp.h>

#include "config.h"
#include "google_roots.h"

namespace netsync {
namespace {

constexpr const char* kCacheNs = "ddcache";
constexpr time_t kMinValidTime = 1700000000;  // Nov 2023: clock has been set

Settings gSettings;
SemaphoreHandle_t gLock = nullptr;   // guards gShared
SemaphoreHandle_t gRadio = nullptr;  // held while Wi-Fi may be on
TaskHandle_t gTask = nullptr;
volatile bool gRadioOn = false;
volatile uint32_t gVersion = 1;
Snapshot gShared;
DayData gScratch;  // parse target, kept off the task stack

template <typename F>
void mutate(F&& f) {
  xSemaphoreTake(gLock, portMAX_DELAY);
  f(gShared);
  gVersion = gVersion + 1;  // only written under gLock
  gShared.version = gVersion;
  xSemaphoreGive(gLock);
}

void setError(char* dst, size_t len, const char* fmt, ...) {
  char buf[64];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  mutate([&](Snapshot&) { strlcpy(dst, buf, len); });
  log_w("%s", buf);
}
#define CAL_ERROR(...) setError(gShared.status.calError, sizeof gShared.status.calError, __VA_ARGS__)
#define ALARM_ERROR(...) setError(gShared.status.alarmError, sizeof gShared.status.alarmError, __VA_ARGS__)

// ---- persisted cache: time zone offset and last known alarm ---------------

void loadCache() {
  Preferences p;
  if (!p.begin(kCacheNs, true)) return;
  gShared.utcOffsetMin = p.getInt("off", 0);
  if (p.getBool("al_known", false)) {
    gShared.alarm.known = true;
    gShared.alarm.set = p.getBool("al_set", false);
    gShared.alarm.epoch = p.getLong64("al_ep", 0);
    p.getString("al_lb", gShared.alarm.label, sizeof gShared.alarm.label);
  }
  p.end();
}

void saveOffset(int32_t off) {
  Preferences p;
  if (!p.begin(kCacheNs, false)) return;
  if (p.getInt("off", INT32_MIN) != off) p.putInt("off", off);
  p.end();
}

void saveAlarm(const AlarmData& a) {
  Preferences p;
  if (!p.begin(kCacheNs, false)) return;
  if (!p.getBool("al_known", false) || p.getBool("al_set", false) != a.set ||
      p.getLong64("al_ep", 0) != a.epoch) {
    p.putBool("al_known", true);
    p.putBool("al_set", a.set);
    p.putLong64("al_ep", a.epoch);
    p.putString("al_lb", a.label);
  }
  p.end();
}

// ---- Wi-Fi and clock -------------------------------------------------------

bool wifiUp() {
  gRadioOn = true;
  WiFi.persistent(false);
  WiFi.setHostname("daydial");
  WiFi.mode(WIFI_STA);
  WiFi.begin(gSettings.ssid.c_str(), gSettings.pass.c_str());
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < cfg::kWifiTimeoutMs) {
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  bool ok = WiFi.status() == WL_CONNECTED;
  if (ok) {
    log_i("Wi-Fi up in %lu ms, IP %s, RSSI %d", millis() - t0,
          WiFi.localIP().toString().c_str(), WiFi.RSSI());
  } else {
    log_w("Wi-Fi connect to '%s' failed (status %d)", gSettings.ssid.c_str(), WiFi.status());
  }
  return ok;
}

void wifiDown() {
  WiFi.disconnect(/*wifioff=*/true);
  WiFi.mode(WIFI_OFF);
  gRadioOn = false;
}

bool syncClock() {
  sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
  configTime(0, 0, "time.google.com", "pool.ntp.org", "time.cloudflare.com");
  uint32_t t0 = millis();
  while (sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED && millis() - t0 < 8000) {
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  // A clock set by an earlier sync is still good if this round timed out.
  bool valid = time(nullptr) > kMinValidTime;
  mutate([&](Snapshot& s) { s.status.timeValid = valid; });
  if (!valid) log_w("NTP: clock not set");
  return valid;
}

// ---- calendar (Google Apps Script web app) ---------------------------------

uint32_t parseHexColor(const char* s) {
  if (!s || *s != '#') return 0x4285F4;
  return strtoul(s + 1, nullptr, 16) & 0xFFFFFF;
}

bool fetchCalendar() {
  WiFiClientSecure tls;
  tls.setCACert(kGoogleRootsPem);
  HTTPClient http;
  http.setReuse(false);
  // script.google.com answers with a redirect to script.googleusercontent.com
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(cfg::kHttpTimeoutMs);
  http.setConnectTimeout(cfg::kHttpTimeoutMs);
  http.setUserAgent("DayDial/1.0 (ESP32)");
  if (!http.begin(tls, gSettings.calendarUrl)) {
    CAL_ERROR("Bad calendar URL");
    return false;
  }
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    if (code < 0) {
      CAL_ERROR("Calendar: %s", HTTPClient::errorToString(code).c_str());
    } else {
      CAL_ERROR("Calendar: HTTP %d", code);
    }
    http.end();
    return false;
  }
  String body = http.getString();
  http.end();

  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    // Usually an HTML sign-in page: the web app is not shared with "Anyone".
    CAL_ERROR("Calendar: not JSON (check deploy access)");
    return false;
  }
  if (!(doc["ok"] | false)) {
    CAL_ERROR("Calendar: %s", doc["error"] | "script error");
    return false;
  }

  DayData& d = gScratch;
  d = DayData();
  strlcpy(d.date, doc["date"] | "", sizeof d.date);
  for (JsonObject e : doc["events"].as<JsonArray>()) {
    if (d.count >= kMaxEvents) break;
    CalEvent& ev = d.events[d.count++];
    ev.start = e["s"].as<long long>();
    ev.end = e["e"].as<long long>();
    ev.allDay = e["ad"] | false;
    ev.rgb = parseHexColor(e["c"] | "#4285f4");
    strlcpy(ev.title, e["t"] | "", sizeof ev.title);
  }
  d.valid = true;
  int32_t offset = doc["offset"] | 0;

  time_t now = time(nullptr);
  mutate([&](Snapshot& s) {
    s.day = d;
    s.utcOffsetMin = offset;
    s.status.lastCalOk = now;
    s.status.calError[0] = 0;
  });
  saveOffset(offset);
  log_i("Calendar: %u events for %s (UTC%+d min)", d.count, d.date, (int)offset);
  return true;
}

// ---- Nest alarm (LAN bridge, see bridge/) -----------------------------------

void fetchAlarm() {
  WiFiClient tcp;
  HTTPClient http;
  http.setReuse(false);
  http.setTimeout(6000);
  http.setConnectTimeout(4000);
  if (!http.begin(tcp, gSettings.alarmUrl)) {
    ALARM_ERROR("Bad alarm bridge URL");
    return;
  }
  int code = http.GET();
  String body = code == HTTP_CODE_OK ? http.getString() : String();
  http.end();
  if (code != HTTP_CODE_OK) {
    if (code < 0) {
      ALARM_ERROR("Alarm bridge offline");
    } else {
      ALARM_ERROR("Alarm bridge: HTTP %d", code);
    }
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, body) || !(doc["ok"] | false)) {
    ALARM_ERROR("Alarm: %s", doc["error"] | "bad reply");
    return;
  }
  AlarmData a;
  a.known = true;
  JsonVariant next = doc["next"];
  if (!next.isNull()) {
    a.set = true;
    a.epoch = next["epoch"].as<long long>();
    a.ringing = strcmp(next["status"] | "", "ringing") == 0;
    strlcpy(a.label, next["label"] | "", sizeof a.label);
  }
  time_t now = time(nullptr);
  mutate([&](Snapshot& s) {
    s.alarm = a;
    s.status.lastAlarmOk = now;
    s.status.alarmError[0] = 0;
  });
  saveAlarm(a);
  log_i("Alarm: %s", a.set ? String((long)a.epoch).c_str() : "none");
}

// ---- the task -------------------------------------------------------------

bool runSync() {
  mutate([](Snapshot& s) { s.status.syncing = true; });
  bool ok = false;
  if (!wifiUp()) {
    mutate([](Snapshot& s) { s.status.wifiFailed = true; });
  } else {
    mutate([](Snapshot& s) { s.status.wifiFailed = false; });
    if (syncClock()) {
      ok = fetchCalendar();
    } else {
      CAL_ERROR("Clock not set (NTP)");
    }
    if (gSettings.alarmUrl.length()) fetchAlarm();
  }
  wifiDown();
  mutate([](Snapshot& s) { s.status.syncing = false; });
  return ok;
}

// Regular interval, but also wake just after local midnight for the new day.
uint32_t secondsUntilNextSync() {
  uint32_t wait = cfg::kSyncIntervalS;
  time_t now = time(nullptr);
  if (now > kMinValidTime) {
    int32_t off;
    xSemaphoreTake(gLock, portMAX_DELAY);
    off = gShared.utcOffsetMin;
    xSemaphoreGive(gLock);
    int64_t local = (int64_t)now + off * 60;
    uint32_t toMidnight = 86400 - (uint32_t)(((local % 86400) + 86400) % 86400);
    if (toMidnight + 20 < wait) wait = toMidnight + 20;
  }
  return wait;
}

void taskMain(void*) {
  uint32_t waitS = 0;  // first sync right away
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(waitS * 1000UL));
    xSemaphoreTake(gRadio, portMAX_DELAY);
    bool ok = runSync();
    xSemaphoreGive(gRadio);
    waitS = ok ? secondsUntilNextSync() : cfg::kRetryIntervalS;
    log_i("next sync in %lu s (free heap %u)", waitS, ESP.getFreeHeap());
  }
}

}  // namespace

void init() {
  if (gLock) return;
  gLock = xSemaphoreCreateMutex();
  gRadio = xSemaphoreCreateMutex();
  loadCache();
  gShared.version = gVersion;
}

void start(const Settings& s) {
  gSettings = s;
  mutate([&](Snapshot& snap) { snap.status.alarmConfigured = s.alarmUrl.length() > 0; });
  WiFi.mode(WIFI_OFF);
  xTaskCreatePinnedToCore(taskMain, "sync", 16384, nullptr, 1, &gTask, 0);
}

void requestNow() {
  if (gTask) xTaskNotifyGive(gTask);
}

void stop() {
  if (!gRadio) return;
  xSemaphoreTake(gRadio, portMAX_DELAY);  // waits for a running sync to finish
  if (gTask) vTaskSuspend(gTask);
  // gRadio stays taken: no more syncs and no ADC2 reads (we restart after).
}

bool radioOn() { return gRadioOn; }

bool adcTryLock() { return gRadio && xSemaphoreTake(gRadio, 0) == pdTRUE; }

void adcUnlock() { xSemaphoreGive(gRadio); }

uint32_t version() { return gVersion; }

void snapshot(Snapshot& out) {
  xSemaphoreTake(gLock, portMAX_DELAY);
  out = gShared;
  xSemaphoreGive(gLock);
}

}  // namespace netsync
