// Bedside control panel: UI from JSON, credentials and config in NVS.

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <regex>
#include <string>

#include "Board.h"
#include "Config.h"
#include "Display.h"
#include "JsonWrapper.h"
#include "LightSensor.h"
#include "MqttClient.h"
#include "NvsStorageManager.h"
#include "Ota.h"
#include "PanelWebServer.h"
#include "Settings.h"
#include "Ui.h"
#include "WifiManager.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_ota_ops.h"
#include "esp_smartconfig.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mqtt_client.h"
#include "network_provisioning/manager.h"
#include "nvs.h"
#include "sdkconfig.h"

namespace {

const char* TAG = "bedroom";

std::atomic<bool> s_wifiUp{false};
std::atomic<bool> s_mqttUp{false};

// Set once the station has an address; the OTA rollback check waits on it.
SemaphoreHandle_t s_got_ip = nullptr;

void startClock();  // defined below, but the first IP starts it

// SNTP starts on the first IP: during ESP-Touch the netif is absent and it stalls.
void onIpEvent(void*, esp_event_base_t base, int32_t id, void*) {
  static bool clockStarted = false;
  if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    s_wifiUp = true;
    if (s_got_ip) xSemaphoreGive(s_got_ip);
    if (!clockStarted) {
      clockStarted = true;
      startClock();
    }
  }
  if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) s_wifiUp = false;
}


// MQTT state for the status bar; mqttwrapper exposes none.
void mqttMonitorTask(void* arg) {
  auto* mqtt = static_cast<MqttClient*>(arg);
  while (true) {
    mqtt->wait_for_connection();
    s_mqttUp = true;
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// --- OTA rollback verification ---------------------------------------------
// PENDING_VERIFY is only confirmed once the panel has an IP.
constexpr int kOtaVerifyTimeoutMs = 120000;

void otaVerifyTask(void*) {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(running, &state) == ESP_OK &&
      state == ESP_OTA_IMG_PENDING_VERIFY) {
    ESP_LOGW(TAG, "OTA: image on %s pending verify; waiting up to %ds for an IP",
             running->label, kOtaVerifyTimeoutMs / 1000);
    if (xSemaphoreTake(s_got_ip, pdMS_TO_TICKS(kOtaVerifyTimeoutMs)) == pdTRUE) {
      esp_ota_mark_app_valid_cancel_rollback();
      ESP_LOGI(TAG, "OTA: connectivity confirmed, image on %s marked valid", running->label);
    } else {
      ESP_LOGE(TAG, "OTA: no IP within timeout; rolling back to the previous image");
      esp_ota_mark_app_invalid_rollback_and_reboot();  // reboots on success
      ESP_LOGE(TAG, "OTA: rollback not possible; keeping the current image");
      esp_ota_mark_app_valid_cancel_rollback();
    }
  }
  vTaskDelete(nullptr);
}

// --- Wall clock -------------------------------------------------------------
// POSIX TZ: AEST/AEDT, NSW rules; the image carries no tzdata.
constexpr char kTimeZone[] = "AEST-10AEDT,M10.1.0,M4.1.0/3";

void onTimeSynced(struct timeval*) {
  const time_t now = time(nullptr);
  struct tm tm {};
  localtime_r(&now, &tm);
  char buf[32];
  strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tm);
  ESP_LOGI(TAG, "SNTP: clock set to %s (%s)", buf, kTimeZone);
}

void startClock() {
  setenv("TZ", kTimeZone, 1);
  tzset();
  esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
  cfg.sync_cb = onTimeSynced;
  const esp_err_t err = esp_netif_sntp_init(&cfg);
  if (err != ESP_OK) ESP_LOGW(TAG, "SNTP: init failed: %s", esp_err_to_name(err));
}

// --- Hostname hygiene -------------------------------------------------------
// 32 chars max: esp_netif_set_hostname aborts, and DHCP needs 2x the name.
constexpr size_t kMaxHostname = 32;

