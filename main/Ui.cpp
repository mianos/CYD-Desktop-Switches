#include "Ui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <optional>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#include <cJSON.h>

#include "Board.h"
#include "Config.h"
#include "Display.h"
#include "JsonWrapper.h"
#include "MqttClient.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "font_gen.h"

namespace ui {
namespace {

constexpr char TAG[] = "ui";

// Raw ranges come from the board header, in the controller's own axes.
constexpr int kRawXMin = board::kTouchRawXMin, kRawXMax = board::kTouchRawXMax;
constexpr int kRawYMin = board::kTouchRawYMin, kRawYMax = board::kTouchRawYMax;

constexpr TickType_t kFrameMs = pdMS_TO_TICKS(20);
// A CST816D ghost touch is a frame or two (20-40 ms at the 20 ms loop); a
// real tap is ~60-150 ms. 60 ms here rejected normal 60 ms taps because the
// loop only samples every 20 ms. 30 ms rejects a one-frame ghost and still
// accepts a quick tap at the first sample after it settles.
constexpr TickType_t kTapDebounce = pdMS_TO_TICKS(30);
// The CST816D can present a phantom contact while it initialises; do not arm
// touch until a clean no-touch period has elapsed after boot.
constexpr TickType_t kTouchBootGuard = pdMS_TO_TICKS(1000);

// Maps [inMin, inMax] onto [0, outMax], clamped; inMax below inMin reverses it.
int mapAxis(int v, int inMin, int inMax, int outMax) {
  const int span = inMax - inMin;
  int out = (v - inMin) * outMax / (span != 0 ? span : 1);
  if (out < 0) out = 0;
  if (out > outMax) out = outMax;
  return out;
}

// --- Touch calibration --------------------------------------------------------
// Four corner presses fit an affine map into NVS; it outranks the header's ranges.
struct Affine {
  float a, b, c, d, e, f;
  bool valid = false;
};

constexpr char kCalNamespace[] = "panel";
constexpr char kCalKey[] = "touchcal";
constexpr uint32_t kCalMagic = 0x43414C31;  // 'CAL1'

struct CalBlob {
  uint32_t magic;
  float a, b, c, d, e, f;
};

Affine s_cal;

void loadCal() {
  nvs_handle_t h;
  if (nvs_open(kCalNamespace, NVS_READONLY, &h) != ESP_OK) return;
  CalBlob b = {};
  size_t len = sizeof b;
  if (nvs_get_blob(h, kCalKey, &b, &len) == ESP_OK && len == sizeof b && b.magic == kCalMagic) {
    Affine c{b.a, b.b, b.c, b.d, b.e, b.f, true};
    if (std::fabs(c.a * c.e - c.b * c.d) > 1e-6f) {
      s_cal = c;
      ESP_LOGI(TAG, "touch calibration from NVS");
    }
  }
  nvs_close(h);
}

bool saveCal(const Affine& c) {
  nvs_handle_t h;
  if (nvs_open(kCalNamespace, NVS_READWRITE, &h) != ESP_OK) return false;
  const CalBlob b{kCalMagic, c.a, c.b, c.c, c.d, c.e, c.f};
  const bool ok = nvs_set_blob(h, kCalKey, &b, sizeof b) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}

// Raw sample to landscape pixels; kTouchTransposed says whether to swap first.
std::pair<int, int> touchToScreen(uint16_t rawX, uint16_t rawY) {
  if (s_cal.valid) {
    const float rx = rawX, ry = rawY;
    const int x = static_cast<int>(lroundf(s_cal.a * rx + s_cal.b * ry + s_cal.c));
    const int y = static_cast<int>(lroundf(s_cal.d * rx + s_cal.e * ry + s_cal.f));
    return {std::clamp(x, 0, board::kWidth - 1), std::clamp(y, 0, board::kHeight - 1)};
  }
  const uint16_t x = board::kTouchTransposed ? rawY : rawX;
  const uint16_t y = board::kTouchTransposed ? rawX : rawY;
  return {mapAxis(x, kRawXMin, kRawXMax, board::kWidth - 1),
          mapAxis(y, kRawYMin, kRawYMax, board::kHeight - 1)};
}

// Internal DMA heap, not PSRAM: the S3's PSRAM DMA path needs oct-mode configured.
constexpr int kBandH = 24;
constexpr int kBandPixels = board::kWidth * kBandH;

// Narrowest toggle that still fits an ON/OFF badge beside its label.
constexpr int kCompactW = 104;

constexpr int kGap = 8;
constexpr int kStatusH = 38;

// The gear in the status bar is the way into the second page from the glass.
constexpr int kGearR = 6;
// Drawn after the device name, so it sits where a finger lands easily rather
// than against the edge; the calibration page puts it in the same place.
int s_gearCx = 90;
// Everything left of the MQTT/WIFI indicators opens Settings, so the title and
// the area around the small gear are one large target.
int s_statusTapMaxX = board::kWidth;

// Reserved for the clock; auto rows share what is left.
constexpr int kFooterH = 26;

// Before 2020 SNTP has not landed; draw no clock rather than 1970.
constexpr time_t kClockValidAfter = 1600000000;

uint16_t* s_fb = nullptr;  // band buffer
int s_bandY0 = 0, s_bandY1 = 0;

MqttClient* s_mqtt = nullptr;
std::string s_tapTopic;
std::string s_baseTopic;  // sends the settings page's brightness commands
std::atomic<bool>* s_wifiUp = nullptr;
std::atomic<bool>* s_mqttUp = nullptr;
void (*s_stateChanged)() = nullptr;  // main's brightness re-evaluator

// Layout + wiring, straight out of the JSON config.
cfg::UiConfig s_cfg;

// Per row: the largest face every label in it fits, so the row matches.
std::vector<const font::Face*> s_rowFace;

// Set by the MQTT task when a button's state changed.
std::atomic<bool> s_stateDirty{false};
std::atomic<bool> s_nightClock{false};
std::atomic<bool> s_nightForced{false};
uint32_t s_lastRenderMs = 0;
uint32_t s_renderCount = 0;
uint32_t s_tapsAccepted = 0, s_tapsRejected = 0;
uint32_t s_lastPressMove = 0, s_lastPressSamples = 0;

// Momentary buttons have no state, so a press flashes the box instead.
int s_flashIdx = -1;
TickType_t s_flashUntil = 0;
constexpr TickType_t kFlashMs = pdMS_TO_TICKS(350);

TickType_t s_lastQuery = 0;
bool s_queryNow = true;  // send every query once connected

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// Writes one pixel, clipped to the band currently being rendered.
inline void plot(int x, int y, uint16_t color) {
  if (x < 0 || x >= board::kWidth) return;
  if (y < s_bandY0 || y >= s_bandY1) return;
  s_fb[(y - s_bandY0) * board::kWidth + x] = color;
}

void fill(uint16_t color) {
  for (int i = 0; i < kBandPixels; i++) s_fb[i] = color;
}

void rect(int x, int y, int w, int h, uint16_t color) {
  if (x < 0) { w += x; x = 0; }
  if (x + w > board::kWidth) w = board::kWidth - x;
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++)
      plot(xx, yy, color);
}

void frame(int x, int y, int w, int h, uint16_t color) {
  rect(x, y, w, 1, color);
  rect(x, y + h - 1, w, 1, color);
  rect(x, y, 1, h, color);
  rect(x + w - 1, y, 1, h, color);
}

// Blends one glyph pixel of coverage 0-15 over whatever is already in the band.
void blend(int x, int y, uint16_t color, uint8_t alpha) {
  if (x < 0 || x >= board::kWidth || y < s_bandY0 || y >= s_bandY1) return;
  uint16_t& dst = s_fb[(y - s_bandY0) * board::kWidth + x];
  const int inv = 15 - alpha;
  const int dr = (dst >> 11) & 0x1F, dg = (dst >> 5) & 0x3F, db = dst & 0x1F;
  const int sr = (color >> 11) & 0x1F, sg = (color >> 5) & 0x3F, sb = color & 0x1F;
  dst = static_cast<uint16_t>((((dr * inv + sr * alpha) / 15) << 11) |
                              (((dg * inv + sg * alpha) / 15) << 5) |
                              ((db * inv + sb * alpha) / 15));
}

// One glyph with its pen at (penX, baseline). Coverage values are 0-15.
void drawGlyph(const font::Face& face, int penX, int baseline, char c, uint16_t color) {
  const font::Glyph* g = font::glyph(face, c);
  if (!g || g->w == 0) return;
  const int sx = penX + g->left, sy = baseline + g->top;
  const int stride = (g->w + 1) / 2;
  for (int row = 0; row < g->h; row++) {
    const uint8_t* bits = face.bits + g->offset + row * stride;
    for (int col = 0; col < g->w; col++) {
      const uint8_t byte = bits[col >> 1];
      const uint8_t a = (col & 1) ? (byte & 0x0F) : (byte >> 4);
      if (a) blend(sx + col, sy + row, color, a);
    }
  }
}

int advanceOf(const font::Face& face, char c) {
  const font::Glyph* g = font::glyph(face, c);
  return g ? g->advance : face.ascent / 2;
}

int textW(const font::Face& face, const char* s) {
  int w = 0;
  for (; *s; s++) w += advanceOf(face, *s);
  return w;
}

void drawTextAt(const font::Face& face, int x, int baseline, const char* s,
                uint16_t color) {
  for (; *s; s++) {
    drawGlyph(face, x, baseline, *s, color);
    x += advanceOf(face, *s);
  }
}

// Trailing `tracking` px between characters; used for the device name.
void drawTextTracked(const font::Face& face, int x, int baseline, const char* s,
                     uint16_t color, int tracking) {
  for (; *s; s++) {
    drawGlyph(face, x, baseline, *s, color);
    x += advanceOf(face, *s) + tracking;
  }
}

int textWTracked(const font::Face& face, const std::string& s, int tracking) {
  const int n = static_cast<int>(s.size());
  return textW(face, s.c_str()) + (n > 1 ? tracking * (n - 1) : 0);
}

// A small filled disc: the connection LEDs in the status bar.
void disc(int cx, int cy, int r, uint16_t color) {
  for (int dy = -r; dy <= r; dy++)
    for (int dx = -r; dx <= r; dx++)
      if (dx * dx + dy * dy <= r * r + r) plot(cx + dx, cy + dy, color);
}

// Ring with eight teeth: the settings gear, drawn rather than glyph'd because
// the font carries no icons.
void drawGear(int cx, int cy, int r, uint16_t color, uint16_t bg) {
  disc(cx, cy, r, color);
  disc(cx, cy, r - 3, bg);
  for (int i = 0; i < 8; i++) {
    const float a = static_cast<float>(i) * 3.14159265f / 4.0f;
    const int tx = cx + static_cast<int>(lroundf((r + 1) * cosf(a)));
    const int ty = cy + static_cast<int>(lroundf((r + 1) * sinf(a)));
    rect(tx - 1, ty - 1, 2, 2, color);
  }
}

// Baseline that puts `face`'s line box in the middle of rows [y, y + h).
int centredBaseline(const font::Face& face, int y, int h) {
  return y + h / 2 + face.ascent - face.lineHeight / 2;
}

// Touches land a few pixels outside a box near the panel edges.
constexpr int kHitSlop = 4;

bool inBox(int x, int y, int bx, int by, int bw, int bh) {
  return x >= bx - kHitSlop && x < bx + bw + kHitSlop &&
         y >= by - kHitSlop && y < by + bh + kHitSlop;
}

// Walk a dot separated path ("ZbReceived.0x1234.Power") through a JSON object.
cJSON* walkPath(cJSON* root, const std::string& path) {
  cJSON* cur = root;
  size_t start = 0;
  while (cur && start < path.size()) {
    size_t dot = path.find('.', start);
    if (dot == std::string::npos) dot = path.size();
    const std::string key = path.substr(start, dot - start);
    cur = key.empty() ? cur : cJSON_GetObjectItem(cur, key.c_str());
    start = dot + 1;
  }
  return cur;
}

// mqttwrapper matches topics as regex, so a topic's dots have to be escaped.
std::string regexEscape(const std::string& s) {
  static const char* special = R"(\.^$|()[]{}*+?)";
  std::string out;
  for (char c : s) {
    if (strchr(special, c)) out += '\\';
    out += c;
  }
  return out;
}

// Updates every button watching `topic` from the value at its state path.
esp_err_t onState(MqttClient*, const std::string& topic, const JsonWrapper& doc, void*) {
  cJSON* root = cJSON_Parse(doc.ToString().c_str());
  if (!root) return ESP_OK;

  bool changed = false;
  bool onChanged = false;
  for (auto& b : s_cfg.buttons) {
    if (!b.hasState() || b.stateTopic != topic) continue;
    const std::string value = cfg::scalarText(walkPath(root, b.statePath));
    if (value.empty()) continue;
    bool on = false;
    for (const auto& accepted : b.onValues) {
      if (accepted == value) { on = true; break; }
    }
    if (on != b.isOn) {
      b.isOn = on;
      changed = true;
      onChanged = true;
      ESP_LOGI(TAG, "%s -> %s (from %s)", b.label.c_str(), on ? "ON" : "OFF", topic.c_str());
    }
    if (b.showState && b.stateText != value) {
      b.stateText = value;
      changed = true;
    }
  }

  cJSON_Delete(root);
  if (changed) s_stateDirty = true;
  if (onChanged && s_stateChanged) s_stateChanged();
  return ESP_OK;
}

// Publishes the config's payload; a toggle sends on/off from its last known state.
void handleTap(int x, int y, int pressMs) {
  for (size_t i = 0; i < s_cfg.buttons.size(); i++) {
    auto& b = s_cfg.buttons[i];
    if (!inBox(x, y, b.x, b.y, b.w, b.h)) continue;

    const bool toggle = b.isToggle();
    const std::string payload = toggle ? (b.isOn ? b.off : b.on) : b.press;
    // Both timestamps go out, so finger-to-packet is separable from RF delay.
    const auto nowMs = [] { return esp_timer_get_time() / 1000; };
    if (s_mqtt && !s_tapTopic.empty()) {
      JsonWrapper mark;
      mark.AddItem("ev", std::string("tap"));
      mark.AddItem("t", static_cast<int>(nowMs() & 0x7fffffff));
      mark.AddItem("label", b.label);
      mark.AddItem("x", x);
      mark.AddItem("y", y);
      mark.AddItem("ms", pressMs);
      s_mqtt->publish(s_tapTopic, mark.ToString());
    }
    if (s_mqtt) s_mqtt->publish(b.topic, payload);
    if (s_mqtt && !s_tapTopic.empty()) {
      JsonWrapper mark;
      mark.AddItem("ev", std::string("sent"));
      mark.AddItem("t", static_cast<int>(nowMs() & 0x7fffffff));
      s_mqtt->publish(s_tapTopic, mark.ToString());
    }
    ESP_LOGI(TAG, "tap '%s' -> %s %s", b.label.c_str(), b.topic.c_str(), payload.c_str());

    if (toggle) {
      b.isOn = !b.isOn;
      if (s_stateChanged) s_stateChanged();
    } else {
      s_flashIdx = static_cast<int>(i);
      s_flashUntil = xTaskGetTickCount() + kFlashMs;
    }
    // Redraw with the local state now: otherwise the green ON fill only
    // appears when the plug/light reports its state back, a couple of seconds
    // later. The real state message still corrects this if the command fails.
    s_stateDirty = true;
    return;
  }
}

void drawNightClock() {
  fill(rgb565(5, 4, 3));  // near-black warm, not pure OLED black
  const time_t now = time(nullptr);
  char clock[8] = "--:--";
  char date[32] = "";
  struct tm stamp {};
  if (now > kClockValidAfter) {
    localtime_r(&now, &stamp);
    strftime(clock, sizeof clock, "%H:%M", &stamp);
    strftime(date, sizeof date, "%a %d %b", &stamp);
  }

  // Warm amber (~2700 K): minimal blue, still readable at 15% backlight.
  const uint16_t ink = rgb565(224, 169, 109);
  const uint16_t dim = rgb565(156, 123, 88);
  // The 174 px condensed face spans nearly the full width and height. Keep
  // the date small at the bottom so the time is the whole screen.
  const int clockW = textW(font::clock, clock);
  drawTextAt(font::clock, (board::kWidth - clockW) / 2,
             centredBaseline(font::clock, 0, board::kHeight), clock, ink);
  if (date[0]) {
    const int dateW = textW(font::small, date);
    drawTextAt(font::small, (board::kWidth - dateW) / 2,
               centredBaseline(font::small, board::kHeight - 40, 28), date, dim);
  }
}

void drawScene() {
  const bool wUp = s_wifiUp && s_wifiUp->load();
  const bool mUp = s_mqttUp && s_mqttUp->load();
  const uint16_t ok = rgb565(0, 255, 0);
  const uint16_t white = rgb565(255, 255, 255);

  fill(rgb565(10, 11, 24));

  // Status bar: name left, connection dots right.
  rect(0, 0, board::kWidth, kStatusH, rgb565(17, 19, 32));
  rect(0, 0, board::kWidth, 1, rgb565(40, 44, 70));           // top highlight
  rect(0, kStatusH - 1, board::kWidth, 1, rgb565(5, 6, 12));  // bottom rule

  const uint16_t labelCol = rgb565(150, 158, 186);
  const uint16_t ledOk = rgb565(30, 220, 110), ledBad = rgb565(255, 80, 90);
  const int statusBase = centredBaseline(font::small, 0, kStatusH);

  // LED + label pairs, laid out from the right edge inwards.
  int x = board::kWidth - 10 - textW(font::small, "MQTT");
  drawTextAt(font::small, x, statusBase, "MQTT", labelCol);
  disc(x - 7, statusBase - 4, 2, mUp ? ledOk : ledBad);
  int statusLeft = x - 9;
  x = statusLeft - 12 - textW(font::small, "WIFI");
  drawTextAt(font::small, x, statusBase, "WIFI", labelCol);
  disc(x - 7, statusBase - 4, 2, wUp ? ledOk : ledBad);
  statusLeft = x - 9;
  s_statusTapMaxX = statusLeft;

  // Tracked and muted, truncated so it never reaches the gear or the dots.
  const int accentX = kGap + 4;
  rect(accentX, (kStatusH - 16) / 2, 3, 16, rgb565(0, 150, 255));

  constexpr int kTracking = 2;
  const int titleX = accentX + 9;
  const int room = statusLeft - 12 - titleX - (2 * kGearR + 14);
  std::string title = s_cfg.title;
  const font::Face* tf =
      textWTracked(font::mid, title, kTracking) <= room ? &font::mid : &font::small;
  int tw = 0;
  size_t keep = 0;
  for (; keep < title.size(); keep++) {
    const int add = advanceOf(*tf, title[keep]) + (keep ? kTracking : 0);
    if (tw + add > room) break;
    tw += add;
  }
  title.resize(keep);
  drawTextTracked(*tf, titleX, centredBaseline(*tf, 0, kStatusH), title.c_str(),
                  rgb565(198, 205, 228), kTracking);

  s_gearCx = std::min(titleX + tw + 12 + kGearR, statusLeft - 12 - kGearR);
  drawGear(s_gearCx, kStatusH / 2, kGearR, rgb565(126, 134, 158), rgb565(17, 19, 32));

  // Filled when a toggle is on; flashed briefly for a momentary press.
  for (size_t i = 0; i < s_cfg.buttons.size(); i++) {
    const auto& b = s_cfg.buttons[i];
    const bool flash = (static_cast<int>(i) == s_flashIdx);
    // Latched selections (HEAT/COOL) publish on press but still light when on.
    const bool lit = b.hasState() && b.isOn && !b.showState;
    rect(b.x, b.y, b.w, b.h, lit ? rgb565(0, 130, 60) : rgb565(28, 30, 50));
    frame(b.x, b.y, b.w, b.h, (lit || flash) ? ok : rgb565(90, 92, 120));

    // Labels in a row share one face (chosen in layout()) so they line up.
    const font::Face& face = (b.row >= 0 && b.row < static_cast<int>(s_rowFace.size()))
                                 ? *s_rowFace[b.row]
                                 : font::big;
    const int baseline = centredBaseline(face, b.y, b.h);

    if (b.showState) {
      // Readout: the live value replaces the label.
      const char* text = b.stateText.empty() ? "--" : b.stateText.c_str();
      const int w = textW(font::mid, text);
      drawTextAt(font::mid, b.x + (b.w - w) / 2, centredBaseline(font::mid, b.y, b.h),
                 text, white);
    } else if (b.isToggle() && b.w >= kCompactW) {
      const char* st = b.isOn ? "ON" : "OFF";
      const int stateW = textW(font::mid, st);
      drawTextAt(face, b.x + 10, baseline, b.label.c_str(), white);
      drawTextAt(font::mid, b.x + b.w - 10 - stateW, baseline, st,
                 b.isOn ? ok : rgb565(170, 170, 180));
    } else {
      // Includes compact toggles, which have no room for a badge.
      drawTextAt(face, b.x + (b.w - textW(face, b.label.c_str())) / 2, baseline,
                 b.label.c_str(), white);
    }
  }

  // Clock, small and centred; blank until SNTP has set the time.
  const time_t now = time(nullptr);
  if (now > kClockValidAfter) {
    struct tm stamp {};
    localtime_r(&now, &stamp);
    char clock[16];
    strftime(clock, sizeof clock, "%H:%M", &stamp);
    drawTextAt(font::mid, (board::kWidth - textW(font::mid, clock)) / 2,
               centredBaseline(font::mid, board::kHeight - kGap - kFooterH, kFooterH),
               clock, rgb565(150, 158, 186));
  }
}

using Vec3 = std::array<double, 3>;
using Point = std::array<int, 2>;
using Corners = std::array<Point, 4>;

// Gaussian elimination with partial pivoting; nullopt when the system is singular.
std::optional<Vec3> solve3(const std::array<Vec3, 3>& m, const Vec3& v) {
  double a[3][4];
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 3; j++) a[i][j] = m[i][j];
    a[i][3] = v[i];
  }
  for (int c = 0; c < 3; c++) {
    int piv = c;
    for (int r = c + 1; r < 3; r++)
      if (std::fabs(a[r][c]) > std::fabs(a[piv][c])) piv = r;
    if (std::fabs(a[piv][c]) < 1e-9) return std::nullopt;
    if (piv != c)
      for (int k = 0; k < 4; k++) std::swap(a[c][k], a[piv][k]);
    for (int r = 0; r < 3; r++) {
      if (r == c) continue;
      const double f = a[r][c] / a[c][c];
      for (int k = c; k < 4; k++) a[r][k] -= f * a[c][k];
    }
  }
  Vec3 out{};
  for (int i = 0; i < 3; i++) out[i] = a[i][3] / a[i][i];
  return out;
}

