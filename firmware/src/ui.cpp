#include "ui.h"

#include <Arduino.h>

#include "config.h"
#include "lgfx_setup.h"
#include "scene.h"

namespace ui {
namespace {

LGFX lcd;
LGFX_Sprite band(&lcd);
int bandH = 60;            // 240x60 RGB565 = 28.8 KB, the face is pushed in 4 bands
bool swappedBytes = true;  // sprite stores RGB565 big-endian (ready for SPI)
uint8_t level = 255;

// Scales every pixel of an RGB565 buffer by level/256. This is the
// "backlight" for a module whose backlight cannot be switched.
void dimPixels(uint16_t* px, size_t n, uint8_t lvl) {
  const uint32_t k = (uint32_t)lvl + 1;
  for (size_t i = 0; i < n; ++i) {
    uint16_t c = px[i];
    if (!c) continue;  // black stays black and is most of the screen
    if (swappedBytes) c = __builtin_bswap16(c);
    uint32_t r = ((c >> 11) * k) >> 8;
    uint32_t g = (((c >> 5) & 0x3F) * k) >> 8;
    uint32_t b = ((c & 0x1F) * k) >> 8;
    c = (uint16_t)((r << 11) | (g << 5) | b);
    px[i] = swappedBytes ? __builtin_bswap16(c) : c;
  }
}

template <typename Draw>
void present(Draw&& draw) {
  for (int y = 0; y < 240; y += bandH) {
    band.fillScreen(TFT_BLACK);
    draw(band, y);
#if PIN_TFT_BL < 0
    if (level < 255) dimPixels((uint16_t*)band.getBuffer(), (size_t)band.width() * bandH, level);
#endif
    band.pushSprite(0, y);
  }
}

void applyLevel(uint8_t lvl) {
#if PIN_TFT_BL >= 0
  if (lvl != level) lcd.setBrightness(lvl);
#endif
  level = lvl;
}

}  // namespace

void begin() {
  lcd.init();
  lcd.setRotation(cfg::kRotation);
  lcd.fillScreen(TFT_BLACK);
#if PIN_TFT_BL >= 0
  lcd.setBrightness(255);
#endif
  band.setColorDepth(16);
  while (!band.createSprite(240, bandH) && bandH > 10) bandH /= 2;
  // Find out how the sprite stores RGB565 so dimming scales the right bits.
  band.drawPixel(0, 0, (uint32_t)0xFF0000u);
  uint16_t raw = ((uint16_t*)band.getBuffer())[0];
  swappedBytes = raw != 0xF800;
  log_i("Display ready, band %dx%d, swapped=%d", band.width(), bandH, swappedBytes);
}

void showMessage(const char* title, const char* line1, const char* line2) {
  present([&](lgfx::LovyanGFX& g, int y) { drawMessageScene(g, y, title, line1, line2); });
}

void showSetup(const char* apName, bool firstTime) {
  applyLevel(255);
  present([&](lgfx::LovyanGFX& g, int y) { drawSetupScene(g, y, apName, firstTime); });
}

void render(const Snapshot& snap, time_t now, uint8_t brightness, bool clock24h, bool blinkOn) {
  applyLevel(brightness);
  SceneInput in;
  in.snap = &snap;
  in.now = now;
  in.clock24h = clock24h;
  in.blinkOn = blinkOn;
  present([&](lgfx::LovyanGFX& g, int y) { drawScene(g, y, in); });
}

}  // namespace ui
