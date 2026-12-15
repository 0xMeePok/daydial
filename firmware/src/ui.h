#pragma once
#include <stdint.h>
#include <time.h>

#include "model.h"

namespace ui {

void begin();
void showMessage(const char* title, const char* line1, const char* line2);
void showSetup(const char* apName, bool firstTime);
// brightness: 0-255. Without a BLK pin it is applied by scaling the pixels.
void render(const Snapshot& snap, time_t now, uint8_t brightness, bool clock24h, bool blinkOn);

}  // namespace ui