// Least squares over four corners; nullopt when they are degenerate.
std::optional<Affine> fitAffine(const Corners& raw, const Corners& scr) {
  std::array<Vec3, 3> S{};
  Vec3 bx{}, by{};
  for (int i = 0; i < 4; i++) {
    const Vec3 r{static_cast<double>(raw[i][0]), static_cast<double>(raw[i][1]), 1.0};
    for (int a = 0; a < 3; a++) {
      for (int b = 0; b < 3; b++) S[a][b] += r[a] * r[b];
      bx[a] += r[a] * scr[i][0];
      by[a] += r[a] * scr[i][1];
    }
  }
  const auto ax = solve3(S, bx);
  const auto ay = solve3(S, by);
  if (!ax || !ay) return std::nullopt;
  const Affine c{static_cast<float>((*ax)[0]), static_cast<float>((*ax)[1]),
                 static_cast<float>((*ax)[2]), static_cast<float>((*ay)[0]),
                 static_cast<float>((*ay)[1]), static_cast<float>((*ay)[2]), true};
  if (std::fabs(c.a * c.e - c.b * c.d) < 1e-6f) return std::nullopt;  // collapsed
  return c;
}

// --- Calibration page ---------------------------------------------------------
enum class Page { panel, settings, calibration };
enum class CalState { off, active, done, failed };
CalState s_calState = CalState::off;
Page s_page = Page::panel;
TickType_t s_calReturnAt = 0;
int s_calPoint = 0;
Corners s_calRaw{};

