#include "settings.h"

#include <Preferences.h>
#include <WiFi.h>
#include <WiFiManager.h>

#include <vector>

#include "config.h"
#include "ui.h"

namespace settings {
namespace {
constexpr const char* kNamespace = "daydial";
}

Settings load() {
  Settings s;
  Preferences p;
  if (p.begin(kNamespace, /*readOnly=*/true)) {
    s.ssid = p.getString("ssid", "");
    s.pass = p.getString("pass", "");
    s.calendarUrl = p.getString("cal", "");
    s.alarmUrl = p.getString("alarm", "");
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
      "alarm", "Nest alarm bridge URL (optional, e.g. http://192.168.1.20:8787/alarm)",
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
