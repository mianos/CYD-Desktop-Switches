#include "Display.h"

#include "esp_timer.h"

#include <cmath>

#include "Board.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#if BOARD_PANEL_ILI9341
#include "esp_lcd_ili9341.h"
#elif BOARD_PANEL_ST7796
#include "esp_lcd_st7796.h"
#endif
#if BOARD_TOUCH_XPT2046
// The XPT2046 has no IDF driver component; readTouch() speaks to it directly.
#else
#include "driver/i2c_master.h"
#include "esp_lcd_touch.h"
#if BOARD_TOUCH_I2C_GT911
#include "esp_lcd_touch_gt911.h"
#else
#include "esp_lcd_touch_cst816s.h"
#endif
#endif

namespace display {
namespace {

constexpr char TAG[] = "display";
constexpr uint32_t kDutyMax = 4095;
constexpr ledc_channel_t kBlChannel = LEDC_CHANNEL_0;

// Own timer: the backlight owns timer 0 and the RGB LED owns timer 2.
constexpr ledc_channel_t kLedChannels[3] = {LEDC_CHANNEL_2, LEDC_CHANNEL_3, LEDC_CHANNEL_4};
constexpr gpio_num_t kLedPins[3] = {static_cast<gpio_num_t>(board::kLedR),
                                    static_cast<gpio_num_t>(board::kLedG),
                                    static_cast<gpio_num_t>(board::kLedB)};
constexpr uint32_t kLedMax = 255;

esp_lcd_panel_handle_t s_panel = nullptr;
SemaphoreHandle_t s_colorDone = nullptr;
bool s_touchReady = false;
uint32_t s_flushCount = 0, s_flushTimeouts = 0, s_flushMaxUs = 0;
uint64_t s_flushTotalUs = 0;
uint32_t s_touchReads = 0, s_touchErrors = 0, s_touchMaxUs = 0;

#if BOARD_TOUCH_XPT2046
spi_device_handle_t s_touchSpi = nullptr;
#else
esp_lcd_touch_handle_t s_touch = nullptr;
#if !BOARD_TOUCH_I2C_GT911
// The Espressif CST816S driver discards the event bits in the coordinate
// high bytes: release/none frames and the all-0xFF idle frame are reported
// as touches. Read the six register bytes here and gate on the event.
esp_lcd_panel_io_handle_t s_cstIo = nullptr;
#endif
#endif

// Signalled from the SPI ISR when a queued colour transfer has finished.
bool onColorDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void* ctx) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(ctx), &woken);
  return woken == pdTRUE;
}

void initBacklight() {
  ledc_timer_config_t timer = {};
  timer.speed_mode = LEDC_LOW_SPEED_MODE;
  // 12-bit: 10-bit quantises the bottom few percent into visible steps.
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
    ch.duty = BOARD_LED_ACTIVE_LOW ? kLedMax : 0;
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
#if BOARD_PANEL_ILI9341
  ESP_ERROR_CHECK(esp_lcd_new_panel_ili9341(io, &cfg, &s_panel));
#elif BOARD_PANEL_ST7796
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7796(io, &cfg, &s_panel));
#else
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &cfg, &s_panel));
#endif
  ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
  ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
  // Only the Waveshare's ST7789 wants this; the ILI9341 and ST7796 do not.
#if BOARD_PANEL_ST7789
  ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, true));
#endif
  ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));
  // Landscape: swap the axes, then apply MX/MY as the board header requires.
  ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(s_panel, board::kSwapXY));
  ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, board::kMirrorX, board::kMirrorY));
}

#if BOARD_TOUCH_XPT2046

// X/Y are 12-bit differential; Z1/Z2 must be single-ended for pressure.
constexpr uint8_t kCmdX = 0xD0;
constexpr uint8_t kCmdY = 0x90;
constexpr uint8_t kCmdZ1 = 0xB1;
constexpr uint8_t kCmdZ2 = 0xC1;

void initTouch() {
  // Own bus here, so the LCD keeps its 40 MHz.
#if BOARD_TOUCH_SHARES_LCD_BUS
  // Shared bus: just add a slower device, the driver reprograms the clock per transfer.
  const spi_host_device_t touchHost = SPI2_HOST;
#else
  spi_bus_config_t bus = {};
  bus.sclk_io_num = board::kTouchSclk;
  bus.mosi_io_num = board::kTouchMosi;
  bus.miso_io_num = board::kTouchMiso;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = 64;
  if (spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_DISABLED) != ESP_OK) {
    ESP_LOGW(TAG, "touch SPI bus failed; touch disabled");
    return;
  }
  const spi_host_device_t touchHost = SPI3_HOST;