Point calTarget(int i) {
  const int w = board::kWidth, h = board::kHeight;
  return {(i == 0 || i == 3) ? w / 8 : w * 7 / 8, (i < 2) ? h / 8 : h * 7 / 8};
}

void drawCalPage() {
  fill(rgb565(8, 9, 14));
  const int w = board::kWidth, h = board::kHeight;

  if (s_calState == CalState::active) {
    const auto [tx, ty] = calTarget(s_calPoint);
    rect(tx - 44, ty - 1, 89, 3, rgb565(90, 200, 255));
    rect(tx - 1, ty - 44, 3, 89, rgb565(90, 200, 255));
    disc(tx, ty, 7, rgb565(255, 90, 90));

    char msg[48];
    snprintf(msg, sizeof msg, "Touch target %d of 4", s_calPoint + 1);
    drawTextAt(font::mid, (w - textW(font::mid, msg)) / 2, h / 2 - 40, msg, rgb565(255, 255, 255));
    const char* sub = "press the dot, then release";
    drawTextAt(font::small, (w - textW(font::small, sub)) / 2, h / 2 - 10, sub,
               rgb565(150, 155, 175));
    return;
  }

  const char* big = (s_calState == CalState::done) ? "Calibrated" : "Calibration failed";
  const char* sub = (s_calState == CalState::done) ? "back to the panel"
                                             : "tap to try again";
  drawTextAt(font::big, (w - textW(font::big, big)) / 2, h / 2 - 20, big,
             (s_calState == CalState::done) ? rgb565(90, 220, 120) : rgb565(255, 120, 120));
  drawTextAt(font::small, (w - textW(font::small, sub)) / 2, h / 2 + 20, sub,
             rgb565(150, 155, 175));
}

