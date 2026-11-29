#include "LightSensor.h"

#include <cmath>
#include <cstring>
#include <utility>

#include "Board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if BOARD_HAS_CAMERA
#include "esp_camera.h"
#endif
#if BOARD_HAS_LDR
#include "esp_adc/adc_oneshot.h"
#endif

namespace lightsensor {
namespace {

constexpr char TAG[] = "light";
Reading s_last;
std::function<void(const Reading&)> s_cb;
portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

// Exponential smoothing: sensor noise and a passing cloud should move the
// backlight gradually, not flicker it. But a lamp being switched is a step, and
// at this weight the step would take four samples to arrive — so a jump past
// kJumpLight counts as a step and is followed almost immediately. The deadband
// in main.cpp keeps the small stuff from repainting at all.
constexpr float kSmooth = 0.3f;
constexpr float kSmoothJump = 0.85f;
constexpr float kJumpLight = 25.0f;  // mean counts, roughly a lamp

// Preview state. The grid is a downsampled copy of the frame — for aiming, not
// metering, so it is the full frame and not the centre crop. The LDR has no
// preview: previewFrame() stays false because s_seq never advances.
uint8_t s_grid[kPreviewW * kPreviewH];
uint32_t s_seq = 0;
bool s_preview = false;
TickType_t s_previewUntil = 0;
bool s_ready = false;

struct LuxPoint {
    int mean;
    int lux;
};

// Straight-line interpolation through a table, clamped at both ends.
int interpolate(const LuxPoint* table, int n, float mean) {
    if (mean <= table[0].mean) return table[0].lux;
    for (int i = 1; i < n; i++) {
        if (mean <= table[i].mean) {
            const LuxPoint& a = table[i - 1];
            const LuxPoint& b = table[i];
            const float t = (mean - a.mean) / static_cast<float>(b.mean - a.mean);
            return static_cast<int>(a.lux + t * (b.lux - a.lux));
        }
    }
    return table[n - 1].lux;
}

#if BOARD_HAS_CAMERA

// Fixed exposure and gain (AEC value and AGC gain registers). OV2640 ranges are
// roughly 0-1200 and 0-30. 400 sits an ordinary room mid-scale, which is where a
// meter wants to be. The frame rate is not settable through this driver API, so
// the dark end is bounded by the exposure ceiling rather than by frame length.
constexpr int kExposure = 400;
constexpr int kGain = 2;

// mean grey -> lux, interpolated. Measured at the exposure/gain above, which is
// why they are constants next to it. The shape is the sensor's own response
// curve: steep through the middle, compressing at both ends where noise and
// clipping take over. Only the middle is worth anything — the ends are there so
// the published figure degrades instead of lying outright.
//
// Deliberately measured rather than computed: the sensor applies gamma, the lens
// vignettes and the module's IR-cut filter is not perfectly sharp, so a formula
// fitted to the datasheet lands within an order of magnitude at best.
constexpr LuxPoint kLuxTable[] = {
    {0, 0},     {5, 1},     {15, 3},    {30, 10},   {60, 30},
    {100, 80},  {150, 200}, {200, 500}, {240, 1200}, {255, 2000},
};

// One grab, mean of the whole frame, for the boot-time exposure sweep.
int probeMean() {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) return -1;
    uint32_t sum = 0, n = 0;
    for (size_t i = 0; i < fb->len; i += 8) {
        sum += fb->buf[i];
        n++;
    }
    esp_camera_fb_return(fb);
    return n ? static_cast<int>(sum / n) : -1;
}

#elif BOARD_HAS_LDR

// mean grey -> lux for the divider. Guesswork of the same standing as the camera
// table, and unusable until it is fitted against a real meter: an LDR's response
// is steeply nonlinear and every batch differs. The shape is right (dark at 0,
// daylight at the top), the numbers are not.
constexpr LuxPoint kLuxTable[] = {
    {0, 0},    {10, 1},   {25, 3},   {45, 10},   {70, 30},
    {100, 100}, {140, 300}, {180, 800}, {220, 2000}, {255, 5000},
};

adc_oneshot_unit_handle_t s_adc = nullptr;

#endif

}  // namespace

bool previewActive();

