#include "LightSensor.h"

#include <cmath>
#include <utility>

#include "Board.h"
#include "esp_camera.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

namespace lightsensor {
namespace {

constexpr char TAG[] = "light";
Reading s_last;
std::function<void(const Reading&)> s_cb;
portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

// Exponential smoothing: a lamp switching on or a cloud passing should move the
// backlight, not flicker it.
constexpr float kSmooth = 0.3f;

}  // namespace

bool init() {
    camera_config_t cfg = {};
    cfg.pin_pwdn = board::kCamPwdn;
    cfg.pin_reset = board::kCamReset;
    cfg.pin_xclk = board::kCamXclk;
    cfg.pin_sccb_sda = board::kCamSiod;
    cfg.pin_sccb_scl = board::kCamSioc;

    cfg.pin_d7 = board::kCamY9;
    cfg.pin_d6 = board::kCamY8;
    cfg.pin_d5 = board::kCamY7;
    cfg.pin_d4 = board::kCamY6;
    cfg.pin_d3 = board::kCamY5;
    cfg.pin_d2 = board::kCamY4;
    cfg.pin_d1 = board::kCamY3;
    cfg.pin_d0 = board::kCamY2;

    cfg.pin_vsync = board::kCamVsync;
    cfg.pin_href = board::kCamHref;
    cfg.pin_pclk = board::kCamPclk;

    // XCLK on its own LEDC timer/channel: the backlight owns timer 0 / channel
    // 0, and the camera driver's default would silently reprogram it.
    cfg.xclk_freq_hz = 20000000;
    cfg.ledc_timer = LEDC_TIMER_1;
    cfg.ledc_channel = LEDC_CHANNEL_1;

    cfg.pixel_format = PIXFORMAT_GRAYSCALE;  // luma only; no decode needed
    cfg.frame_size = FRAMESIZE_QQVGA;        // 160x120, 19 KB
    cfg.jpeg_quality = 12;
    cfg.fb_count = 1;
    cfg.fb_location = CAMERA_FB_IN_PSRAM;
    cfg.grab_mode = CAMERA_GRAB_LATEST;

    const esp_err_t err = esp_camera_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "camera init failed (%s); light sensing disabled", esp_err_to_name(err));
        return false;
    }

    sensor_t* s = esp_camera_sensor_get();
    if (s) {
        // Auto exposure would hold the mean constant as the light changes, and
        // auto gain would do the same a stop later — the reading has to be
        // driven by the scene, so both go off.
        s->set_exposure_ctrl(s, 0);
        s->set_gain_ctrl(s, 0);
        s->set_whitebal(s, 0);
        s->set_awb_gain(s, 0);
    } else {
        ESP_LOGW(TAG, "no sensor handle; exposure stays automatic");
    }
    ESP_LOGI(TAG, "camera up as a light meter");
    return true;
}

bool sample() {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) {
        ESP_LOGW(TAG, "frame grab failed");
        return false;
    }

    // Sub-sample: every 8th byte is plenty for a mean over 19 KB and keeps the
    // task short enough not to disturb the UI.
    uint32_t sum = 0, n = 0;
    for (size_t i = 0; i < fb->len; i += 8) {
        sum += fb->buf[i];
        n++;
    }
    esp_camera_fb_return(fb);
    if (n == 0) return false;

    const float raw = static_cast<float>(sum) / static_cast<float>(n);

    Reading r;
    r.valid = true;
    r.mean = s_last.valid ? s_last.mean + kSmooth * (raw - s_last.mean) : raw;
    r.level = static_cast<int>(r.mean * 100.0f / 255.0f + 0.5f);
    // Rough only: the sensor's gamma is unknown, so lux is a squared guess.
    r.lux = static_cast<int>(std::pow(r.mean / 255.0f, 2.0f) * 800.0f);

    portENTER_CRITICAL(&s_lock);
    s_last = r;
    portEXIT_CRITICAL(&s_lock);

    ESP_LOGI(TAG, "mean %.1f -> level %d (~%d lux)", r.mean, r.level, r.lux);
    if (s_cb) s_cb(r);
    return true;
}

const Reading& last() { return s_last; }

void setCallback(std::function<void(const Reading&)> cb) { s_cb = std::move(cb); }

int brightnessFor(int floor, int ceiling) {
    if (ceiling < floor) ceiling = floor;
    portENTER_CRITICAL(&s_lock);
    const int level = s_last.valid ? s_last.level : 100;
    portEXIT_CRITICAL(&s_lock);
    // Below 8 % the glass is unreadable even at night, so the floor is enforced
    // here rather than left to the caller.
    int out = floor + (ceiling - floor) * level / 100;
    if (out < 8) out = 8;
    return out;
}

void run(uint32_t seconds) {
    if (seconds == 0) seconds = 30;
    // First frame is often dark while the sensor settles; take one and drop it.
    sample();
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(seconds * 1000));
        sample();
    }
}

}  // namespace lightsensor