void renderCal() {
  for (int band = 0; band < board::kHeight; band += kBandH) {
    s_bandY0 = band;
    s_bandY1 = (band + kBandH < board::kHeight) ? band + kBandH : board::kHeight;
    drawCalPage();
    display::flush(s_bandY0, s_bandY1, s_fb);
  }
}

void beginCalibration() {
  s_page = Page::calibration;
  s_calState = CalState::active;
  s_calPoint = 0;
  ESP_LOGW(TAG, "touch calibration started");
  renderCal();
}

// --- Settings page ------------------------------------------------------------
struct Rect {
  int x, y, w, h;
};

Rect backRect() { return {board::kWidth - 96, 6, 84, 30}; }
Rect trackRect() { return {24, board::kHeight * 27 / 100, board::kWidth - 48, 12}; }
Rect minTrackRect() {
  return {24, board::kHeight * 51 / 100, board::kWidth - 48, 12};
}
Rect autoRect() {
  return {24, board::kHeight * 5 / 8, board::kWidth - 48, board::kHeight / 7};
}
Rect calRect() {
  return {24, board::kHeight * 5 / 8 + board::kHeight / 7 + 10,
          board::kWidth - 48, board::kHeight / 7};
}

bool hit(int x, int y, const Rect& r) { return inBox(x, y, r.x, r.y, r.w, r.h); }