#endif

  spi_device_interface_config_t dev = {};
  dev.mode = 0;
  dev.clock_speed_hz = board::kTouchSpiHz;
  dev.spics_io_num = board::kTouchCs;
  dev.queue_size = 1;
  if (spi_bus_add_device(touchHost, &dev, &s_touchSpi) != ESP_OK) {
    ESP_LOGW(TAG, "touch device add failed; touch disabled");
    s_touchSpi = nullptr;
    return;
  }

if constexpr (board::kTouchIrq != GPIO_NUM_NC) {
  // No internal pull-up on this pad; presence still comes from pressure.
  gpio_config_t irq = {};
  irq.pin_bit_mask = 1ULL << board::kTouchIrq;
  irq.mode = GPIO_MODE_INPUT;
  irq.pull_up_en = GPIO_PULLUP_DISABLE;  // not available on this pad
  irq.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&irq);
}
  s_touchReady = true;
}

uint16_t xptRead(uint8_t cmd) {
  if (!s_touchSpi) return 0;
  uint8_t tx[3] = {cmd, 0x00, 0x00};
  uint8_t rx[3] = {0, 0, 0};
  spi_transaction_t t = {};
  t.length = 24;  // 8-bit command + 16 data bits
  t.tx_buffer = tx;
  t.rx_buffer = rx;
  // Polling avoids sharing the interrupt/queue path with the async LCD DMA.
  if (spi_device_polling_transmit(s_touchSpi, &t) != ESP_OK) return 0;
  // The 12 data bits sit in the top of the 16-bit reply.
  return static_cast<uint16_t>((static_cast<uint16_t>(rx[1]) << 5) | (rx[2] >> 3));
}

std::optional<Touch> readTouchImpl() {
  if (!s_touchSpi) return std::nullopt;
  const uint16_t z1 = xptRead(kCmdZ1);
  const uint16_t z2 = xptRead(kCmdZ2);
  const auto pressure = static_cast<uint16_t>(z1 + 4095 - z2);
  // Gate on pressure: the ranges only mean anything while the plate is down.
  if (pressure < board::kTouchPressureMin) return std::nullopt;
  return Touch{xptRead(kCmdX), xptRead(kCmdY), pressure};
}

#else  // I2C touch

void initTouch() {
  // IDF v6: i2c_master, not the legacy port driver.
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

  // By hand: the v6 struct no longer matches the vendor's macros.
  esp_lcd_panel_io_handle_t tp_io = nullptr;
  esp_lcd_panel_io_i2c_config_t tp_io_cfg = {};
#if BOARD_TOUCH_I2C_GT911
  tp_io_cfg.dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS;
#else
  tp_io_cfg.dev_addr = ESP_LCD_TOUCH_IO_I2C_CST816S_ADDRESS;
#endif
  tp_io_cfg.scl_speed_hz = board::kI2cHz;
  tp_io_cfg.control_phase_bytes = 1;  // per the drivers' own macros
  tp_io_cfg.dc_bit_offset = 0;
  tp_io_cfg.lcd_cmd_bits = 8;
  tp_io_cfg.lcd_param_bits = 8;
  // The CST816D can stretch SCL / NACK while its bus recovers. 0 means wait
  // forever, which made the UI loop miss taps for seconds at a time.
  tp_io_cfg.transaction_timeout_ms = 20;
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
#if BOARD_TOUCH_I2C_GT911
  const esp_err_t tpErr = esp_lcd_touch_new_i2c_gt911(tp_io, &tp_cfg, &s_touch);
#else
  const esp_err_t tpErr = esp_lcd_touch_new_i2c_cst816s(tp_io, &tp_cfg, &s_touch);
#endif
  if (tpErr != ESP_OK) {
    ESP_LOGW(TAG, "touch controller init failed; touch disabled");
    s_touch = nullptr;
    return;
  }
#if !BOARD_TOUCH_I2C_GT911
  s_cstIo = tp_io;
  // CST816S/D defaults to auto-sleep after ~2 s. In standby it stops answering
  // I2C polling until touched, which is the wrong mode for a polled panel and
  // makes the first tap after idle unreliable. Keep it in dynamic mode.
  const uint8_t disableSleep = 0x01;
  const esp_err_t sleepErr =
      esp_lcd_panel_io_tx_param(s_cstIo, 0xFE, &disableSleep, 1);
  if (sleepErr != ESP_OK) {
    ESP_LOGW(TAG, "CST816D auto-sleep disable failed: %s", esp_err_to_name(sleepErr));
  }
#endif
  s_touchReady = true;
}

