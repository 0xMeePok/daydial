#include "settings.h"

#include <Preferences.h>
#include <WiFi.h>
#include <WiFiManager.h>

#include <vector>

#include "config.h"
#include "ui.h"

// Optional, not in git: firmware/src/local_config.h can set
//   #define DAYDIAL_DEFAULT_CALENDAR_URL "https://script.google.com/.../exec?key=..."
// so the setup page starts with the calendar URL filled in.
#if __has_include("local_config.h")
#include "local_config.h"
#endif
#ifndef DAYDIAL_DEFAULT_CALENDAR_URL
#define DAYDIAL_DEFAULT_CALENDAR_URL ""
#endif

namespace settings {
namespace {
constexpr const char* kNamespace = "daydial";
}

Settings load() {
  Settings s;
  Preferences p;
  // Opened read-write so a first boot creates the namespace instead of
  // logging "nvs_open failed: NOT_FOUND". Nothing is written here.
  if (p.begin(kNamespace, /*readOnly=*/false)) {
    // getString() logs an error for a missing key, so check first.
    auto str = [&p](const char* key) { return p.isKey(key) ? p.getString(key, "") : String(); };
    s.ssid = str("ssid");
    s.pass = str("pass");
    s.calendarUrl = p.isKey("cal") ? str("cal") : String(DAYDIAL_DEFAULT_CALENDAR_URL);
    s.alarmUrl = str("alarm");
    s.clock24h = p.getBool("h24", true);
    p.end();
  }
  return s;
}

void save(const Settings& s) {
  Preferences p;
  p.begin(kNamespace, /*readOnly=*/false);
  p.putString("ssid", s.ssid);
  p.putString("pass", s.pass);
  p.putString("cal", s.calendarUrl);
  p.putString("alarm", s.alarmUrl);
  p.putBool("h24", s.clock24h);
  p.end();
}

void runPortal(const Settings& current, uint32_t timeoutS) {
  ui::showSetup(cfg::kApName, !current.complete());

  WiFiManager wm;
  wm.setTitle("DayDial");
  wm.setHostname("daydial");
  wm.setConfigPortalTimeout(timeoutS);
  wm.setConnectTimeout(20);
  wm.setBreakAfterConfig(true);  // return after Save even if Wi-Fi fails
  std::vector<const char*> menu = {"wifi", "info", "exit"};
  wm.setMenu(menu);

  WiFiManagerParameter calendar(
      "cal", "Calendar URL (Apps Script web app, ends with ?key=...)",
      current.calendarUrl.c_str(), 400);
  WiFiManagerParameter alarm(
      "alarm", "Nest speaker (optional): leave empty to find it automatically, or enter its IP address",
      current.alarmUrl.c_str(), 200);
  WiFiManagerParameter clock24h(
      "h24", "24-hour clock", "1", 2,
      current.clock24h ? "type=\"checkbox\" checked" : "type=\"checkbox\"",
      WFM_LABEL_AFTER);
  wm.addParameter(&calendar);
  wm.addParameter(&alarm);
  wm.addParameter(&clock24h);

  bool connected = wm.startConfigPortal(cfg::kApName);

  Settings next = current;
  String ssid = wm.getWiFiSSID();
  if (ssid.length()) {
    next.ssid = ssid;
    next.pass = wm.getWiFiPass();
  }
  next.calendarUrl = String(calendar.getValue());
  next.calendarUrl.trim();
  next.alarmUrl = String(alarm.getValue());
  next.alarmUrl.trim();
  next.clock24h = strcmp(clock24h.getValue(), "1") == 0;

  // Only overwrite saved settings when the user actually submitted the form
  // (a timeout or "Exit" leaves the fields as they were).
  bool changed = next.ssid != current.ssid || next.pass != current.pass ||
                 next.calendarUrl != current.calendarUrl ||
                 next.alarmUrl != current.alarmUrl || next.clock24h != current.clock24h;
  if (changed && next.ssid.length()) {
    save(next);
    ui::showMessage("Saved", connected ? "Wi-Fi connected" : "restarting...", nullptr);
  } else {
    ui::showMessage("Setup closed", "restarting...", nullptr);
  }
  delay(1500);
  ESP.restart();
  for (;;) {
  }
}

}  // namespace settings