void drawButton(const Rect& r, const char* label, bool lit) {
  rect(r.x, r.y, r.w, r.h, lit ? rgb565(0, 130, 60) : rgb565(28, 30, 50));
  frame(r.x, r.y, r.w, r.h, lit ? rgb565(0, 255, 0) : rgb565(90, 92, 120));
  drawTextAt(font::small, r.x + (r.w - textW(font::small, label)) / 2,
             centredBaseline(font::small, r.y, r.h), label,
             lit ? rgb565(0, 255, 0) : rgb565(198, 205, 228));
}

// Drive the panel through its own command topic, exactly like a remote does,
// so the forced-level and LDR-follow rules stay in one place in main.cpp.
void sendSelf(const char* topic, const std::string& payload) {
  if (s_mqtt && !s_baseTopic.empty()) s_mqtt->publish(s_baseTopic + topic, payload);
}

int s_setLevel = 50;
int s_minLevel = 30;
int s_sentMinLevel = 30;
bool s_dragging = false;
bool s_draggingMin = false;

void setLevelFromX(int x) {
  const Rect t = trackRect();
  int level = static_cast<int>(lroundf((x - t.x) * 100.0f / static_cast<float>(t.w)));
  level = std::clamp(level, 1, 100);
  if (std::abs(level - s_setLevel) < 2) return;
  s_setLevel = level;
  char buf[24];
  snprintf(buf, sizeof buf, "{\"level\":%d}", level);
  sendSelf("brightness", buf);
}

void setMinimumFromX(int x) {
  const Rect t = minTrackRect();
  int level = static_cast<int>(lroundf((x - t.x) * 100.0f / static_cast<float>(t.w)));
  level = std::clamp(level, 1, 80);
  s_minLevel = level;
}

void commitMinimum() {
  if (s_minLevel == s_sentMinLevel) return;
  s_sentMinLevel = s_minLevel;
  char buf[40];
  snprintf(buf, sizeof buf, "{\"min_brightness\":%d}", s_minLevel);
  sendSelf("settings", buf);
}

void drawSlider(const Rect& t, int level, const char* label) {
  const int w = board::kWidth;
  char value[8];
  snprintf(value, sizeof value, "%d%%", level);
  drawTextAt(font::small, 24, t.y - 24, label, rgb565(150, 158, 186));
  drawTextAt(font::small, w - 24 - textW(font::small, value), t.y - 24, value,
             rgb565(198, 205, 228));

  rect(t.x, t.y, t.w, t.h, rgb565(28, 30, 50));
  const int knob = t.x + t.w * level / 100;
  rect(t.x, t.y, knob - t.x, t.h, rgb565(0, 150, 255));
  disc(knob, t.y + t.h / 2, 9, rgb565(198, 205, 228));
}

void drawSettingsPage() {
  fill(rgb565(10, 11, 24));
  drawTextAt(font::mid, 24, 18, "Settings", rgb565(198, 205, 228));
  drawButton(backRect(), "BACK", false);

  if (!s_dragging) s_setLevel = display::currentBrightness();
  drawSlider(trackRect(), s_setLevel, "Brightness");
  drawSlider(minTrackRect(), s_minLevel, "Min brightness");

  drawButton(autoRect(), "AUTO (LDR)", false);
  drawButton(calRect(), "CALIBRATE TOUCH", false);
}

void settingsTap(int x, int y) {
  if (hit(x, y, backRect())) {
    s_page = Page::panel;
    return;
  }
  const Rect t = trackRect();
  if (y >= t.y - 10 && y <= t.y + t.h + 10 && x >= t.x - 10 && x <= t.x + t.w + 10) {
    s_dragging = true;
    s_draggingMin = false;
    setLevelFromX(x);
    return;
  }
  const Rect mt = minTrackRect();
  if (y >= mt.y - 10 && y <= mt.y + mt.h + 10 &&
      x >= mt.x - 10 && x <= mt.x + mt.w + 10) {
    s_draggingMin = true;
    s_dragging = false;
    setMinimumFromX(x);
    return;
  }
  if (hit(x, y, autoRect())) {
    // -1 hands the backlight back to tele/ldr/lux.
    sendSelf("brightness", "{\"level\":-1}");
    return;
  }
  if (hit(x, y, calRect())) {
    s_page = Page::calibration;
    beginCalibration();
  }
}

void renderSettings() {
  for (int band = 0; band < board::kHeight; band += kBandH) {
    s_bandY0 = band;
    s_bandY1 = (band + kBandH < board::kHeight) ? band + kBandH : board::kHeight;
    drawSettingsPage();
    display::flush(s_bandY0, s_bandY1, s_fb);
  }
}

