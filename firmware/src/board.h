// Everything specific to this display board. A dash build would replace this file.
#pragma once
#define LGFX_USE_V1
#include <LovyanGFX.hpp>

// As bench-tested on your CYD: red/blue swapped and a mirrored panel, so portrait is rotation 4 or 6.
#define SCREEN_ROTATION 4        // first boot only; a short press of BOOT steps through 4, 6, 0, 2 and remembers
#define PANEL_INVERT    false
#define PANEL_RGB_ORDER true
#define BL_PIN          21
#define GPS_RX_PIN      22       // from GPS TX (connector CN1)
#define GPS_TX_PIN      27       // to GPS RX   (connector CN1)
#define GPS_BAUD        38400
#define GPS_POWER_NOTE  "GPS VCC goes to 3.3 V, not 5 V"
#define SD_SCK 18
#define SD_MISO 19
#define SD_MOSI 23
#define SD_CS 5
#define BUTTON_PIN 0             // BOOT

class Display : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9341 _panel; lgfx::Bus_SPI _bus; lgfx::Light_PWM _light;
public:
  Display() {
    { auto c = _bus.config(); c.spi_host = SPI2_HOST; c.spi_mode = 0; c.freq_write = 40000000; c.freq_read = 16000000; c.spi_3wire = false; c.use_lock = true;
      c.dma_channel = SPI_DMA_CH_AUTO; c.pin_sclk = 14; c.pin_mosi = 13; c.pin_miso = 12; c.pin_dc = 2; _bus.config(c); _panel.setBus(&_bus); }
    { auto c = _panel.config(); c.pin_cs = 15; c.pin_rst = -1; c.pin_busy = -1; c.memory_width = c.panel_width = 240; c.memory_height = c.panel_height = 320;
      c.offset_x = c.offset_y = c.offset_rotation = 0; c.dummy_read_pixel = 8; c.dummy_read_bits = 1; c.readable = true; c.invert = PANEL_INVERT;
      c.rgb_order = PANEL_RGB_ORDER; c.dlen_16bit = false; c.bus_shared = false; _panel.config(c); }
    { auto c = _light.config(); c.pin_bl = BL_PIN; c.invert = false; c.freq = 44100; c.pwm_channel = 7; _light.config(c); _panel.setLight(&_light); }
    setPanel(&_panel);
  }
};
