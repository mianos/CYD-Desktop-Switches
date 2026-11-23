#include "Display.h"

#include <cmath>

#include "Board.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_touch.h"
#if BOARD_PANEL_ST7796
#include "esp_lcd_st7796.h"
#include "esp_lcd_touch_gt911.h"
#else
#include "esp_lcd_touch_cst816s.h"
#endif
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace display {
namespace {

constexpr char TAG[] = "display";
constexpr uint32_t kDutyMax = 4095;
constexpr ledc_channel_t kBlChannel = LEDC_CHANNEL_0;

// Status LED, on boards that have one. Active low, so duty is inverted, and its
// own timer because the backlight owns timer 0.
constexpr ledc_channel_t kLedChannels[3] = {LEDC_CHANNEL_2, LEDC_CHANNEL_3, LEDC_CHANNEL_4};
constexpr gpio_num_t kLedPins[3] = {static_cast<gpio_num_t>(board::kLedR),
                                    static_cast<gpio_num_t>(board::kLedG),
                                    static_cast<gpio_num_t>(board::kLedB)};
constexpr uint32_t kLedMax = 255;

esp_lcd_panel_handle_t s_panel = nullptr;
esp_lcd_touch_handle_t s_touch = nullptr;
SemaphoreHandle_t s_colorDone = nullptr;

// Signalled from the SPI ISR when a queued colour transfer has finished.
bool onColorDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void* ctx) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(ctx), &woken);
  return woken == pdTRUE;
}

void initBacklight() {
  ledc_timer_config_t timer = {};
  timer.speed_mode = LEDC_LOW_SPEED_MODE;
  // 12-bit rather than 10: at a bedside floor of one or two percent, 1023 steps
  // put only a handful of duties under it and the dimmest settings come out in
  // visible jumps. 12-bit still leaves 10 kHz comfortably inside the divider.
  timer.duty_resolution = LEDC_TIMER_12_BIT;
  timer.timer_num = LEDC_TIMER_0;
  timer.freq_hz = 10000;
  timer.clk_cfg = LEDC_AUTO_CLK;
  ESP_ERROR_CHECK(ledc_timer_config(&timer));

  ledc_channel_config_t ch = {};
  ch.gpio_num = board::kLcdBacklight;
  ch.speed_mode = LEDC_LOW_SPEED_MODE;
  ch.channel = kBlChannel;
  ch.timer_sel = LEDC_TIMER_0;
  ch.duty = kDutyMax;  // full on
  ch.hpoint = 0;
  ESP_ERROR_CHECK(ledc_channel_config(&ch));
}

void initLed() {
#if BOARD_HAS_RGB_LED
  ledc_timer_config_t timer = {};
  timer.speed_mode = LEDC_LOW_SPEED_MODE;
  timer.duty_resolution = LEDC_TIMER_8_BIT;
  timer.timer_num = LEDC_TIMER_2;
  timer.freq_hz = 5000;
  timer.clk_cfg = LEDC_AUTO_CLK;
  ESP_ERROR_CHECK(ledc_timer_config(&timer));

  for (int i = 0; i < 3; i++) {
    ledc_channel_config_t ch = {};
    ch.gpio_num = kLedPins[i];
    ch.speed_mode = LEDC_LOW_SPEED_MODE;
    ch.channel = kLedChannels[i];
    ch.timer_sel = LEDC_TIMER_2;
    ch.duty = kLedMax;  // active low: full duty is off
    ch.hpoint = 0;
    ESP_ERROR_CHECK(ledc_channel_config(&ch));
  }
#endif
}