std::string clampedHostname(std::string name) {
  if (name.size() > kMaxHostname) {
    ESP_LOGW(TAG, "name '%s' is %u chars; clamping to %u", name.c_str(),
             static_cast<unsigned>(name.size()), static_cast<unsigned>(kMaxHostname));
    name.resize(kMaxHostname);
  }
  return name;
}

// Shared handles, set in app_main before anything registers a handler.
Settings* g_settings = nullptr;
NvsStorageManager* g_nvs = nullptr;
MqttClient* g_mqtt = nullptr;

void applyAutoBrightness();

// cmnd/<name>/settings — apply + persist a partial settings JSON blob.
esp_err_t handleSettings(MqttClient*, const std::string&, const JsonWrapper& doc, void* ctx) {
  auto* settings = static_cast<Settings*>(ctx);
  settings->loadFromJson(doc);
  // Persisted before the restart, so a failed rename is recoverable.
  settings->sensorName = clampedHostname(settings->sensorName);
  settings->save();
  settings->log();
  // Applied now, so the change is visible while the sender is still looking.
  applyAutoBrightness();
  return ESP_OK;
}

int s_appliedBrightness = -1;
int s_forcedLevel = -1;  // cmnd/<name>/brightness, -1 = follow the night window
std::string s_lastSource;
time_t s_nightUntil = 0;  // cmnd/<name>/night: night until this instant

// The next time night_to comes round, so "night for the rest of the day" ends
// when the window would have ended anyway.
time_t nextNightEnd() {
    const time_t now = time(nullptr);
    if (now < 1600000000 || !g_settings) return now + 12 * 3600;
    struct tm t {};
    localtime_r(&now, &t);
    int delta = g_settings->nightTo - (t.tm_hour * 60 + t.tm_min);
    if (delta <= 0) delta += 24 * 60;
    return now + delta * 60;
}

// Minutes after midnight, or -1 until SNTP has set the clock.
int minuteOfDay() {
    const time_t now = time(nullptr);
    if (now < 1600000000) return -1;
    struct tm t {};
    localtime_r(&now, &t);
    return t.tm_hour * 60 + t.tm_min;
}

bool inNightWindow(const Settings& s) {
    const int m = minuteOfDay();
    if (m < 0 || s.nightFrom == s.nightTo) return false;
    return s.nightFrom < s.nightTo ? (m >= s.nightFrom && m < s.nightTo)
                                   : (m >= s.nightFrom || m < s.nightTo);
}

// One place that decides the backlight: a forced level, a switch from the
// config's keep_bright list, the night window, a pinned ceiling, or the light
// sensor, in that order.
void applyAutoBrightness() {
    if (!g_settings) return;
    const Settings& s = *g_settings;
    int want = 0;
    std::string source;
    if (s_forcedLevel >= 0) {
        want = s_forcedLevel;
        source = "forced";
    } else if (ui::keepBright()) {
        want = s.brightCeil;
        source = "keep_bright";
    } else if (s_nightUntil > time(nullptr) || inNightWindow(s)) {
        want = std::clamp(s.nightLevel, 1, 100);
        source = "night";
    } else if (!s.autoDim) {
        want = s.brightCeil;
        source = "ceil";
    } else {
        want = lightsensor::brightnessFor(s.brightFloor, s.brightCeil);
        source = "auto";
        // The sensor wanders a percent or two even with the room unchanged.
        if (s_lastSource == "auto" && abs(want - s_appliedBrightness) < 3) return;
    }
    if (want == s_appliedBrightness && source == s_lastSource) return;
    s_appliedBrightness = want;
    s_lastSource = source;
    display::setBrightness(want);
    if (g_mqtt) {
        JsonWrapper doc;
        doc.AddItem("level", want);
        doc.AddItem("source", source);
        g_mqtt->publish("stat/" + g_settings->sensorName + "/bright", doc.ToString());
    }
}