// Record one press and move on, or finish and fit.
void calibrationPress(uint16_t rawX, uint16_t rawY) {
  // The page is easy to brush; only a press near the target counts.
  const auto [sx, sy] = touchToScreen(rawX, rawY);
  const auto [tx, ty] = calTarget(s_calPoint);
  if (std::abs(sx - tx) > 60 || std::abs(sy - ty) > 60) return;

  s_calRaw[s_calPoint][0] = rawX;
  s_calRaw[s_calPoint][1] = rawY;
  ESP_LOGI(TAG, "cal point %d raw=(%u,%u)", s_calPoint + 1, rawX, rawY);
  s_calPoint++;

  if (s_calPoint < 4) {
    renderCal();
    return;
  }

  Corners scr{};
  for (int i = 0; i < 4; i++) scr[i] = calTarget(i);
  const auto fitted = fitAffine(s_calRaw, scr);
  s_calReturnAt = xTaskGetTickCount() + pdMS_TO_TICKS(1500);
  if (fitted && saveCal(*fitted)) {
    s_cal = *fitted;
    s_calState = CalState::done;
    ESP_LOGI(TAG, "touch calibration saved");
  } else {
    s_calState = CalState::failed;
    ESP_LOGE(TAG, "touch calibration rejected");
  }
  renderCal();
}

void render() {
  for (int band = 0; band < board::kHeight; band += kBandH) {
    s_bandY0 = band;
    s_bandY1 = (band + kBandH < board::kHeight) ? band + kBandH : board::kHeight;
    drawScene();
    display::flush(s_bandY0, s_bandY1, s_fb);
  }
}

void renderNightClock() {
  for (int band = 0; band < board::kHeight; band += kBandH) {
    s_bandY0 = band;
    s_bandY1 = (band + kBandH < board::kHeight) ? band + kBandH : board::kHeight;
    drawNightClock();
    display::flush(s_bandY0, s_bandY1, s_fb);
  }
}

// Smallest row an automatic share may hand out before everything is scaled.
constexpr int kMinRowH = 16;

// Fits row heights into `usable`; auto rows share the remainder.
void fitRows(std::vector<int>& heights, int usable) {
  int fixed = 0, autos = 0;
  for (int h : heights) {
    if (h > 0) fixed += h;
    else autos++;
  }
  const int spare = usable - fixed;
  if (autos > 0 && spare / autos >= kMinRowH) {
    for (int& h : heights)
      if (h <= 0) h = spare / autos;
    return;
  }
  if (autos == 0 && spare >= 0) return;  // fixed rows already fit
  // Too small even for the minimum: scaling beats a row under the footer.
  const int want = fixed + autos * kMinRowH;
  ESP_LOGW(TAG, "row heights scaled to fit %d px (config asks for %d)", usable, want);
  for (int& h : heights) {
    const int base = h > 0 ? h : kMinRowH;
    h = base * usable / (want > 0 ? want : 1);
    if (h < 1) h = 1;
  }
}

// Stacks the configured rows and splits each one into equal-width buttons.
void layout() {
  const int rows = static_cast<int>(s_cfg.rowHeights.size());
  s_rowFace.assign(s_cfg.rowHeights.size(), &font::big);
  const int top = kStatusH + kGap;
  const int bottom = board::kHeight - kGap - kFooterH;
  const int usable = bottom - top - (rows > 0 ? (rows - 1) * kGap : 0);
  std::vector<int> heights = s_cfg.rowHeights;
  fitRows(heights, usable);

  int y = top;
  for (int r = 0; r < rows; r++) {
    const int h = heights[r];
    std::vector<size_t> inRow;
    for (size_t i = 0; i < s_cfg.buttons.size(); i++)
      if (s_cfg.buttons[i].row == r) inRow.push_back(i);

    const int n = static_cast<int>(inRow.size());
    if (n > 0) {
      const int w = (board::kWidth - 2 * kGap - (n - 1) * kGap) / n;
      for (int k = 0; k < n; k++) {
        auto& b = s_cfg.buttons[inRow[k]];
        b.x = kGap + k * (w + kGap);
        b.y = y;
        b.w = w;
        b.h = h;
      }

      // Largest face that every label in the row fits.
      int avail = w;
      for (size_t idx : inRow) {
        const auto& b = s_cfg.buttons[idx];
        const bool compact = b.w < kCompactW;
        const int room = (b.isToggle() && !compact) ? b.w - 20 - textW(font::mid, "OFF")
                                                    : b.w - 12;
        if (room < avail) avail = room;
      }
      const font::Face* face = &font::big;
      for (size_t idx : inRow)
        if (textW(font::big, s_cfg.buttons[idx].label.c_str()) > avail) face = &font::mid;
      for (size_t idx : inRow)
        if (textW(*face, s_cfg.buttons[idx].label.c_str()) > avail) face = &font::small;
      s_rowFace[r] = face;
    }
    y += h + kGap;
  }
}

// Subscribe to every distinct state topic the config asks for.
void registerStateHandlers() {
  if (!s_mqtt) return;
  std::vector<std::string> done;
  for (const auto& b : s_cfg.buttons) {
    if (!b.hasState()) continue;
    bool already = false;
    for (const auto& topic : done)
      if (topic == b.stateTopic) { already = true; break; }
    if (already) continue;
    done.push_back(b.stateTopic);
    s_mqtt->registerHandler(b.stateTopic, std::regex(regexEscape(b.stateTopic)), onState, nullptr);
  }
  ESP_LOGI(TAG, "watching %u state topic(s)", static_cast<unsigned>(done.size()));
}

}  // namespace

void init(const cfg::UiConfig& config, MqttClient* mqtt,
          std::atomic<bool>* wifiUp, std::atomic<bool>* mqttUp, std::string tapTopic,
          std::string baseTopic) {
  s_tapTopic = std::move(tapTopic);
  s_baseTopic = std::move(baseTopic);
  s_cfg = config;
  s_mqtt = mqtt;
  s_wifiUp = wifiUp;
  s_mqttUp = mqttUp;
  if (s_cfg.title.empty()) s_cfg.title = "panel";

  loadCal();

  // BOOT is the only control that is not on the glass, so it starts calibration.
  gpio_config_t boot = {};
  boot.pin_bit_mask = 1ULL << board::kBootButton;
  boot.mode = GPIO_MODE_INPUT;
  boot.pull_up_en = GPIO_PULLUP_ENABLE;
  boot.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&boot);

  layout();
  for (const auto& b : s_cfg.buttons)
    ESP_LOGI(TAG, "button '%s' %s at %d,%d %dx%d -> %s", b.label.c_str(),
             b.isToggle() ? "toggle" : "momentary", b.x, b.y, b.w, b.h, b.topic.c_str());
  registerStateHandlers();
}