void initPanel() {
  spi_bus_config_t bus = {};
  bus.sclk_io_num = board::kLcdSclk;
  bus.mosi_io_num = board::kLcdMosi;
  bus.miso_io_num = board::kLcdMiso;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = board::kWidth * board::kHeight * sizeof(uint16_t) + 8;
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

  esp_lcd_panel_io_handle_t io = nullptr;
  esp_lcd_panel_io_spi_config_t io_cfg = {};
  io_cfg.dc_gpio_num = board::kLcdDc;
  io_cfg.cs_gpio_num = board::kLcdCs;
  io_cfg.pclk_hz = board::kLcdSpiHz;
  io_cfg.spi_mode = 0;
  io_cfg.trans_queue_depth = 10;
  io_cfg.on_color_trans_done = onColorDone;
  io_cfg.user_ctx = s_colorDone;
  io_cfg.lcd_cmd_bits = 8;
  io_cfg.lcd_param_bits = 8;
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(static_cast<esp_lcd_spi_bus_handle_t>(SPI2_HOST), &io_cfg, &io));

  esp_lcd_panel_dev_config_t cfg = {};
  cfg.reset_gpio_num = board::kLcdRst;
  cfg.rgb_ele_order = board::kRgbOrderBgr ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB;
  cfg.bits_per_pixel = 16;  // RGB565
#if BOARD_PANEL_ST7796
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7796(io, &cfg, &s_panel));
#else
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &cfg, &s_panel));
#endif
  ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
  ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
  // The Waveshare IPS panel comes up with inverted colour; the vendor BSP clears
  // it with invert_color(true), and without it the whole picture is a negative.
  // The ST7796 does not want it.
#if !BOARD_PANEL_ST7796
  ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, true));
#endif
  ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));
  // Landscape: swap the axes, then mirror X. See the board header for why.
  ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(s_panel, board::kSwapXY));
  ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, board::kMirrorX, board::kMirrorY));
}

void initTouch() {
  // IDF v6 drives I2C through i2c_master; the legacy port-based driver the
  // vendor demos use is gone.
  i2c_master_bus_config_t bus = {};
  bus.i2c_port = static_cast<i2c_port_t>(board::kTouchI2cPort);
  bus.sda_io_num = board::kI2cSda;
  bus.scl_io_num = board::kI2cScl;
  bus.clk_source = I2C_CLK_SRC_DEFAULT;
  bus.glitch_ignore_cnt = 7;
  bus.flags.enable_internal_pullup = true;

  i2c_master_bus_handle_t busHandle = nullptr;
  if (i2c_new_master_bus(&bus, &busHandle) != ESP_OK) {
    ESP_LOGW(TAG, "I2C%d init failed; touch disabled", board::kTouchI2cPort);
    return;
  }

  // Built by hand rather than with the per-driver ESP_LCD_TOUCH_IO_I2C_*_CONFIG()
  // macros: those name fields in an order the v6 struct no longer declares them
  // in, which is an error in C++20.
  esp_lcd_panel_io_handle_t tp_io = nullptr;
  esp_lcd_panel_io_i2c_config_t tp_io_cfg = {};
#if BOARD_PANEL_ST7796
  tp_io_cfg.dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS;
#else
  tp_io_cfg.dev_addr = ESP_LCD_TOUCH_IO_I2C_CST816S_ADDRESS;
#endif
  tp_io_cfg.scl_speed_hz = board::kI2cHz;
  tp_io_cfg.control_phase_bytes = 1;  // per the drivers' own macros
  tp_io_cfg.dc_bit_offset = 0;
  tp_io_cfg.lcd_cmd_bits = 8;
  tp_io_cfg.lcd_param_bits = 8;
  if (esp_lcd_new_panel_io_i2c(busHandle, &tp_io_cfg, &tp_io) != ESP_OK) {
    ESP_LOGW(TAG, "touch IO init failed; touch disabled");
    return;
  }

  esp_lcd_touch_config_t tp_cfg = {};
  tp_cfg.x_max = board::kNativeH;  // the axis the controller reports first
  tp_cfg.y_max = board::kNativeW;
  tp_cfg.rst_gpio_num = board::kTouchRst;
  tp_cfg.int_gpio_num = board::kTouchIrq;
  tp_cfg.levels.reset = 0;
  tp_cfg.levels.interrupt = 0;
  tp_cfg.flags.swap_xy = board::kTouchSwapXY;
  tp_cfg.flags.mirror_x = board::kTouchMirrorX;
  tp_cfg.flags.mirror_y = board::kTouchMirrorY;
#if BOARD_PANEL_ST7796
  const esp_err_t tpErr = esp_lcd_touch_new_i2c_gt911(tp_io, &tp_cfg, &s_touch);
#else
  const esp_err_t tpErr = esp_lcd_touch_new_i2c_cst816s(tp_io, &tp_cfg, &s_touch);
#endif
  if (tpErr != ESP_OK) {
    ESP_LOGW(TAG, "touch controller init failed; touch disabled");
    s_touch = nullptr;
  }
}

}  // namespace

