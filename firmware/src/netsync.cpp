#include "netsync.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPmDNS.h>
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
SemaphoreHandle_t gRadio = nullptr;  // held during a sync
bool gJoinedOnce = false;            // Wi-Fi has connected since boot
TaskHandle_t gTask = nullptr;
volatile uint32_t gVersion = 1;
Snapshot gShared;
DayData gScratch;  // parse targets, kept off the task stack
DayData gScratchTomorrow;
uint32_t gCalOkMs = 0;            // millis() of the last good calendar fetch, 0 = never
int64_t gCalLocalDay = 0;         // local day number of that fetch
volatile bool gForceCal = false;  // BOOT button: fetch the calendar now

// Speaker local tokens from the calendar feed (only the sync task uses these).
constexpr int kMaxNest = 6;
struct NestToken {
  char name[64];
  char token[256];
};
NestToken gNest[kMaxNest];
int gNestCount = 0;

// Speakers found on the Wi-Fi with mDNS, matched to a token by name.
struct SpeakerAddr {
  IPAddress ip;
  char name[64];
};
SpeakerAddr gSpeakers[kMaxNest];
int gSpeakerCount = 0;
uint32_t gSpeakersAtMs = 0;
constexpr uint32_t kRediscoverMs = 6UL * 3600 * 1000;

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
  if (!p.begin(kCacheNs, false)) return;  // read-write: creates it on first boot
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

