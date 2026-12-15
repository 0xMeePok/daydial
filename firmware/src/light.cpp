#include "light.h"

#include <Arduino.h>
#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_cali_scheme.h>
#include <esp_adc/adc_oneshot.h>
#include <math.h>

#include "config.h"
#include "netsync.h"

// The ESP-IDF oneshot driver is used directly (not analogRead) because it
// reports ESP_ERR_TIMEOUT when Wi-Fi holds ADC2, instead of silently
// returning 0 the way analogRead does.

namespace light {
namespace {

adc_oneshot_unit_handle_t gUnit = nullptr;
adc_cali_handle_t gCali = nullptr;
adc_channel_t gChannel;
float gMv = -1.0f;
float gLevel = cfg::kBrightDefault;
uint32_t gLastMs = 0;

float targetFor(float mv) {
  float t = (mv - cfg::kLdrDarkMv) / float(cfg::kLdrBrightMv - cfg::kLdrDarkMv);
  t = t < 0 ? 0 : (t > 1 ? 1 : t);
  return cfg::kBrightMin + t * t * (cfg::kBrightMax - cfg::kBrightMin);
}

}  // namespace

void begin() {
  gLastMs = millis();
  adc_unit_t unit;
  if (adc_oneshot_io_to_channel(PIN_LDR, &unit, &gChannel) != ESP_OK) {
    log_e("GPIO%d is not an ADC pin", PIN_LDR);
    return;
  }
  adc_oneshot_unit_init_cfg_t unitCfg = {};
  unitCfg.unit_id = unit;
  unitCfg.ulp_mode = ADC_ULP_MODE_DISABLE;
  if (adc_oneshot_new_unit(&unitCfg, &gUnit) != ESP_OK) {
    log_e("ADC unit init failed");
    gUnit = nullptr;
    return;
  }
  adc_oneshot_chan_cfg_t chanCfg = {};
  chanCfg.atten = ADC_ATTEN_DB_12;  // 0 - ~3.1 V
  chanCfg.bitwidth = ADC_BITWIDTH_12;
  adc_oneshot_config_channel(gUnit, gChannel, &chanCfg);
#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
  adc_cali_line_fitting_config_t caliCfg = {};
  caliCfg.unit_id = unit;
  caliCfg.atten = ADC_ATTEN_DB_12;
  caliCfg.bitwidth = ADC_BITWIDTH_12;
  if (adc_cali_create_scheme_line_fitting(&caliCfg, &gCali) != ESP_OK) gCali = nullptr;
#endif
  log_i("Light sensor on GPIO%d (ADC%d ch%d), calibrated: %s", PIN_LDR, unit + 1,
        gChannel, gCali ? "yes" : "no");
}

void update() {
  uint32_t ms = millis();
  float dt = (ms - gLastMs) / 1000.0f;
  gLastMs = ms;

  if (gUnit && netsync::adcTryLock()) {
    int raw = 0;
    esp_err_t err = adc_oneshot_read(gUnit, gChannel, &raw);
    netsync::adcUnlock();
    if (err == ESP_OK) {
      int mv = raw * 3100 / 4095;
      if (gCali) adc_cali_raw_to_voltage(gCali, raw, &mv);
      gMv = gMv < 0 ? mv : gMv + (mv - gMv) * 0.25f;  // knock down sample noise
    }
  }

  float target = gMv < 0 ? cfg::kBrightDefault : targetFor(gMv);
  float k = 1.0f - expf(-dt / cfg::kBrightTauS);
  gLevel += (target - gLevel) * k;
}

uint8_t level() {
  float v = gLevel < 0 ? 0 : (gLevel > 255 ? 255 : gLevel);
  return (uint8_t)lroundf(v);
}

int millivolts() { return gMv < 0 ? -1 : (int)lroundf(gMv); }

}  // namespace light
