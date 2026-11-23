// bedroom panel — Waveshare ESP32-S3-Touch-LCD-2 bedside control surface.
//
// The panel is generic: what it shows and what it publishes comes from a JSON
// config (main/default_config.json, or a copy replaced at runtime over
// cmnd/<name>/config and cached in NVS) — see Config.h for the schema.
//
// Wi-Fi: ESP-Touch v2 provisioning on first boot (mianesp wifimanager).
// Settings: broker + device name + backlight in NVS (mianesp settingsbase),
//           editable at runtime via cmnd/<name>/settings.
// OTA: push (POST /firmware) or pull (cmnd/<name>/ota {"url": ...}) — pull is
//      what esp-builder uses, see README.md.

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

// Given by onIpEvent once the station has an address. The OTA rollback check
// waits on it (otaVerifyTask), so an image that boots but never gets on the
// network is rolled back instead of stranding an unreachable panel.
SemaphoreHandle_t s_got_ip = nullptr;

void startClock();  // defined below, but the first IP starts it

// Registered for IP events by WiFiManager; drives the UI's Wi-Fi indicator.
//
// SNTP is started here rather than at boot on purpose. On the provisioning boot
// ESP-Touch has the radio in sniffer mode and the SNTP client starts against no
// netif and stays stalled — observed once, as a panel with a working network and
// a 1970 clock that never corrected itself. Waiting for the first IP costs
// nothing and removes the ordering question entirely.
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


// Tracks MQTT connection state for the status bar (mqttwrapper doesn't expose
// it, so we wait on its blocking wait_for_connection()).
void mqttMonitorTask(void* arg) {
  auto* mqtt = static_cast<MqttClient*>(arg);
  while (true) {
    mqtt->wait_for_connection();
    s_mqttUp = true;
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// --- OTA rollback verification ---------------------------------------------
//
// A freshly-OTA'd image boots PENDING_VERIFY: on the next reset the bootloader
// rolls it back unless the running app declares itself good. We declare it good
// only once the panel is back on the network, so an image that boots but cannot
// reach Wi-Fi is rolled back instead of stranding an unreachable panel. A wired
// first flash leaves the state UNDEFINED, so bench boots never touch this.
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
//
// Nothing on the glass shows the time, but /healthz and the log lines do, and a
// panel stuck at 1970 makes both useless for correlating with other devices.
// SNTP is started once at boot and keeps retrying until Wi-Fi and DNS are up,
// so there is no ordering to get wrong and nothing to restart when the link
// comes and goes.
//
// The image carries no tzdata, only POSIX TZ strings, so the zone is the one
// line below: AEST/AEDT with the NSW DST rules (first Sunday in October to the
// first Sunday in April). Change it for another site; "UTC0" also works.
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
//
// The panel's name is also its Wi-Fi hostname, and both ends of that link are
// stricter than they look:
//
//   * esp_netif_set_hostname() refuses anything over ESP_NETIF_HOSTNAME_MAX_SIZE
//     (32), and wifimanager calls it through ESP_ERROR_CHECK — so a 33-character
//     name is an abort during boot, not a cosmetic problem. sensor_name arrives
//     on cmnd/<name>/settings and is persisted before it is used, so one MQTT
//     message could leave a panel that reboots forever with nothing listening to
//     undo it.
//   * The DHCP request carries the hostname twice (option 12 and ESP-IDF's
//     vendor-class-identifier hook, which falls back to it) plus the client id,
//     so the option area needs 41 + 2*strlen(hostname) bytes. The 69-byte
//     default fits only 14 characters; a longer name associates and then never
//     gets a lease, which this panel answers by wiping the Wi-Fi credentials
//     after 30 minutes (wifiWatchdogTask). sdkconfig.defaults raises the option
//     area to 128 bytes so the 32-character cap below is comfortably inside it.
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
  // Persisted before the restart that a rename implies, so the stored value can
  // never be one that the next boot cannot apply.
  settings->sensorName = clampedHostname(settings->sensorName);
  settings->save();
  settings->log();
  // Brightness is applied here rather than waiting for the next camera frame,
  // so a change is visible while the sender is still looking at the panel.
  applyAutoBrightness();
  return ESP_OK;
}

// Backlight, with a deadband. The camera's figure wanders by a percent or two
// between frames even with the room unchanged, and following that exactly makes
// the glass shimmer. Three points is below the step anyone notices.
int s_appliedBrightness = -1;

void applyAutoBrightness() {
    if (!g_settings) return;
    if (!g_settings->autoDim) {
        if (s_appliedBrightness != g_settings->brightCeil) {
            s_appliedBrightness = g_settings->brightCeil;
            display::setBrightness(g_settings->brightCeil);
        }
        return;
    }
    const int want = lightsensor::brightnessFor(g_settings->brightFloor, g_settings->brightCeil);
    if (s_appliedBrightness < 0 || abs(want - s_appliedBrightness) >= 3) {
        s_appliedBrightness = want;
        display::setBrightness(want);
    }
}

// cmnd/<name>/ota {"url": "http://esp-builder/fw/bedroom_panel.bin"} — pull a
// new image. The build host runs the server; the panel fetches, verifies and
// reboots into it, and the rollback check below still applies.
esp_err_t publishOtaProgress(MqttClient* mqtt, Settings* settings, int percent) {
  if (!mqtt || !settings) return ESP_OK;
  JsonWrapper doc;
  doc.AddItem("progress", percent);
  mqtt->publish("stat/" + settings->sensorName + "/OTA", doc.ToString());
  return ESP_OK;
}

// cmnd/<name>/cam {"on":1,"seconds":30} — show the camera's view for a while so
// it can be aimed. Purely a diagnostic.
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

  // Heap-allocated: the updater task outlives this handler and reboots on
  // success. The progress closure holds the singleton client and settings.
  auto* updater = new OTAUpdater(url, [mqtt](int percent) {
    publishOtaProgress(mqtt, g_settings, percent);
  });
  updater->start();
  return ESP_OK;
}