#if BOARD_HAS_CAMERA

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
    // QQVGA rather than the 96x96 minimum. 96x96 halved the bytes but also
    // halved the response: at the same exposure the mean went flat and the
    // reading stopped tracking the room, so the cheaper frame is the worse
    // meter. 19 KB is not a problem.
    cfg.frame_size = FRAMESIZE_QQVGA;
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
        // driven by the scene, so both go off, and then an explicit exposure
        // and gain have to be nominated or the sensor runs at whatever the
        // driver last left (which is what made the first readings read 9 lux at
        // midday).
        //
        // These two are the calibration anchor: every figure in kLuxTable and
        // every brightness threshold is only valid at this pair. Change one and
        // the table has to be measured again.
        // Order matters: set_framesize() re-enables the auto loops on this
        // sensor, so anything that must stay fixed is applied *after* it. Doing
        // it the other way round left AEC running, which holds the mean at
        // roughly half scale and makes the reading look stuck at 50% whatever
        // the room does.
        s->set_pixformat(s, PIXFORMAT_GRAYSCALE);
        s->set_framesize(s, FRAMESIZE_QQVGA);

        s->set_exposure_ctrl(s, 0);
        s->set_gain_ctrl(s, 0);
        s->set_whitebal(s, 0);
        s->set_awb_gain(s, 0);
        s->set_aec_value(s, kExposure);
        s->set_agc_gain(s, kGain);
    } else {
        ESP_LOGW(TAG, "no sensor handle; exposure stays automatic");
    }
    if (s) {
        // Diagnostic: how the sensor actually responds at this frame size. The
        // mean should climb roughly linearly until the highlight clips; if it
        // sits flat, the exposure is not being applied at all.
        for (int e = 100; e <= 1200; e *= 2) {
            s->set_aec_value(s, e);
            vTaskDelay(pdMS_TO_TICKS(100));
            ESP_LOGW(TAG, "probe exposure %d -> mean %d", e, probeMean());
        }
        s->set_aec_value(s, kExposure);
    }
    s_ready = true;
    ESP_LOGI(TAG, "camera up as a light meter");
    return true;
}

// One sample: mean over the centre crop, plus the aiming grid while it is up.
bool grab(float* out) {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) {
        ESP_LOGW(TAG, "frame grab failed");
        return false;
    }

    // Only the middle of the frame, two fifths in from every edge: the board's
    // own LEDs sit at the edges of the box and would otherwise pin a constant
    // floor under the reading, and the lens vignettes out there anyway. Within
    // each row, every 8th pixel is plenty over 19 KB and keeps the task short
    // enough not to disturb the UI.
    if (fb->width < 8 || fb->height < 8) {
        esp_camera_fb_return(fb);
        return false;
    }
    const size_t x0 = fb->width * 2 / 5, x1 = fb->width * 3 / 5;
    const size_t y0 = fb->height * 2 / 5, y1 = fb->height * 3 / 5;
    uint32_t sum = 0, n = 0;
    for (size_t y = y0; y < y1; y++) {
        const size_t row = y * fb->width;
        for (size_t x = x0; x < x1; x += 8) {
            sum += fb->buf[row + x];
            n++;
        }
    }
    if (n == 0) {
        esp_camera_fb_return(fb);
        return false;
    }

    // Thumbnail for the aiming preview, from the whole frame — but only while
    // somebody is looking at it. Metering alone does not need the grid, and
    // building it on every sample is 1200 pixels of work for nothing.
    if (previewActive()) {
        const size_t fullX0 = fb->width / 8, fullX1 = fb->width - fb->width / 8;
        const size_t fullY0 = fb->height / 8, fullY1 = fb->height - fb->height / 8;
        for (int gy = 0; gy < kPreviewH; gy++) {
            const size_t sy = fullY0 + (fullY1 - fullY0) * gy / kPreviewH;
            for (int gx = 0; gx < kPreviewW; gx++) {
                const size_t sx = fullX0 + (fullX1 - fullX0) * gx / kPreviewW;
                s_grid[gy * kPreviewW + gx] = fb->buf[sy * fb->width + sx];
            }
        }
        s_seq++;
    }

    const float raw = static_cast<float>(sum) / static_cast<float>(n);
    esp_camera_fb_return(fb);

    static bool logged = false;
    if (!logged) {
        logged = true;
        ESP_LOGW(TAG, "frame format=%d len=%u %ux%u", (int)fb->format, (unsigned)fb->len,
                 (unsigned)fb->width, (unsigned)fb->height);
    }

    *out = raw;
    return true;
}

#elif BOARD_HAS_LDR

