// Desktop preview of the DayDial face. Renders firmware/src/scene.cpp with
// sample data into PNG files, using the same LovyanGFX drawing code and the
// same 60-pixel bands as the ESP32. Build and run with tools/preview/build.sh.
#include <LovyanGFX.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "config.h"
#include "scene.h"

namespace {

constexpr int kBand = 60;
constexpr int32_t kOffsetMin = 0;  // sample data is in UTC

// 2026-12-15 00:00 UTC
constexpr int64_t kMidnight = 1797292800;
int64_t at(int h, int m) { return kMidnight + h * 3600 + m * 60; }

void addEvent(DayData& d, int h0, int m0, int h1, int m1, uint32_t rgb, const char* title,
              bool allDay = false) {
  CalEvent& e = d.events[d.count++];
  e.start = allDay ? kMidnight : at(h0, m0);
  e.end = allDay ? kMidnight + 86400 : at(h1, m1);
  e.allDay = allDay;
  e.rgb = rgb;
  strncpy(e.title, title, sizeof e.title - 1);
}

void addAllDay(DayData& d, int64_t dayStart, uint32_t rgb, const char* title) {
  CalEvent& e = d.events[d.count++];
  e.start = dayStart;
  e.end = dayStart + 86400;
  e.allDay = true;
  e.rgb = rgb;
  strncpy(e.title, title, sizeof e.title - 1);
}

Snapshot sampleDay() {
  Snapshot s;
  s.utcOffsetMin = kOffsetMin;
  s.day.valid = true;
  strcpy(s.day.date, "2026-12-15");
  addEvent(s.day, 0, 0, 0, 0, 0xE67C73, "Sam's birthday", true);
  addEvent(s.day, 9, 0, 9, 30, 0x039BE5, "Team standup");
  addEvent(s.day, 12, 30, 13, 30, 0x33B679, "Lunch with Priya");
  addEvent(s.day, 14, 0, 15, 0, 0x7986CB, "Design review: round display UI");
  addEvent(s.day, 16, 30, 17, 0, 0xF6BF26, "Dentist");
  addEvent(s.day, 19, 0, 21, 0, 0xF4511E, "Climbing");
  s.tomorrow.valid = true;
  strcpy(s.tomorrow.date, "2026-12-16");
  addAllDay(s.tomorrow, kMidnight + 86400, 0x0B8043, "Project deadline");
  addEvent(s.tomorrow, 24 + 7, 30, 24 + 8, 30, 0x33B679, "Gym");
  addEvent(s.tomorrow, 24 + 10, 0, 24 + 11, 0, 0x039BE5, "Coffee with Alex");
  addEvent(s.tomorrow, 24 + 18, 45, 24 + 22, 0, 0x8E24AA, "Flight to Tokyo");
  s.markets.valid = true;
  s.markets.fetched = at(14, 31);
  const struct { const char* sym; double price; float change; } quotes[] = {
      {"BTC", 97532.4, -1.2f}, {"ETH", 3412.05, 2.1f}, {"WTI", 71.24, 0.8f}};
  for (const auto& q : quotes) {
    Quote& dst = s.markets.quotes[s.markets.count++];
    strcpy(dst.symbol, q.sym);
    dst.price = q.price;
    dst.change = q.change;
    dst.hasChange = true;
  }
  s.alarm.known = true;
  s.alarm.set = true;
  s.alarm.epoch = at(24 + 7, 0);  // tomorrow 07:00
  s.status.timeValid = true;
  s.status.alarmConfigured = true;
  s.status.lastCalOk = at(14, 30);
  s.status.lastAlarmOk = at(14, 30);
  return s;
}

template <typename Draw>
void render(const std::string& path, Draw&& draw) {
  lgfx::LGFX_Sprite full;
  full.setColorDepth(24);
  full.createSprite(240, 240);
  full.fillScreen(TFT_BLACK);
  lgfx::LGFX_Sprite band;
  band.setColorDepth(16);
  band.createSprite(240, kBand);
  for (int y = 0; y < 240; y += kBand) {
    band.fillScreen(TFT_BLACK);
    draw(band, y);
    band.pushSprite(&full, 0, y);
  }
  // Binary PPM; build.sh converts it to PNG.
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) {
    fprintf(stderr, "cannot write %s\n", path.c_str());
    exit(1);
  }
  fprintf(f, "P6\n240 240\n255\n");
  for (int y = 0; y < 240; ++y) {
    for (int x = 0; x < 240; ++x) {
      auto c = full.readPixelRGB(x, y);
      unsigned char px[3] = {c.R8(), c.G8(), c.B8()};
      fwrite(px, 1, 3, f);
    }
  }
  fclose(f);
  printf("wrote %s\n", path.c_str());
}

void face(const std::string& path, const Snapshot& s, time_t now, bool h24) {
  SceneInput in;
  in.snap = &s;
  in.now = now;
  in.clock24h = h24;
  in.blinkOn = true;
  render(path, [&](lgfx::LovyanGFX& g, int y) { drawScene(g, y, in); });
}

}  // namespace

int main(int argc, char** argv) {
  std::string out = argc > 1 ? argv[1] : ".";

  Snapshot day = sampleDay();
  face(out + "/02-afternoon-12h.ppm", day, at(14, 32), false);
  // The pages take turns: today, tomorrow, markets.
  int64_t today = at(14, 32) - at(14, 32) % (3 * cfg::kAgendaPageS);
  face(out + "/01-afternoon-24h.ppm", day, today, true);
  face(out + "/08-tomorrow.ppm", day, today + cfg::kAgendaPageS, true);
  face(out + "/09-markets.ppm", day, today + 2 * cfg::kAgendaPageS, true);
  Snapshot failed = sampleDay();  // a failed sync: red dot beside the time
  strcpy(failed.status.calError, "Calendar: read Timeout");
  failed.status.failedSyncs = 3;  // red from the third failure in a row
  face(out + "/10-markets-failed.ppm", failed, today + 2 * cfg::kAgendaPageS, false);

  Snapshot evening = sampleDay();
  face(out + "/03-evening-done.ppm", evening, at(22, 10), true);

  Snapshot morning = sampleDay();
  morning.alarm.epoch = at(7, 0);
  morning.alarm.ringing = true;
  face(out + "/04-alarm-ringing.ppm", morning, at(7, 0) + 20, true);

  Snapshot error;
  error.status.wifiFailed = true;
  error.status.failedSyncs = 3;  // red from the third failure in a row
  face(out + "/05-wifi-failed.ppm", error, 0, true);

  Snapshot calErr;
  calErr.status.timeValid = true;
  strcpy(calErr.status.calError, "Calendar: not JSON (check deploy access)");
  calErr.status.failedSyncs = 3;  // red from the third failure in a row
  calErr.alarm.known = true;
  calErr.alarm.set = false;
  face(out + "/06-calendar-error.ppm", calErr, at(8, 5), true);

  render(out + "/07-setup.ppm",
         [&](lgfx::LovyanGFX& g, int y) { drawSetupScene(g, y, "DayDial-Setup", true); });
  return 0;
}