void init() {
  s_colorDone = xSemaphoreCreateBinary();
  initBacklight();
  initLed();
  initPanel();
  initTouch();
  ESP_LOGI(TAG, "%s %dx%d up, touch %s", BOARD_PANEL_ST7796 ? "ST7796" : "ST7789", board::kWidth,
           board::kHeight, s_touch ? "ok" : "missing");
}

void setBrightness(int percent) {
  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;
  // Gamma 2.2 on the duty. Backlight output is roughly linear in duty while the
  // eye is not, so a linear percentage makes everything under about 30 % look
  // the same. The curve spends the resolution where it is needed.
  const float scaled = std::pow(percent / 100.0f, 2.2f);
  ledc_set_duty(LEDC_LOW_SPEED_MODE, kBlChannel,
                static_cast<uint32_t>(scaled * kDutyMax + 0.5f));
  ledc_update_duty(LEDC_LOW_SPEED_MODE, kBlChannel);
}

void setLed(uint8_t r, uint8_t g, uint8_t b) {
#if BOARD_HAS_RGB_LED
  const uint8_t value[3] = {r, g, b};
  for (int i = 0; i < 3; i++) {
    ledc_set_duty(LEDC_LOW_SPEED_MODE, kLedChannels[i], kLedMax - value[i]);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, kLedChannels[i]);
  }
#else
  // The ESP32-S3-Touch-LCD-2 has no RGB status LED. The UI already carries
  // Wi-Fi/MQTT state in the status bar, so there is nothing to mirror here.
  (void)r;
  (void)g;
  (void)b;
#endif
}

void flush(int y0, int y1, uint16_t* fb) {
  if (!s_panel) return;
  const int pixels = board::kWidth * (y1 - y0);
  // The panel wants big-endian RGB565 over SPI and the buffer is little-endian,
  // so swap each pixel in place before handing it to the DMA.
  for (int i = 0; i < pixels; i++)
    fb[i] = static_cast<uint16_t>((fb[i] >> 8) | (fb[i] << 8));
  // draw_bitmap queues the transfer and returns immediately; wait for the ISR
  // so the caller can safely overwrite fb with the next band.
  xSemaphoreTake(s_colorDone, 0);
  esp_lcd_panel_draw_bitmap(s_panel, 0, y0, board::kWidth, y1, fb);
  xSemaphoreTake(s_colorDone, pdMS_TO_TICKS(200));
}

bool readTouch(uint16_t* x, uint16_t* y, uint16_t* strength) {
  if (!s_touch) return false;
  if (esp_lcd_touch_read_data(s_touch) != ESP_OK) return false;
  esp_lcd_touch_point_data_t point = {};
  uint8_t count = 0;
  const bool pressed = esp_lcd_touch_get_data(s_touch, &point, &count, 1) == ESP_OK && count > 0;
  if (pressed) {
    if (x) *x = point.x;
    if (y) *y = point.y;
  }
  if (strength) *strength = point.strength;
  return pressed;
}

}  // namespace display