void brightnessTask(void*) {
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(30000));
        applyAutoBrightness();
    }
}

// cmnd/<name>/night {"on": true} holds the night level until the window would
// next have ended; {"on": false} drops it early.
esp_err_t handleNight(MqttClient*, const std::string&, const JsonWrapper& doc, void*) {
    bool on = false;
    doc.GetField("on", on);
    s_nightUntil = on ? nextNightEnd() : 0;
    applyAutoBrightness();
    return ESP_OK;
}

// cmnd/<name>/brightness {"level": 0-100} forces a level until {"level": -1},
// which hands the glass back to the night window and the light sensor.
esp_err_t handleBrightness(MqttClient*, const std::string&, const JsonWrapper& doc, void*) {
    int level = -1;
    doc.GetField("level", level);
    s_forcedLevel = std::clamp(level, -1, 100);
    applyAutoBrightness();
    return ESP_OK;
}

// cmnd/<name>/ota {"url": ...}: pull an image; rollback still applies.
esp_err_t publishOtaProgress(MqttClient* mqtt, Settings* settings, int percent) {
  if (!mqtt || !settings) return ESP_OK;
  JsonWrapper doc;
  doc.AddItem("progress", percent);
  mqtt->publish("stat/" + settings->sensorName + "/OTA", doc.ToString());
  return ESP_OK;
}

// cmnd/<name>/cam {"on":1,"seconds":30}: aim the camera. Diagnostic only.
esp_err_t handleCam(MqttClient*, const std::string&, const JsonWrapper& doc, void*) {
  bool on = true;
  int seconds = 30;
  doc.GetField("on", on);
  doc.GetField("seconds", seconds);
  lightsensor::setPreview(on, seconds > 0 ? static_cast<uint32_t>(seconds) : 30);
  ESP_LOGI(TAG, "camera preview %s for %ds", on ? "on" : "off", seconds);
  return ESP_OK;
}

esp_err_t handleOta(MqttClient* mqtt, const std::string&, const JsonWrapper& doc, void*) {
  std::string url;
  doc.GetField("url", url);
  if (url.empty()) {
    JsonWrapper ack;
    ack.AddItem("ok", false);
    ack.AddItem("err", "missing url");
    if (mqtt && g_settings) mqtt->publish("stat/" + g_settings->sensorName + "/OTA", ack.ToString());
    return ESP_OK;
  }
  ESP_LOGW(TAG, "OTA requested from %s", url.c_str());
  JsonWrapper ack;
  ack.AddItem("ok", true);
  ack.AddItem("url", url);
  if (mqtt && g_settings) mqtt->publish("stat/" + g_settings->sensorName + "/OTA", ack.ToString());

  // Heap: the updater task outlives this handler and reboots.
  auto* updater = new OTAUpdater(url, [mqtt](int percent) {
    publishOtaProgress(mqtt, g_settings, percent);
  });
  updater->start();
  return ESP_OK;
}

// --- UI config: behaviour as data -------------------------------------------
// JSON in NVS under "uicfg", falling back to the embedded default.

constexpr char kUiConfigKey[] = "uicfg";


// Restart after the ack: a clean boot is the only way to drop old subscriptions.
void restartTask(void*) {
  vTaskDelay(pdMS_TO_TICKS(1000));
  esp_restart();
}

void publishConfigAck(bool ok, const std::string& detail) {
  if (!g_mqtt || !g_settings) return;
  JsonWrapper ack;
  ack.AddItem("ok", ok);
  if (ok) ack.AddItem("restarting", true);
  else ack.AddItem("err", detail);
  g_mqtt->publish("stat/" + g_settings->sensorName + "/CONFIG", ack.ToString());
}