void setStateChangedHandler(void (*handler)()) {
  s_stateChanged = handler;
}

void setMinimumBrightness(int percent) {
  s_minLevel = std::clamp(percent, 1, 80);
  s_sentMinLevel = s_minLevel;
}

int minimumBrightness() {
  return s_minLevel;
}

bool keepBright() {
  for (const auto& label : s_cfg.keepBright)
    for (const auto& b : s_cfg.buttons)
      if (b.label == label && b.isOn) return true;
  return false;
}

bool inNightWindow() {
  const auto& nc = s_cfg.nightClock;
  if (!nc.enabled || nc.startMin < 0 || nc.endMin < 0) return false;
  const time_t now = time(nullptr);
  if (now <= kClockValidAfter) return false;
  struct tm stamp {};
  localtime_r(&now, &stamp);
  const int minute = stamp.tm_hour * 60 + stamp.tm_min;
  if (nc.startMin <= nc.endMin)
    return minute >= nc.startMin && minute < nc.endMin;
  return minute >= nc.startMin || minute < nc.endMin;  // crosses midnight
}

bool nightModeActive() {
  if (s_nightForced.load()) return true;
  if (!s_cfg.nightClock.enabled) return false;
  if (keepBright()) return false;
  return inNightWindow();
}

bool nightClockActive() { return s_nightClock.load(); }
bool nightForced() { return s_nightForced.load(); }
int nightClockBrightness() { return std::clamp(s_cfg.nightClock.brightness, 1, 20); }

void setNightForced(bool force) {
  s_nightForced.store(force);
  s_nightClock.store(force);
  s_stateDirty.store(true);
  if (s_stateChanged) s_stateChanged();
}