#if BOARD_TOUCH_I2C_GT911
std::optional<Touch> readTouchImpl() {
  if (!s_touch) return std::nullopt;
  if (esp_lcd_touch_read_data(s_touch) != ESP_OK) return std::nullopt;
  esp_lcd_touch_point_data_t point = {};
  uint8_t count = 0;
  if (esp_lcd_touch_get_data(s_touch, &point, &count, 1) != ESP_OK || count == 0)
    return std::nullopt;
  return Touch{point.x, point.y, point.strength};
}
#else
std::optional<Touch> readTouchImpl() {
  if (!s_cstIo) return std::nullopt;
  // 0x01 gesture, 0x02 finger count, 0x03-0x06 coordinates. Bits 7:6 of the
  // coordinate-high byte are the event: 0 press down, 1 lift up, 2 contact,
  // 3 none. Only down/contact is a touch in progress.
  uint8_t b[6] = {};
  if (esp_lcd_panel_io_rx_param(s_cstIo, 0x01, b, sizeof b) != ESP_OK) {
    s_touchErrors++;
    return std::nullopt;
  }
  const uint8_t fingers = b[1];
  const uint8_t event = b[2] >> 6;
  const uint16_t x = (static_cast<uint16_t>(b[2] & 0x0F) << 8) | b[3];
  const uint16_t y = (static_cast<uint16_t>(b[4] & 0x0F) << 8) | b[5];
  if (fingers == 0 || (event != 0 && event != 2)) return std::nullopt;
  // An idle/standby frame can be all 0xFF. This panel reports about 0..320,
  // so 0xFFF (and anything far outside the physical range) is not a touch.
  if (x == 0x0FFF || y == 0x0FFF || x > 600 || y > 600) return std::nullopt;
  return Touch{x, y, 0};
}
#endif

#endif  // touch flavour

std::optional<Touch> readTouchImpl();

}  // namespace

std::optional<Touch> readTouch() {
  const int64_t startUs = esp_timer_get_time();
  auto touch = readTouchImpl();
  const uint32_t elapsedUs = static_cast<uint32_t>(esp_timer_get_time() - startUs);
  s_touchReads++;
  if (elapsedUs > s_touchMaxUs) s_touchMaxUs = elapsedUs;
  return touch;
}

void init() {
  s_colorDone = xSemaphoreCreateBinary();
  initBacklight();
  initLed();
  initPanel();
  initTouch();
#if defined(PANEL_BL_SWEEP)
  backlightSweep();
#endif
  ESP_LOGI(TAG, "%s %dx%d up, touch %s",
#if BOARD_PANEL_ILI9341
           "ILI9341",
#elif BOARD_PANEL_ST7796
           "ST7796",
#else
           "ST7789",
#endif
           board::kWidth, board::kHeight, s_touchReady ? "ok" : "missing");
}

int s_brightness = 0;

void setBrightness(int percent) {
  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;
  s_brightness = percent;
  // Gamma 2.2: the backlight is linear in duty, the eye is not.
  const float scaled = std::pow(percent / 100.0f, 2.2f);
  ledc_set_duty(LEDC_LOW_SPEED_MODE, kBlChannel,
                static_cast<uint32_t>(scaled * kDutyMax + 0.5f));
  ledc_update_duty(LEDC_LOW_SPEED_MODE, kBlChannel);
}

int currentBrightness() {
  return s_brightness;
}

void setLed(uint8_t r, uint8_t g, uint8_t b) {
#if BOARD_HAS_RGB_LED
  const uint8_t value[3] = {r, g, b};
  for (int i = 0; i < 3; i++) {
    ledc_set_duty(LEDC_LOW_SPEED_MODE, kLedChannels[i],
                  BOARD_LED_ACTIVE_LOW ? kLedMax - value[i] : value[i]);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, kLedChannels[i]);
  }
#else
  // No RGB LED on this board.
  (void)r;
  (void)g;
  (void)b;
#endif
}

void flush(int y0, int y1, uint16_t* fb) {
  if (!s_panel) return;
  const int pixels = board::kWidth * (y1 - y0);
  // Big-endian RGB565 over SPI; the buffer is little-endian.
  for (int i = 0; i < pixels; i++)
    fb[i] = static_cast<uint16_t>((fb[i] >> 8) | (fb[i] << 8));
  // draw_bitmap is async; wait for the ISR before the buffer is reused.
  xSemaphoreTake(s_colorDone, 0);
  const int64_t startUs = esp_timer_get_time();
  esp_lcd_panel_draw_bitmap(s_panel, 0, y0, board::kWidth, y1, fb);
  const bool done = xSemaphoreTake(s_colorDone, pdMS_TO_TICKS(200)) == pdTRUE;
  const uint32_t elapsedUs = static_cast<uint32_t>(esp_timer_get_time() - startUs);
  s_flushCount++;
  s_flushTotalUs += elapsedUs;
  if (elapsedUs > s_flushMaxUs) s_flushMaxUs = elapsedUs;
  if (!done) s_flushTimeouts++;
}

TouchStats touchStats() {
  return {s_touchReads, s_touchErrors, s_touchMaxUs};
}

FlushStats stats() {
  return {s_flushCount, s_flushTimeouts, s_flushMaxUs, s_flushTotalUs};
}

}  // namespace display