// cmnd/<name>/config: validate, persist, ack, restart. {"reset":true} drops it.
esp_err_t handleUiConfig(MqttClient*, const std::string&, const JsonWrapper& doc, void*) {
  bool reset = false;
  doc.GetField("reset", reset);
  if (reset) {
    if (g_nvs) g_nvs->clear(kUiConfigKey);
    ESP_LOGW(TAG, "UI config cleared; restarting into the built-in default");
    publishConfigAck(true, "");
    xTaskCreate(restartTask, "cfg_rst", 2048, nullptr, 2, nullptr);
    return ESP_OK;
  }

  const std::string raw = doc.ToString();
  cfg::UiConfig parsed;
  std::string err;
  if (!cfg::parse(raw, parsed, err)) {
    ESP_LOGE(TAG, "UI config rejected: %s", err.c_str());
    publishConfigAck(false, err);
    return ESP_OK;
  }
  if (!g_nvs || !g_nvs->store(kUiConfigKey, raw)) {
    ESP_LOGE(TAG, "UI config rejected: NVS write failed");
    publishConfigAck(false, "nvs write failed");
    return ESP_OK;
  }

  ESP_LOGI(TAG, "UI config stored (%u rows, %u buttons); restarting to apply",
           (unsigned)parsed.rowHeights.size(), (unsigned)parsed.buttons.size());
  publishConfigAck(true, "");
  xTaskCreate(restartTask, "cfg_rst", 2048, nullptr, 2, nullptr);
  return ESP_OK;
}

// NVS copy if valid, else the embedded default; a bad copy is only logged.
cfg::UiConfig loadUiConfig(NvsStorageManager& nvs, const std::string& fallbackTitle) {
  cfg::UiConfig parsed;
  std::string err, raw;
  bool haveStored = nvs.retrieve(kUiConfigKey, raw) && !raw.empty();

  if (haveStored && cfg::parse(raw, parsed, err)) {
    ESP_LOGI(TAG, "UI config from NVS (%u buttons)", (unsigned)parsed.buttons.size());
  } else {
    if (haveStored) ESP_LOGW(TAG, "stored UI config rejected (%s); using the firmware default", err.c_str());
    if (cfg::parse(cfg::defaultJson(), parsed, err))
      ESP_LOGI(TAG, "UI config from firmware default (%u buttons)", (unsigned)parsed.buttons.size());
    else
      ESP_LOGE(TAG, "firmware default config is invalid: %s", err.c_str());
  }

  if (parsed.title.empty()) parsed.title = fallbackTitle;
  return parsed;
}

// The whole publish surface in one line, for /healthz.
std::string describeConfig(const cfg::UiConfig& config) {
  std::string out;
  for (const auto& b : config.buttons) {
    if (!out.empty()) out += ", ";
    out += b.label + "->" + b.topic;
  }
  return out;
}

// Provisioned but no IP: wipe and re-provision, after 30 minutes.
void wifiWatchdogTask(void* arg) {
  auto* wifi = static_cast<WiFiManager*>(arg);
  constexpr int kMinutes = 30;
  bool everUp = false;
  for (int i = 0; i < kMinutes * 2; i++) {  // sample every 30 s
    vTaskDelay(pdMS_TO_TICKS(30000));
    if (s_wifiUp.load()) {
      everUp = true;
      break;
    }
  }
  if (!everUp) {
    bool provisioned = false;
    network_prov_mgr_is_wifi_provisioned(&provisioned);
    if (provisioned) {
      ESP_LOGW(TAG, "no IP %d min after boot; clearing stale Wi-Fi credentials for re-provisioning", kMinutes);
      wifi->clear();  // resets the provisioning record and restarts
    }
  }
  vTaskDelete(nullptr);
}

  // Taken before WiFiManager's ESP-Touch fallback can clear the record.
wifi_config_t g_creds = {};
std::atomic<bool> g_haveCreds{false};

