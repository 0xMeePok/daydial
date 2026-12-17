#pragma once
#include <stdint.h>

// Photoresistor on GPIO32 (ADC1) -> smoothed display brightness.
namespace light {

void begin();
void update();        // call every ~100 ms; skips reads while Wi-Fi is on
uint8_t level();      // display brightness, 0-255
int millivolts();     // filtered divider voltage, -1 before the first read

}  // namespace light