// --- UI config: the panel's behaviour as data -------------------------------
//
// The JSON config describes every button (label, topic, payloads, layout) and
// is what makes this firmware device-agnostic. It lives in NVS under "uicfg"
// and falls back to the copy embedded at build time (main/default_config.json).

constexpr char kUiConfigKey[] = "uicfg";


// Restart after a short delay so the ack has time to leave the broker. A clean
// boot is the only honest way to apply a new config: mqttwrapper cannot
// unregister a handler, so the old state subscriptions would linger.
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

// cmnd/<name>/config — validate, persist, ack, restart. {"reset":true} drops the
// stored copy so the next boot uses the firmware default again.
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

// The config to boot with: the NVS copy if it is still valid, else the built-in
// default. A rejected NVS copy is logged and ignored, so a bad update cannot
// brick the panel — the firmware default always works.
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

// "DESK->cmnd/zigbridge/ZbSend, LIGHT->cmnd/light/POWER" — the whole
// publish surface in one line, so /healthz shows at a glance whether the panel
// is aimed at real devices or at the built-in placeholders.
std::string describeConfig(const cfg::UiConfig& config) {
  std::string out;
  for (const auto& b : config.buttons) {
    if (!out.empty()) out += ", ";
    out += b.label + "->" + b.topic;
  }
  return out;
}

// Self-heal stale Wi-Fi credentials. If the device believes it is provisioned but
// never obtains an IP, wipe the record and restart into ESP-Touch so it can be set
// up again. Deliberately patient: a router that is rebooting (or an outage that
// outlasts a few minutes) must not cost us the credentials.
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

// Captured in app_main before WiFiManager starts, because its ESP-Touch fallback
// blanks the stored config that esp_wifi_get_config() would otherwise return.
wifi_config_t g_creds = {};
std::atomic<bool> g_haveCreds{false};

// Read the credentials the Wi-Fi driver keeps in NVS ("nvs.net80211"). Each is a
// small header followed by the raw bytes (36 = u32 length + 32-byte SSID, 65 =
// u8 length + 64-byte password).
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

// Provisioning without a phone. ESP-Touch needs a phone on the 2.4 GHz network,
// but the panel is on a USB port on the builder or the Mac whenever it is being
// worked on, so after an NVS wipe the console is the shorter path: send the SSID
// and the password as two lines and let wifiBootstrapTask take it from there. It
// always offers, and overwrites a stored pair if one is sent, which is the fix
// for a bad ESP-Touch capture. It fills the same g_creds the stored-credential
// path uses, so the reconnect loop takes over afterwards.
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

  // The driver refuses set_config while it is associating, and the bootstrap task
  // re-issues esp_wifi_connect() every couple of seconds, so it would win the race
  // on its own. Clear g_haveCreds first to park that loop, then retry the swap:
  // until the old association is really down, set_config keeps coming back
  // ESP_ERR_WIFI_STATE.
  // The driver refuses set_config while it is associating and the state survives
  // a plain disconnect, so stop the radio outright: from WIFI_STATE__INIT the
  // config is accepted again. netifs and the app's handlers survive a stop/start,
  // and g_haveCreds stays false across the swap so the reconnect loop cannot
  // re-enter "connecting" behind us.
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