// nvs.net80211: a length header then raw bytes (36 = SSID, 65 = password).
bool readNvsBlob(nvs_handle_t handle, const char* key, uint8_t* out, size_t cap) {
  size_t len = 0;
  if (nvs_get_blob(handle, key, nullptr, &len) != ESP_OK) return false;
  if (len < 5 || len > cap) return false;
  return nvs_get_blob(handle, key, out, &len) == ESP_OK;
}

bool loadStoredWifiCreds(wifi_config_t& cfg) {
  nvs_handle_t handle;
  if (nvs_open("nvs.net80211", NVS_READONLY, &handle) != ESP_OK) return false;
  uint8_t ssid[68] = {};
  uint8_t pswd[68] = {};
  const bool haveSsid = readNvsBlob(handle, "sta.ssid", ssid, sizeof ssid);
  const bool havePswd = readNvsBlob(handle, "sta.pswd", pswd, sizeof pswd);
  nvs_close(handle);
  if (!haveSsid) return false;

  uint32_t ssidLen = 0;
  memcpy(&ssidLen, ssid, sizeof ssidLen);  // 36-byte blob: u32 length + 32-byte SSID
  if (ssidLen == 0 || ssidLen > 32) return false;
  // 65-byte blob holding a NUL-terminated password (no length prefix).
  const size_t pswdLen = havePswd ? strnlen(reinterpret_cast<char*>(pswd), 64) : 0;

  memset(&cfg, 0, sizeof cfg);
  memcpy(cfg.sta.ssid, ssid + sizeof ssidLen, ssidLen);
  if (pswdLen) memcpy(cfg.sta.password, pswd, pswdLen);
  cfg.sta.threshold.authmode = pswdLen ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
  return cfg.sta.ssid[0] != '\0';
}

// Serial provisioning: SSID then password on the console; overwrites a stored pair.
void serialProvisionTask(void*) {
  char line[2][96] = {};
  ESP_LOGW(TAG, "unprovisioned: send <ssid> then <password> here, or use ESP-Touch");
  for (int i = 0; i < 2;) {
    if (!fgets(line[i], sizeof line[i], stdin)) {
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    size_t n = strlen(line[i]);
    while (n > 0 && (line[i][n - 1] == '\n' || line[i][n - 1] == '\r')) line[i][--n] = '\0';
    if (n == 0) continue;
    ESP_LOGI(TAG, "serial provisioning: %s", i == 0 ? line[0] : "(password)");
    i++;
  }

  wifi_config_t cfg = {};
  strncpy(reinterpret_cast<char*>(cfg.sta.ssid), line[0], sizeof cfg.sta.ssid - 1);
  strncpy(reinterpret_cast<char*>(cfg.sta.password), line[1], sizeof cfg.sta.password - 1);
  cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

  // set_config is refused while associating; from WIFI_STATE__INIT it is accepted,
  // and the netif and handlers survive a stop/start.
  g_haveCreds.store(false);
  esp_err_t err = ESP_ERR_WIFI_STATE;
  for (int i = 0; i < 3 && err != ESP_OK; i++) {
    esp_wifi_disconnect();
    esp_wifi_stop();
    vTaskDelay(pdMS_TO_TICKS(300));
    err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
  }
  g_creds = cfg;
  g_haveCreds.store(true);  // the loop resumes, now on the new pair
  esp_wifi_start();
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "serial provisioning: joining '%s'", line[0]);
    esp_wifi_connect();
  } else {
    ESP_LOGE(TAG, "serial provisioning: set_config failed (%s)", esp_err_to_name(err));
  }
  vTaskDelete(nullptr);
}

