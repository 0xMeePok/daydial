#pragma once
#include <Arduino.h>

struct Settings {
  String ssid;
  String pass;
  String calendarUrl;  // Apps Script web app URL, ending in ?key=...
  String alarmUrl;     // optional, e.g. http://192.168.1.20:8787/alarm
  bool clock24h = true;

  bool complete() const { return ssid.length() > 0 && calendarUrl.length() > 0; }
};

namespace settings {

Settings load();
void save(const Settings& s);

// Starts the "DayDial-Setup" Wi-Fi network with a setup page, saves what the
// user enters, then restarts. timeoutS = 0 waits forever.
[[noreturn]] void runPortal(const Settings& current, uint32_t timeoutS);

}  // namespace settings