// Routers now and then refuse a join (handshake timeout, then AUTH_FAIL),
// and the display joins every minute, so one refusal gets a second try.
bool wifiUp() {
  WiFi.persistent(false);
  WiFi.setHostname("daydial");
  WiFi.mode(WIFI_STA);
  uint32_t t0 = millis();
  for (int attempt = 1; attempt <= cfg::kWifiAttempts; ++attempt) {
    WiFi.begin(gSettings.ssid.c_str(), gSettings.pass.c_str());
    uint32_t ta = millis();
    wl_status_t st = WiFi.status();
    // A refusal ends the attempt early, but only after 3 s: until then the
    // status can still be the previous attempt's.
    while (st != WL_CONNECTED && millis() - ta < cfg::kWifiTimeoutMs &&
           !(st == WL_CONNECT_FAILED && millis() - ta > 3000)) {
      vTaskDelay(pdMS_TO_TICKS(100));
      st = WiFi.status();
    }
    if (st == WL_CONNECTED) {
      log_i("Wi-Fi up in %lu ms (attempt %d), IP %s, RSSI %d", millis() - t0, attempt,
            WiFi.localIP().toString().c_str(), WiFi.RSSI());
      return true;
    }
    log_w("Wi-Fi connect to '%s' failed (status %d, attempt %d)", gSettings.ssid.c_str(), st,
          attempt);
    WiFi.disconnect(/*wifioff=*/false);
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
  return false;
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

int64_t localDay(time_t utc, int32_t offsetMin) {
  int64_t local = (int64_t)utc + offsetMin * 60;
  return local >= 0 ? local / 86400 : (local - 86399) / 86400;
}

void parseDay(JsonArrayConst events, const char* date, DayData& d) {
  d = DayData();
  strlcpy(d.date, date, sizeof d.date);
  for (JsonObjectConst e : events) {
    if (d.count >= kMaxEvents) break;
    CalEvent& ev = d.events[d.count++];
    ev.start = e["s"].as<long long>();
    ev.end = e["e"].as<long long>();
    ev.allDay = e["ad"] | false;
    ev.rgb = parseHexColor(e["c"] | "#4285f4");
    strlcpy(ev.title, e["t"] | "", sizeof ev.title);
  }
  d.valid = true;
}

void parseMarkets(JsonObjectConst m, Markets& out) {
  out = Markets();
  if (m.isNull()) return;
  out.fetched = m["t"] | 0LL;
  for (JsonObjectConst q : m["q"].as<JsonArrayConst>()) {
    const char* sym = q["s"] | "";
    if (out.count >= kMaxQuotes || !*sym || !q["p"].is<double>()) continue;
    Quote& dst = out.quotes[out.count++];
    strlcpy(dst.symbol, sym, sizeof dst.symbol);
    dst.price = q["p"].as<double>();
    dst.hasChange = q["c"].is<float>();
    dst.change = dst.hasChange ? q["c"].as<float>() : 0;
  }
  out.valid = out.count > 0;
}

// Arduino's Stream::timedRead() polls read() in a tight loop until its timeout.
// When a TLS connection drops mid-body (mbedTLS -76), HTTPClient::getString()
// sits in that loop and IDLE0 starves until the task watchdog reboots the
// board. Sleeping a tick whenever no byte is ready keeps the wait harmless.
template <class Client>
class Yielding : public Client {
 public:
  int read() override {
    int c = Client::read();
    if (c < 0) vTaskDelay(1);
    return c;
  }
};

bool fetchCalendar() {
  Yielding<WiFiClientSecure> tls;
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
  parseDay(doc["events"], doc["date"] | "", d);
  JsonObjectConst tomorrow = doc["tomorrow"];
  gScratchTomorrow = DayData();
  if (!tomorrow.isNull()) parseDay(tomorrow["events"], tomorrow["date"] | "", gScratchTomorrow);
  int32_t offset = doc["offset"] | 0;
  Markets markets;
  parseMarkets(doc["markets"], markets);

  gNestCount = 0;
  JsonArray nest = doc["nest"]["devices"];
  for (JsonObject n : nest) {
    const char* name = n["n"] | "";
    const char* token = n["t"] | "";
    if (gNestCount >= kMaxNest || !*name || !*token) continue;
    strlcpy(gNest[gNestCount].name, name, sizeof gNest[0].name);
    strlcpy(gNest[gNestCount].token, token, sizeof gNest[0].token);
    gNestCount++;
  }

  time_t now = time(nullptr);
  gCalOkMs = millis() | 1;
  gCalLocalDay = localDay(now, offset);
  mutate([&](Snapshot& s) {
    s.day = d;
    s.tomorrow = gScratchTomorrow;
    s.markets = markets;
    s.utcOffsetMin = offset;
    s.status.lastCalOk = now;
    s.status.calError[0] = 0;
  });
  saveOffset(offset);
  log_i("Calendar: %u events for %s, %u tomorrow (UTC%+d min), Nest tokens: %d, prices: %u",
        d.count, d.date, gScratchTomorrow.count, (int)offset, gNestCount, markets.count);
  return true;
}

// ---- Nest alarm -------------------------------------------------------------
// Two ways in, picked by the "Nest speaker" setting:
//  * empty or an IP address (normal): the calendar feed carries the speakers'
//    local tokens (the script refreshes them every 6 hours). The display finds
//    the speaker on the Wi-Fi with mDNS, or uses the IP, and asks it directly.
//  * an http:// URL: the optional computer bridge, bridge/nest_alarm_bridge.py.

void setAlarm(const AlarmData& a) {
  time_t now = time(nullptr);
  mutate([&](Snapshot& s) {
    s.alarm = a;
    s.status.lastAlarmOk = now;
    s.status.alarmError[0] = 0;
  });
  saveAlarm(a);
  log_i("Alarm: %s", a.set ? String((long)a.epoch).c_str() : "none");
}

void fetchAlarmBridge() {
  Yielding<WiFiClient> tcp;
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
  setAlarm(a);
}

// Asks one speaker for its alarms and keeps the earliest active one in `best`.
// Returns the HTTP status (200 ok, 404 = none set or still starting, 401 =
// token rejected) or a negative HTTPClient error.
int readSpeaker(const IPAddress& ip, const char* token, AlarmData& best, time_t now) {
  Yielding<WiFiClientSecure> tls;
  tls.setInsecure();  // the speaker has a self-signed certificate; LAN only
  HTTPClient http;
  http.setReuse(false);
  http.setTimeout(6000);
  http.setConnectTimeout(4000);
  char url[64];
  snprintf(url, sizeof url, "https://%s:8443/setup/assistant/alarms", ip.toString().c_str());
  if (!http.begin(tls, url)) return -1;
  http.addHeader("cast-local-authorization-token", token);
  http.addHeader("content-type", "application/json");
  int code = http.GET();
  String body = code == HTTP_CODE_OK ? http.getString() : String();
  http.end();
  if (code != HTTP_CODE_OK) return code;

  JsonDocument filter;
  filter["alarm"][0]["fire_time"] = true;
  filter["alarm"][0]["status"] = true;
  filter["alarm"][0]["label"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return -100;
  for (JsonObject a : doc["alarm"].as<JsonArray>()) {
    // status: 1 set, 2 ringing, 3 snoozed (0 none, 4 inactive, 5 missed)
    int status = a["status"] | 0;
    if (status < 1 || status > 3) continue;
    int64_t epoch = llround((a["fire_time"] | 0.0) / 1000.0);
    if (status != 2 && epoch < now - 15 * 60) continue;  // long past, not ringing
    if (best.set && epoch >= best.epoch) continue;
    best.set = true;
    best.epoch = epoch;
    best.ringing = status == 2;
    strlcpy(best.label, a["label"] | "", sizeof best.label);
  }
  return code;
}

const char* tokenFor(const char* name) {
  for (int k = 0; k < gNestCount; k++) {
    if (strcasecmp(gNest[k].name, name) == 0) return gNest[k].token;
  }
  return nullptr;
}

void discoverSpeakers() {
  gSpeakerCount = 0;
  gSpeakersAtMs = millis() | 1;
  if (!MDNS.begin("daydial")) {
    log_w("mDNS: could not start");
    return;
  }
  int n = MDNS.queryService("googlecast", "tcp");
  for (int i = 0; i < n; i++) {
    String fn = MDNS.txt(i, "fn");  // the name from the Google Home app
    bool known = tokenFor(fn.c_str()) != nullptr;
    // Speaker groups share their leader's IP; skip addresses we already have.
    IPAddress ip = MDNS.address(i);
    bool dup = false;
    for (int k = 0; k < gSpeakerCount; k++) dup |= gSpeakers[k].ip == ip;
    log_i("mDNS: '%s' at %s%s", fn.c_str(), ip.toString().c_str(), known ? "" : " (no token)");
    if (!known || dup || gSpeakerCount >= kMaxNest) continue;
    gSpeakers[gSpeakerCount].ip = ip;
    strlcpy(gSpeakers[gSpeakerCount].name, fn.c_str(), sizeof gSpeakers[0].name);
    gSpeakerCount++;
  }
  MDNS.end();
}

void fetchAlarmDirect() {
  if (gNestCount == 0) {
    ALARM_ERROR("Nest: no token in the feed yet");
    return;
  }
  time_t now = time(nullptr);
  AlarmData best;
  best.known = true;
  bool answered = false, rejected = false;

  IPAddress manual;
  bool fixedIp = gSettings.alarmUrl.length() && manual.fromString(gSettings.alarmUrl);
  if (fixedIp) {
    // Fixed IP: we don't know which name it has, so try each token.
    for (int k = 0; k < gNestCount && !answered; k++) {
      int code = readSpeaker(manual, gNest[k].token, best, now);
      if (code == 401) {
        rejected = true;
      } else if (code == 200 || code == 404) {
        answered = true;
      } else {
        break;  // not reachable: the other tokens won't help
      }
    }
  } else {
    bool fresh = false;
    if (gSpeakerCount == 0 || gSpeakersAtMs == 0 || millis() - gSpeakersAtMs > kRediscoverMs) {
      discoverSpeakers();
      fresh = true;
    }
    for (int round = 0; round < 2 && !answered; round++) {
      for (int i = 0; i < gSpeakerCount; i++) {
        const char* token = tokenFor(gSpeakers[i].name);
        if (!token) continue;
        int code = readSpeaker(gSpeakers[i].ip, token, best, now);
        if (code == 200 || code == 404) answered = true;
        if (code == 401) rejected = true;
        if (code < 0 || code >= 500) log_w("Nest: %s did not answer (%d)", gSpeakers[i].name, code);
      }
      if (answered || fresh) break;
      discoverSpeakers();  // its IP may have changed
      fresh = true;
    }
  }

  if (!answered) {
    if (rejected) {
      ALARM_ERROR("Nest: token rejected");
    } else if (fixedIp || gSpeakerCount) {
      ALARM_ERROR("Nest: speaker not answering");
    } else {
      ALARM_ERROR("Nest: speaker not found");
    }
    return;
  }
  setAlarm(best);
}

void fetchAlarm() {
  if (gSettings.alarmUrl.startsWith("http")) {
    fetchAlarmBridge();
  } else {
    fetchAlarmDirect();
  }
}

// ---- the task -------------------------------------------------------------

int32_t sharedOffset() {
  xSemaphoreTake(gLock, portMAX_DELAY);
  int32_t off = gShared.utcOffsetMin;
  xSemaphoreGive(gLock);
  return off;
}

bool calendarDue() {
  if (gForceCal || gCalOkMs == 0) return true;
  if (millis() - gCalOkMs >= cfg::kCalendarIntervalS * 1000UL) return true;
  return localDay(time(nullptr), sharedOffset()) != gCalLocalDay;  // a new day began
}

bool runSync() {
  bool wantCal = calendarDue();
  gForceCal = false;
  mutate([](Snapshot& s) { s.status.syncing = true; });
  bool ok = false;
  // Wi-Fi stays connected; join only at boot or after the router dropped us.
  bool connected = WiFi.status() == WL_CONNECTED;
  if (!connected) {
    if (gJoinedOnce) log_w("Wi-Fi dropped, joining again");
    connected = wifiUp();
    gJoinedOnce |= connected;
  }
  if (!connected) {
    mutate([](Snapshot& s) { s.status.wifiFailed = true; });
  } else {
    mutate([](Snapshot& s) { s.status.wifiFailed = false; });
    bool clockOk = time(nullptr) > kMinValidTime;
    if (wantCal || !clockOk) clockOk = syncClock();
    if (!clockOk) {
      CAL_ERROR("Clock not set (NTP)");
    } else {
      ok = wantCal ? fetchCalendar() : true;
    }
    fetchAlarm();
  }
  mutate([](Snapshot& s) { s.status.syncing = false; });
  return ok;
}

// Regular interval, but also wake just after local midnight for the new day.
uint32_t secondsUntilNextSync() {
  uint32_t wait = cfg::kSyncIntervalS;
  time_t now = time(nullptr);
  if (now > kMinValidTime) {
    int64_t local = (int64_t)now + sharedOffset() * 60;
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
    mutate([&](Snapshot& s) {
      s.status.failedSyncs = ok ? 0 : (s.status.failedSyncs < 255 ? s.status.failedSyncs + 1 : 255);
    });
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
  mutate([&](Snapshot& snap) { snap.status.alarmConfigured = true; });
  WiFi.mode(WIFI_OFF);
  // Lowest priority: a sync is never urgent, and core 0 also runs Wi-Fi.
  xTaskCreatePinnedToCore(taskMain, "sync", 16384, nullptr, tskIDLE_PRIORITY, &gTask, 0);
}

void requestNow() {
  gForceCal = true;
  if (gTask) xTaskNotifyGive(gTask);
}

void stop() {
  if (!gRadio) return;
  xSemaphoreTake(gRadio, portMAX_DELAY);  // waits for a running sync to finish
  if (gTask) vTaskSuspend(gTask);
  // gRadio stays taken: no more syncs (we restart after).
}

bool radioOn() { return WiFi.status() == WL_CONNECTED; }

uint32_t version() { return gVersion; }

void snapshot(Snapshot& out) {
  xSemaphoreTake(gLock, portMAX_DELAY);
  out = gShared;
  xSemaphoreGive(gLock);
}

}  // namespace netsync