// wifimanager keys "provisioned" on a record ESP-Touch never writes, so restore
// the credentials captured at boot instead of waiting for an IP.
void wifiBootstrapTask(void*) {
  ESP_LOGI(TAG, "stored SSID: %s", g_haveCreds.load() ? reinterpret_cast<char*>(g_creds.sta.ssid) : "(none)");

  bool applied = false;
  bool stopped = false;
  int attempts = 0;
  while (true) {
    if (s_wifiUp.load()) {
      if (!stopped) {
        stopped = true;
        if (esp_smartconfig_stop() == ESP_OK) ESP_LOGI(TAG, "SmartConfig stopped; link is up");
      }
      vTaskDelay(pdMS_TO_TICKS(5000));
      continue;
    }
    if (!g_haveCreds.load()) {  // genuinely unprovisioned: let ESP-Touch run
      vTaskDelay(pdMS_TO_TICKS(5000));
      continue;
    }

    if (!applied) {
      // Stop ESP-Touch and re-apply the credentials captured at boot.
      esp_smartconfig_stop();  // errors until smartConfigTask has started it
      applied = esp_wifi_set_config(WIFI_IF_STA, &g_creds) == ESP_OK;
      if (applied)
        ESP_LOGI(TAG, "restored stored credentials for '%s'", reinterpret_cast<char*>(g_creds.sta.ssid));
    }

    // Connecting while associated restarts DHCP and the board never gets an IP.
    wifi_ap_record_t ap = {};
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
      if (attempts++ % 5 == 0) ESP_LOGI(TAG, "no IP; reconnecting to '%s'", reinterpret_cast<char*>(g_creds.sta.ssid));
      esp_wifi_connect();
    }
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}

}  // namespace

