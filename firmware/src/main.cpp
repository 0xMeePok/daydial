// DayDial: today's Google Calendar and your Nest alarm on a round display,
// with brightness that follows the room light.
#include <Arduino.h>

#include "config.h"
#include "light.h"
#include "netsync.h"
#include "settings.h"
#include "ui.h"

namespace {

Settings gSettings;
Snapshot gSnap;

enum class Press { None, Short, Long };

Press pollButton() {
  static bool down = false, longFired = false;
  static uint32_t since = 0;
  bool now = digitalRead(PIN_BUTTON) == LOW;
  uint32_t ms = millis();
  if (now && !down) {
    down = true;
    longFired = false;
    since = ms;
  } else if (now && down && !longFired && ms - since >= cfg::kLongPressMs) {
    longFired = true;
    return Press::Long;
  } else if (!now && down) {
    down = false;
    if (!longFired && ms - since > 40) return Press::Short;
  }
  return Press::None;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(50);
  log_i("DayDial starting");
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  ui::begin();
  ui::showMessage("DayDial", "starting...", nullptr);

  gSettings = settings::load();
  netsync::init();
  light::begin();

  if (!gSettings.complete()) settings::runPortal(gSettings, 0);  // first boot
  netsync::start(gSettings);
}

void loop() {
  static uint32_t lastLightMs = 0, lastFrameMs = 0, lastLogMs = 0;
  static uint32_t shownVersion = 0;
  static time_t shownSecond = 0;
  static int shownLevel = -1;

  uint32_t ms = millis();
  if (ms - lastLightMs >= 100) {
    lastLightMs = ms;
    light::update();
  }

  switch (pollButton()) {
    case Press::Short:
      log_i("button: sync now");
      netsync::requestNow();
      break;
    case Press::Long:
      log_i("button: setup portal");
      netsync::stop();
      settings::runPortal(gSettings, cfg::kPortalTimeoutS);
      break;
    case Press::None:
      break;
  }

  time_t now = time(nullptr);
  uint32_t version = netsync::version();
  int level = light::level();
  bool due = now != shownSecond || version != shownVersion || abs(level - shownLevel) >= 3;
  if (due && ms - lastFrameMs >= 40) {
    if (version != shownVersion) netsync::snapshot(gSnap);
    ui::render(gSnap, now, (uint8_t)level, gSettings.clock24h, now & 1);
    shownVersion = version;
    shownSecond = now;
    shownLevel = level;
    lastFrameMs = ms;
  }

  if (ms - lastLogMs >= 15000) {
    lastLogMs = ms;
    log_i("light %d mV -> brightness %d/255, Wi-Fi %s, heap %u", light::millivolts(), level,
          netsync::radioOn() ? "connected" : "off", ESP.getFreeHeap());
  }
  delay(5);
}
