#pragma once
#include <LovyanGFX.hpp>
#include <time.h>

#include "model.h"

// Pure drawing code for the 240x240 round face. It only uses the LovyanGFX
// drawing API, so the same code renders on the ESP32 and in the desktop
// preview (tools/preview). `originY` is the screen row that maps to row 0 of
// `dst`: the face is drawn in horizontal bands to save RAM.

struct SceneInput {
  const Snapshot* snap = nullptr;
  time_t now = 0;        // unix seconds; values before 2023 mean "clock not set"
  bool clock24h = true;
  bool blinkOn = false;  // toggles every second (ringing alarm)
};

void drawScene(lgfx::LovyanGFX& dst, int originY, const SceneInput& in);
void drawSetupScene(lgfx::LovyanGFX& dst, int originY, const char* apName, bool firstTime);
void drawMessageScene(lgfx::LovyanGFX& dst, int originY, const char* title,
                      const char* line1, const char* line2);
