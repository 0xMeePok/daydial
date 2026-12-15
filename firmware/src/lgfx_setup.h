#pragma once
#include <LovyanGFX.hpp>

#include "config.h"

// GC9A01 240x240 round panel on VSPI.
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_GC9A01 panel_;
  lgfx::Bus_SPI bus_;
#if PIN_TFT_BL >= 0
  lgfx::Light_PWM light_;
#endif

 public:
  LGFX() {
    {
      auto c = bus_.config();
      c.spi_host = SPI3_HOST;  // VSPI: pins 18/23 go through the fast IO_MUX
      c.spi_mode = 0;
      c.freq_write = cfg::kSpiHz;
      c.freq_read = 16000000;
      c.spi_3wire = false;
      c.use_lock = true;
      c.dma_channel = SPI_DMA_CH_AUTO;
      c.pin_sclk = PIN_TFT_SCLK;
      c.pin_mosi = PIN_TFT_MOSI;
      c.pin_miso = -1;
      c.pin_dc = PIN_TFT_DC;
      bus_.config(c);
      panel_.setBus(&bus_);
    }
    {
      auto c = panel_.config();
      c.pin_cs = PIN_TFT_CS;
      c.pin_rst = PIN_TFT_RST;
      c.pin_busy = -1;
      c.panel_width = 240;
      c.panel_height = 240;
      c.memory_width = 240;
      c.memory_height = 240;
      c.offset_x = 0;
      c.offset_y = 0;
      c.offset_rotation = 0;
      c.readable = false;
      c.invert = cfg::kPanelInvert;
      c.rgb_order = cfg::kPanelBGR;
      c.dlen_16bit = false;
      c.bus_shared = false;
      panel_.config(c);
    }
#if PIN_TFT_BL >= 0
    {
      auto c = light_.config();
      c.pin_bl = PIN_TFT_BL;
      c.invert = false;
      c.freq = 12000;
      c.pwm_channel = 7;
      light_.config(c);
      panel_.setLight(&light_);
    }
#endif
    setPanel(&panel_);
  }
};