extern "C" void app_main(void) {
  display::init();  // dark until the settings say otherwise
  display::setBrightness(20);

  static NvsStorageManager nvs;  // constructing this initialises NVS flash
  static Settings settings(nvs);
  // Until the first sample lands (or forever with auto_dim off) this is it.
  if (settings.brightCeil < 1) settings.brightCeil = CONFIG_PANEL_BRIGHTNESS;
  display::setBrightness(settings.brightCeil);
  // Clamp: the name is also the hostname and the MQTT client id.
  settings.sensorName = clampedHostname(settings.sensorName);
  settings.log();

  // Read before WiFiManager starts, which clears the record.
  g_haveCreds.store(loadStoredWifiCreds(g_creds));

  // WiFiManager applies the same record unchecked, and so does /set_hostname.
  {
    std::string stored;
    if (nvs.retrieve("hostname", stored) && stored.size() > kMaxHostname) {
      ESP_LOGW(TAG, "stored hostname is %u chars; rewriting it as '%s'",
               static_cast<unsigned>(stored.size()), settings.sensorName.c_str());
      nvs.store("hostname", settings.sensorName);
    }
  }

  s_got_ip = xSemaphoreCreateBinary();

  // Wi-Fi: ESP-Touch v2 on first boot, else reconnect (wifimanager).
  static WiFiManager wifi(nvs, onIpEvent, nullptr);
  xTaskCreate(serialProvisionTask, "serial_prov", 3072, nullptr, 3, nullptr);
  std::string host = settings.sensorName;
  wifi.configSetHostName(host);
  // Mains powered: modem sleep would add a beacon of latency to every press.
  esp_wifi_set_ps(WIFI_PS_NONE);

  // An empty stored broker looks healthy and stays silent; fall back to the build.
  if (settings.mqttServer.empty() && *PANEL_MQTT_SERVER != '\0') {
    settings.mqttServer = PANEL_MQTT_SERVER;
    ESP_LOGW(TAG, "mqtt_server empty in NVS; using compiled default '%s'",
             settings.mqttServer.c_str());
  }
  static std::string uri = "mqtt://" + settings.mqttServer + ":" + std::to_string(settings.mqttPort);
  static esp_mqtt_client_config_t mcfg = {};
  mcfg.broker.address.uri = uri.c_str();
  mcfg.credentials.client_id = settings.sensorName.c_str();
  if (!settings.mqttUser.empty()) {
    mcfg.credentials.username = settings.mqttUser.c_str();
    mcfg.credentials.authentication.password = settings.mqttPass.c_str();
  }
  mcfg.session.keepalive = 30;
  // The config is one 1.1 KB blob, so esp-mqtt's 1024-byte default would drop it.
  mcfg.buffer.size = 4096;
  static MqttClient mqtt(mcfg, settings.sensorName);
  g_settings = &settings;
  g_nvs = &nvs;
  g_mqtt = &mqtt;

  const std::string base = "cmnd/" + settings.sensorName + "/";
  mqtt.registerHandler(base + "settings", std::regex(base + "settings"), handleSettings, &settings);
  mqtt.registerHandler(base + "config", std::regex(base + "config"), handleUiConfig, nullptr);
  mqtt.registerHandler(base + "ota", std::regex(base + "ota"), handleOta, nullptr);
  mqtt.registerHandler(base + "cam", std::regex(base + "cam"), handleCam, nullptr);
  mqtt.registerHandler(base + "brightness", std::regex(base + "brightness"),
                       handleBrightness, nullptr);
  mqtt.registerHandler(base + "night", std::regex(base + "night"), handleNight, nullptr);
  // One publish for the whole house: every panel listens here as well as on its
  // own name.
  mqtt.registerHandler("cmnd/panels/night", std::regex("cmnd/panels/night"),
                       handleNight, nullptr);
  mqtt.start();

  xTaskCreate(mqttMonitorTask, "mqtt_mon", 4096, &mqtt, 5, nullptr);
  xTaskCreate(wifiWatchdogTask, "wifi_wd", 4096, &wifi, 3, nullptr);
  xTaskCreate(wifiBootstrapTask, "wifi_boot", 4096, nullptr, 3, nullptr);

  // Shared mianesp routes plus /firmware.
  const cfg::UiConfig uiCfg = loadUiConfig(nvs, settings.sensorName);
  static WifiWebContext webctx(&wifi);
  static PanelWebServer web(&webctx, settings.mqttServer, settings.sensorName,
                            describeConfig(uiCfg), &s_wifiUp, &s_mqttUp);
  if (web.start() != ESP_OK) ESP_LOGE(TAG, "web server failed to start");
  ESP_LOGI(TAG, "OTA ready at http://<ip>/firmware (heap free %u)",
           static_cast<unsigned>(esp_get_free_heap_size()));
  xTaskCreate(otaVerifyTask, "ota_verify", 4096, nullptr, 4, nullptr);

  ui::setStateChangedHandler(applyAutoBrightness);
  ui::init(uiCfg, &mqtt, &s_wifiUp, &s_mqttUp, "stat/" + settings.sensorName + "/TAP",
           "cmnd/" + settings.sensorName + "/");

  // Publishes for automation and drives the backlight; a missing sensor is fine.
  // Captures nothing: a capture of the statics trips -Werror.
  lightsensor::setCallback([](const lightsensor::Reading& r) {
    applyAutoBrightness();  // every sample, so the glass tracks
    if (!g_mqtt || !g_settings) return;
    // Publish at most every 5 s; sampling runs at 1 Hz for the preview.
    static TickType_t lastPublish = 0;
    const TickType_t nowTicks = xTaskGetTickCount();
    if (lastPublish != 0 && nowTicks - lastPublish < pdMS_TO_TICKS(5000)) return;
    lastPublish = nowTicks;
    JsonWrapper doc;
    doc.AddItem("mean", static_cast<int>(r.mean));
    doc.AddItem("level", r.level);
    doc.AddItem("lux", r.lux);
    g_mqtt->publish("tele/" + g_settings->sensorName + "/light", doc.ToString());
  });
  if (lightsensor::init())
    xTaskCreate([](void* arg) { lightsensor::run(static_cast<const int*>(arg)); }, "light",
                4096, &settings.lightPollS, 2, nullptr);
  // Without a sensor nothing else calls this, and the night window still has to
  // open and close.
  xTaskCreate(brightnessTask, "bright", 4096, nullptr, 2, nullptr);

  ESP_LOGI(TAG, "bedroom panel started");

  ui::run();  // never returns
}