// Note on Wi-Fi bring-up: wifimanager keys its "already provisioned" check on the
// network_provisioning record, but SmartConfig/ESP-Touch only stores the SSID and
// password in the Wi-Fi NVS config and never writes that record. So after a
// successful ESP-Touch the next boot takes the "not provisioned" branch and starts
// ESP-Touch again. ESP-Touch puts the radio into sniffer mode, which drops the
// station link: waiting for an IP before stopping it (the old approach) is a race
// the link usually loses, leaving the board associated-but-dead with valid
// credentials in NVS. Instead, restore the stored credentials from NVS up front,
// keep ESP-Touch stopped and re-issue esp_wifi_connect() until an IP arrives. With
// no stored credentials we leave ESP-Touch alone so first-time provisioning works.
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
      // ESP-Touch put the radio in sniffer mode and cleared the driver's stored
      // config, so stop it and re-apply the credentials we captured at boot.
      esp_smartconfig_stop();  // errors until smartConfigTask has started it
      applied = esp_wifi_set_config(WIFI_IF_STA, &g_creds) == ESP_OK;
      if (applied)
        ESP_LOGI(TAG, "restored stored credentials for '%s'", reinterpret_cast<char*>(g_creds.sta.ssid));
    }

    // Only kick the association if we are not on an AP yet: calling
    // esp_wifi_connect() while associated restarts DHCP and the board never
    // picks up an address.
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
  // The light sensor decides brightness from here on; until the first frame
  // lands (or forever, with auto_dim off) this is the ceiling.
  if (settings.brightCeil < 1) settings.brightCeil = CONFIG_PANEL_BRIGHTNESS;
  display::setBrightness(settings.brightCeil);
  // Clamp before anything reads it: the name feeds the hostname, the MQTT client
  // id and every topic, and a stored value past 32 characters would abort the
  // boot (see clampedHostname). An NVS copy that is already too long therefore
  // heals itself here rather than bricking the panel.
  settings.sensorName = clampedHostname(settings.sensorName);
  settings.log();

  // Capture the stored Wi-Fi credentials before WiFiManager can start its
  // ESP-Touch fallback; starting ESP-Touch clears the driver's persisted config.
  g_haveCreds.store(loadStoredWifiCreds(g_creds));

  // WiFiManager's constructor loads this same record and applies it through
  // ESP_ERROR_CHECK, before app_main gets a say — so POST /set_hostname (which is
  // not length-checked) has to be sanitised while it is still only in NVS.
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
  // The panel is mains-powered, so it does not need modem sleep. Sleeping until
  // the next beacon adds a variable delay to every uplink — exactly the wrong
  // trade for something whose job is to react to a finger.
  esp_wifi_set_ps(WIFI_PS_NONE);

  // MQTT. An NVS copy that lost its broker (an empty-string save, a wiped
  // partition) would leave the panel looking healthy but permanently silent, so
  // fall back to the compiled host rather than trusting the empty value.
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
  // The UI config arrives as one JSON blob on cmnd/<name>/config — 1.1 KB for the
  // built-in layout before any state/query sections are added, which is already
  // past esp-mqtt's 1024-byte default. Oversized inbound messages are dropped
  // before they reach a handler, so the panel would look perfectly connected and
  // still ignore every config push. Give the client room for the whole config.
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
  mqtt.start();

  xTaskCreate(mqttMonitorTask, "mqtt_mon", 4096, &mqtt, 5, nullptr);
  xTaskCreate(wifiWatchdogTask, "wifi_wd", 4096, &wifi, 3, nullptr);
  xTaskCreate(wifiBootstrapTask, "wifi_boot", 4096, nullptr, 3, nullptr);

  // HTTP surface: /healthz, /reset, /set_hostname from the shared mianesp
  // WebServer base, plus OTA (/firmware) — the same routes stillerate2,
  // ws-voice and mqttradar expose, so ./build.sh ota works here too.
  // Loaded before the web server starts so /healthz can report the live config.
  const cfg::UiConfig uiCfg = loadUiConfig(nvs, settings.sensorName);
  static WifiWebContext webctx(&wifi);
  static PanelWebServer web(&webctx, settings.mqttServer, settings.sensorName,
                            describeConfig(uiCfg), &s_wifiUp, &s_mqttUp);
  if (web.start() != ESP_OK) ESP_LOGE(TAG, "web server failed to start");
  ESP_LOGI(TAG, "OTA ready at http://<ip>/firmware (heap free %u)",
           static_cast<unsigned>(esp_get_free_heap_size()));
  xTaskCreate(otaVerifyTask, "ota_verify", 4096, nullptr, 4, nullptr);

  ui::init(uiCfg, &mqtt, &s_wifiUp, &s_mqttUp, "stat/" + settings.sensorName + "/TAP");

  // Ambient light from the camera: publishes for the automation and drives the
  // backlight. Best-effort — a missing camera leaves the panel at brightCeil and
  // everything else working.
  // The callback captures nothing: settings and the client are static locals,
  // and a by-reference capture of those is warned about under -Werror.
  lightsensor::setCallback([](const lightsensor::Reading& r) {
    applyAutoBrightness();  // every sample, so the glass tracks
    if (!g_mqtt || !g_settings) return;
    // ...but the broker does not need every one: previewing samples at 1 Hz and
    // publishing that often is 60 messages a minute for a number that moves
    // slowly. Five seconds is plenty for the automation.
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

  ESP_LOGI(TAG, "bedroom panel started");

  ui::run();  // never returns
}