bool init() {
    adc_oneshot_unit_init_cfg_t unit = {};
    unit.unit_id = ADC_UNIT_1;
    unit.ulp_mode = ADC_ULP_MODE_DISABLE;
    if (adc_oneshot_new_unit(&unit, &s_adc) != ESP_OK) {
        ESP_LOGW(TAG, "ADC1 init failed; light sensing disabled");
        return false;
    }

    adc_oneshot_chan_cfg_t chan = {};
    // 12 dB is the widest span this attenuator offers and the divider uses most
    // of it; the number only has to be monotonic, not accurate.
    chan.atten = ADC_ATTEN_DB_12;
    chan.bitwidth = ADC_BITWIDTH_DEFAULT;
    if (adc_oneshot_config_channel(s_adc, static_cast<adc_channel_t>(board::kLdrAdcChannel), &chan) !=
        ESP_OK) {
        ESP_LOGW(TAG, "LDR channel config failed; light sensing disabled");
        adc_oneshot_del_unit(s_adc);
        s_adc = nullptr;
        return false;
    }
    s_ready = true;
    ESP_LOGI(TAG, "LDR up as a light meter on ADC1 channel %d", board::kLdrAdcChannel);
    return true;
}

// Averaged over a handful of reads: a single ADC sample on this part is worth
// about two bits, and the divider's source impedance is high enough to notice.
bool grab(float* out) {
    uint32_t sum = 0;
    constexpr int kReads = 16;
    for (int i = 0; i < kReads; i++) {
        int raw = 0;
        if (adc_oneshot_read(s_adc, static_cast<adc_channel_t>(board::kLdrAdcChannel), &raw) != ESP_OK)
            return false;
        sum += static_cast<uint32_t>(raw);
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    float mean = static_cast<float>(sum) / kReads * 255.0f / 4095.0f;
    if (board::kLdrInverted) mean = 255.0f - mean;
    *out = mean;
    return true;
}

#else  // no light sensor on this board

// Nothing to read: the panel runs at its configured brightness. The callers
// already treat a sensor that never comes up this way, so this is the honest
// "absent" case rather than a fabricated reading.
constexpr LuxPoint kLuxTable[] = {{0, 0}, {255, 0}};  // never used; keeps sample() one shape

bool init() { return false; }
bool grab(float*) { return false; }

#endif

bool sample() {
    if (!s_ready) return false;

    float raw = 0;
    if (!grab(&raw)) return false;

    Reading r;
    r.valid = true;
    const bool jumped = s_last.valid && std::fabs(raw - s_last.mean) > kJumpLight;
    const float weight = jumped ? kSmoothJump : kSmooth;
    r.mean = s_last.valid ? s_last.mean + weight * (raw - s_last.mean) : raw;
    r.level = static_cast<int>(r.mean * 100.0f / 255.0f + 0.5f);
    r.lux = interpolate(kLuxTable, sizeof(kLuxTable) / sizeof(kLuxTable[0]), r.mean);

    portENTER_CRITICAL(&s_lock);
    s_last = r;
    portEXIT_CRITICAL(&s_lock);

    ESP_LOGI(TAG, "mean %.1f -> level %d (~%d lux)", r.mean, r.level, r.lux);
    if (s_cb) s_cb(r);
    return true;
}

const Reading& last() { return s_last; }

void setCallback(std::function<void(const Reading&)> cb) { s_cb = std::move(cb); }

void setPreview(bool on, uint32_t seconds) {
    s_preview = on;
    s_previewUntil = xTaskGetTickCount() + pdMS_TO_TICKS((seconds ? seconds : 30) * 1000);
}

bool previewActive() {
    if (!s_preview) return false;
    if ((int32_t)(xTaskGetTickCount() - s_previewUntil) >= 0) {
        s_preview = false;
        return false;
    }
    return true;
}

bool previewFrame(uint8_t* out, uint32_t* seq) {
    if (!s_seq) return false;
    memcpy(out, s_grid, sizeof s_grid);
    if (seq) *seq = s_seq;
    return true;
}

int brightnessFor(int floor, int ceiling) {
    if (ceiling < floor) ceiling = floor;
    portENTER_CRITICAL(&s_lock);
    const int level = s_last.valid ? s_last.level : 100;
    portEXIT_CRITICAL(&s_lock);
    // A hard minimum, in case a floor is configured at zero: below about 2 % the
    // backlight is effectively off and the glass reads as dead.
    int out = floor + (ceiling - floor) * level / 100;
    if (out < 2) out = 2;
    return out;
}

void run(const int* pollSeconds) {
    // First frame is often dark while the sensor settles; take one and drop it.
    sample();
    while (true) {
        // Read the setting each time rather than copying it once at task start,
        // so cmnd/<name>/settings light_poll_s takes effect without a reboot.
        int configured = pollSeconds ? *pollSeconds : 0;
        if (configured == 0) configured = 30;
        // Aiming wants a live-ish picture; metering does not.
        const int wait = previewActive() ? 1 : configured;
        vTaskDelay(pdMS_TO_TICKS(wait * 1000));
        sample();
    }
}

}  // namespace lightsensor
