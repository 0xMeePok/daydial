#pragma once
#include <stdint.h>

// DayDial hardware and behaviour settings.
// Wiring: see wiring.png and docs/SPEC.md.
//
// The ESP32 board is wide enough that only breadboard row "a" is free, so
// only the bottom header (3V3 GND D15 D2 D4 D16 D17 D5 D18 D19 D21 RX0 TX0
// D22 D23) can be wired with ordinary jumpers. Every pin below comes from that
// header except the light sensor's (see PIN_LDR).

// GC9A01 1.28" round display (240x240, SPI)
#define PIN_TFT_SCLK 18  // display SCL  (VSPI clock, direct IO_MUX pin)
#define PIN_TFT_MOSI 23  // display SDA  (VSPI data, direct IO_MUX pin)
#define PIN_TFT_CS 21    // display CS
#define PIN_TFT_DC 19    // display DC   (MISO is not used, so 19 is free)
#define PIN_TFT_RST 22   // display RST
// All five display pins sit at the right end of the header (columns 9-15),
// next to the display, and none of them is a boot strapping pin.

// The 7-pin module has no BLK pin: its backlight is wired straight to VCC.
// Brightness is done in software by scaling every pixel before it is sent.
// With a module that has a BLK pin, wire it to a free GPIO and set it here
// to get PWM backlight dimming instead.
#define PIN_TFT_BL -1

// Photoresistor divider (3V3 - LDR - GPIO32 - 10k - GND).
// GPIO32 is ADC1, which works while Wi-Fi is on, so Wi-Fi stays connected.
// (ADC2 pins such as GPIO4 can't be read while Wi-Fi is on.) GPIO32 is on the
// header the board covers; wire 12 in wiring.png runs flat under the ESP32 to
// reach it. Unlike GPIO34-39 it has the pulls the startup wiring check uses.
#define PIN_LDR 32

// BOOT button on the dev board: short press = sync now, hold 3 s = setup.
#define PIN_BUTTON 0

namespace cfg {

// Display
constexpr uint8_t kRotation = 0;      // 0-3: rotate the picture in 90° steps
constexpr bool kPanelInvert = true;   // flip if colours look like a negative
constexpr bool kPanelBGR = false;     // flip if red and blue are swapped
constexpr uint32_t kSpiHz = 40000000;

// Sync
// Every sync reads the Nest alarm (speaker on the Wi-Fi, fast); the calendar
// and the clock are fetched on every kCalendarIntervalS, at midnight and on
// the BOOT button. Wi-Fi stays connected between syncs and is only joined
// again when the router drops it.
constexpr uint32_t kSyncIntervalS = 60;
constexpr uint32_t kCalendarIntervalS = 60;  // every sync
constexpr uint32_t kRetryIntervalS = 60;
constexpr uint32_t kWifiTimeoutMs = 15000;
constexpr int kWifiAttempts = 2;            // joins tried per sync
// The status dot turns red only after this many failed syncs in a row (one
// a minute), so a single refused join or dropped download doesn't show.
constexpr uint8_t kRedAfterFailures = 3;
constexpr uint32_t kHttpTimeoutMs = 15000;
constexpr uint32_t kStaleAfterS = 30 * 60;  // amber status dot after this

// Auto-brightness. Values are 0-255 of full brightness.
// Divider voltage at GPIO32 rises with light (photoresistor to 3.3 V, 10 kOhm
// to GND, as in the wiring diagram). If the two parts are swapped, the voltage
// falls with light instead: set kLdrToGround to true and the firmware mirrors
// the reading (kLdrSupplyMv - reading).
constexpr bool kLdrToGround = false;
constexpr int kLdrSupplyMv = 3300;
// Between these two ends brightness follows 1 - (1 - t)^2: it eases off
// gently while the room is still lit and drops steeply only near darkness.
// Set from the prototype: afternoon light about 3050 mV (full), early evening
// room light about 2450-2500 mV (about three quarters), and the sensor covered by
// a finger about 2150-2210 mV (kBrightMin).
constexpr int kLdrDarkMv = 2200;    // at or below: kBrightMin
constexpr int kLdrBrightMv = 2950;  // at or above: kBrightMax
// 25 % of full: the dimmest the screen goes. The backlight itself stays on
// (no BLK pin), so black areas keep a faint glow whatever this is.
constexpr uint8_t kBrightMin = 64;
constexpr uint8_t kBrightMax = 255;
constexpr uint8_t kBrightDefault = 200;  // until the first reading
constexpr float kBrightTauS = 1.5f;      // fade time constant

// The agenda alternates between today and tomorrow every this many seconds.
constexpr uint32_t kAgendaPageS = 6;

// Setup portal
constexpr const char* kApName = "DayDial-Setup";
constexpr uint32_t kPortalTimeoutS = 300;  // when opened with the button
constexpr uint32_t kLongPressMs = 3000;

}  // namespace cfg