void run() {
  s_fb = static_cast<uint16_t*>(heap_caps_malloc(kBandPixels * sizeof(uint16_t), MALLOC_CAP_DMA));
  if (!s_fb) {
    ESP_LOGE(TAG, "band buffer alloc failed (%d bytes)", kBandPixels * static_cast<int>(sizeof(uint16_t)));
    return;
  }

  bool dirty = true;  // render once at startup
  TickType_t pressStart = 0;
  bool longDone = true;
  bool wasPressed = false;
  bool tapDone = false;      // the current press has already been accepted
  uint32_t pressSamples = 0;
  uint32_t pressMaxMove = 0;
  int pressX = 0, pressY = 0;
  bool wasBoot = false;
  bool wasWifi = false, wasMqtt = false;
  long lastMinute = -1;  // footer clock, -1 = not synced yet
  bool wokenByTouch = false;
  bool wasNightActive = false;
  bool touchArmed = false;
  const TickType_t touchArmAt = xTaskGetTickCount() + kTouchBootGuard;
  TickType_t lastActivity = xTaskGetTickCount();
  const TickType_t pollTicks = pdMS_TO_TICKS(static_cast<uint32_t>(s_cfg.pollSeconds) * 1000);

  while (true) {
    const auto touch = display::readTouch();
    const bool rawPressed = touch.has_value();
    if (!touchArmed && !rawPressed && xTaskGetTickCount() >= touchArmAt) {
      touchArmed = true;
    }
    const bool pressed = touchArmed && rawPressed;
    const uint16_t rawX = touch ? touch->x : 0;
    const uint16_t rawY = touch ? touch->y : 0;
    const uint16_t strength = touch ? touch->pressure : 0;

    const auto [x, y] = touchToScreen(rawX, rawY);
    const bool nightActive = nightModeActive();
    if (pressed) lastActivity = xTaskGetTickCount();

    // BOOT still calibrates from anywhere, and leaves calibration.
    const bool bootDown = gpio_get_level(board::kBootButton) == 0;
    if (bootDown && !wasBoot) {
      if (s_nightClock.load()) {
        s_nightClock.store(false);
        wokenByTouch = true;
        dirty = true;
        if (s_stateChanged) s_stateChanged();
      }
      if (s_page == Page::calibration) {
        s_page = Page::panel;
        s_calState = CalState::off;
      } else {
        beginCalibration();
      }
      dirty = true;
    }
    wasBoot = bootDown;

    const bool topBarHit = y < kStatusH && x < s_statusTapMaxX;

    if (pressed && !wasPressed) {
      pressStart = xTaskGetTickCount();
      longDone = false;
      tapDone = false;
      pressX = x;
      pressY = y;
      pressSamples = 0;
      pressMaxMove = 0;
      if (s_nightClock.load()) {
        // Any press wakes the menu. Consume this first press so it does not
        // also actuate the button that happened to be under the finger.
        s_nightClock.store(false);
        s_page = Page::panel;
        s_dragging = false;
        s_draggingMin = false;
        wokenByTouch = true;
        tapDone = true;
        dirty = true;
        if (s_stateChanged) s_stateChanged();
      }
      // Do not repaint on press-down: a full scene is ~140 ms, and starting
      // it before the debounce made the loop miss short taps entirely
      // (the release arrived while it was drawing, so the tap was rejected).
      // The accepted tap paints the flash/state immediately after publishing.
    }
    if (pressed && !tapDone && s_page == Page::panel) {
      pressSamples++;
    }
    // The CST816D on the office panel occasionally reports a one-frame touch;
    // that was enough to toggle the desk lamp and the blinds with no finger on
    // the screen. A tap is only accepted once the touch has stayed down for
    // kTapDebounce (a real tap is far longer than that).
    if (pressed && !tapDone && (xTaskGetTickCount() - pressStart) >= kTapDebounce) {
      tapDone = true;
      s_tapsAccepted++;
      s_lastPressMove = pressMaxMove;
      s_lastPressSamples = pressSamples;
      if (s_page == Page::calibration) {
        if (s_calState == CalState::active) {
          calibrationPress(rawX, rawY);
        } else if (s_calState == CalState::failed) {
          s_calState = CalState::off;  // nothing saved; the page reopens fresh
          beginCalibration();
        }
      } else if (s_page == Page::settings) {
        settingsTap(x, y);
      } else if (topBarHit) {
        s_page = Page::settings;
        s_setLevel = display::currentBrightness();
      } else {
        ESP_LOGI(TAG, "tap raw=(%u,%u) -> screen=(%d,%d) s=%u", rawX, rawY, x, y,
                 static_cast<unsigned>(strength));
        const int pressMs = static_cast<int>((xTaskGetTickCount() - pressStart) * portTICK_PERIOD_MS);
        handleTap(x, y, pressMs);
      }
    }
    // The press ended before it was accepted: record it, so a phantom touch
    // that is too short to act on is still visible after the fact.
    if (!pressed && wasPressed && !tapDone && s_page == Page::panel &&
        s_mqtt && !s_tapTopic.empty()) {
      JsonWrapper mark;
      mark.AddItem("ev", std::string("reject"));
      mark.AddItem("x", pressX);
      mark.AddItem("y", pressY);
      mark.AddItem("ms", static_cast<int>((xTaskGetTickCount() - pressStart) * portTICK_PERIOD_MS));
      s_tapsRejected++;
      s_lastPressMove = pressMaxMove;
      s_lastPressSamples = pressSamples;
      s_mqtt->publish(s_tapTopic, mark.ToString());
    }
    if (pressed && s_dragging && s_page == Page::settings) {
      setLevelFromX(x);
      dirty = true;
    }
    if (pressed && s_draggingMin && s_page == Page::settings) {
      setMinimumFromX(x);
      dirty = true;
    }
    if (!pressed) {
      if (s_draggingMin) commitMinimum();
      s_dragging = false;
      s_draggingMin = false;
    }

    // A finished calibration leaves by itself, so the page needs no exit.
    if (s_page == Page::calibration && s_calState != CalState::active &&
        s_calReturnAt != 0 &&
        static_cast<int32_t>(xTaskGetTickCount() - s_calReturnAt) >= 0) {
      s_calReturnAt = 0;
      s_calState = CalState::off;
      s_page = Page::panel;
      dirty = true;
    }

    // Holding the status bar also opens settings; holding a page leaves it.
    if (pressed && !longDone && (xTaskGetTickCount() - pressStart) > pdMS_TO_TICKS(900)) {
      longDone = true;
      if (s_page == Page::panel && y < kStatusH) {
        s_page = Page::settings;
      } else if (s_page != Page::panel) {
        s_page = Page::panel;
        s_calState = CalState::off;
      }
      dirty = true;
    }
    wasPressed = pressed;

    // Night clock: idle at night -> clock; a touch wakes the menu for the
    // configured window; when night mode is off the clock leaves immediately.
    if (nightActive) {
      if (!wasNightActive) wokenByTouch = false;
      if (pressed && !s_nightClock.load()) wokenByTouch = true;
      if (s_nightClock.load()) {
        if (s_page == Page::calibration) {
          s_nightClock.store(false);
          wokenByTouch = true;
          dirty = true;
          if (s_stateChanged) s_stateChanged();
        }
      } else if (s_page != Page::calibration && !pressed) {
        const int limitSec = wokenByTouch ? s_cfg.nightClock.wakeTimeoutSec
                                          : s_cfg.nightClock.idleGraceSec;
        if ((xTaskGetTickCount() - lastActivity) >= pdMS_TO_TICKS(static_cast<uint32_t>(limitSec) * 1000)) {
          s_nightClock.store(true);
          s_page = Page::panel;
          s_dragging = false;
          s_draggingMin = false;
          dirty = true;
          if (s_stateChanged) s_stateChanged();
        }
      }
    } else if (s_nightClock.load()) {
      s_nightClock.store(false);
      s_page = Page::panel;
      dirty = true;
      if (s_stateChanged) s_stateChanged();
    }
    wasNightActive = nightActive;

    // Clear a momentary button's highlight once it has been shown long enough.
    if (s_flashIdx >= 0 && static_cast<int32_t>(xTaskGetTickCount() - s_flashUntil) >= 0) {
      s_flashIdx = -1;
      dirty = true;
    }

    // Only touch the LED + screen when the network state changes.
    const bool wUp = s_wifiUp && s_wifiUp->load();
    const bool mUp = s_mqttUp && s_mqttUp->load();
    const bool mqttJustUp = mUp && !wasMqtt;
    if (wUp != wasWifi || mUp != wasMqtt) {
      wasWifi = wUp;
      wasMqtt = mUp;
      if (wUp && mUp) display::setLed(0, 255, 0);
      else if (wUp) display::setLed(255, 165, 0);
      else display::setLed(255, 0, 0);
      dirty = true;
    }

    // Re-send queries on connect and every poll_s, to repair missed state.
    if (mqttJustUp) s_queryNow = true;
    const bool pollDue = pollTicks > 0 && (xTaskGetTickCount() - s_lastQuery) >= pollTicks;
    if (s_queryNow || pollDue) {
      if (s_mqtt && mUp) {
        s_queryNow = false;
        s_lastQuery = xTaskGetTickCount();
        for (const auto& b : s_cfg.buttons)
          if (!b.queryTopic.empty()) s_mqtt->publish(b.queryTopic, b.queryPayload);
      }
    }

    // Repaint on the minute, and once when SNTP first lands.
    const time_t now = time(nullptr);
    const long minute = now > kClockValidAfter ? static_cast<long>(now / 60) : -1;
    if (minute != lastMinute) {
      lastMinute = minute;
      dirty = true;
    }

    if (s_stateDirty.exchange(false)) dirty = true;

    // No periodic redraw: only when something changed.
    if (dirty) {
      const int64_t renderStartUs = esp_timer_get_time();
      if (s_nightClock.load()) {
        renderNightClock();
      } else if (s_page == Page::settings) {
        renderSettings();
      } else if (s_page == Page::calibration) {
        renderCal();
      } else {
        render();
      }
      s_lastRenderMs = static_cast<uint32_t>((esp_timer_get_time() - renderStartUs) / 1000);
      s_renderCount++;
      dirty = false;
    }

    vTaskDelay(kFrameMs);
  }
}

// Reads back the fitted map; NVS holds the only other copy.
bool calibration(TouchMap& out) {
  if (!s_cal.valid) return false;
  out = {s_cal.a, s_cal.b, s_cal.c, s_cal.d, s_cal.e, s_cal.f};
  return true;
}

int lastRenderMs() { return static_cast<int>(s_lastRenderMs); }
int renderCount() { return static_cast<int>(s_renderCount); }
int tapsAccepted() { return static_cast<int>(s_tapsAccepted); }
int tapsRejected() { return static_cast<int>(s_tapsRejected); }
int lastPressMove() { return static_cast<int>(s_lastPressMove); }
int lastPressSamples() { return static_cast<int>(s_lastPressSamples); }

}  // namespace ui
