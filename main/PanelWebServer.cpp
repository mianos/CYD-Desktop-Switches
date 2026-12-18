#include "PanelWebServer.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <ctime>
#include <string>
#include <utility>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "Display.h"
#include "Ui.h"

namespace {

constexpr const char* TAG = "panelweb";

esp_err_t send_json(httpd_req_t* req, const JsonWrapper& json) {
    httpd_resp_set_type(req, "application/json");
    std::string out = json.ToString();
    return httpd_resp_sendstr(req, out.c_str());
}

}  // namespace

PanelWebServer::PanelWebServer(WifiWebContext* ctx, std::string broker, std::string sensor,
                              std::string buttons, const std::atomic<bool>* wifiUp,
                              const std::atomic<bool>* mqttUp)
    : WifiWebServer(ctx),
      m_broker(std::move(broker)),
      m_sensor(std::move(sensor)),
      m_buttons(std::move(buttons)),
      m_wifiUp(wifiUp),
      m_mqttUp(mqttUp) {}

esp_err_t PanelWebServer::start() {
    esp_err_t r = WifiWebServer::start();
    if (r != ESP_OK) return r;

    struct Route {
        const char*    uri;
        httpd_method_t method;
        esp_err_t (*handler)(httpd_req_t*);
    };
    const std::array<Route, 2> routes = {{
        {"/firmware", HTTP_POST, firmware_post_handler},
        {"/firmware", HTTP_GET,  firmware_get_handler},
    }};

    for (const Route& route : routes) {
        httpd_uri_t uri = {
            .uri      = route.uri,
            .method   = route.method,
            .handler  = route.handler,
            .user_ctx = this,
        };
        esp_err_t err = httpd_register_uri_handler(server, &uri);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "register %s %s: %s",
                route.method == HTTP_POST ? "POST" : "GET", route.uri, esp_err_to_name(err));
            return err;
        }
    }
    return ESP_OK;
}

void PanelWebServer::populate_healthz_fields(WebContext*, JsonWrapper& json) {
    const esp_app_desc_t*  desc    = esp_app_get_description();
    const esp_partition_t* running = esp_ota_get_running_partition();
    json.AddItem("version",   std::string(desc->version));
    json.AddItem("partition", std::string(running->label));
    json.AddItem("heap_free", static_cast<int>(esp_get_free_heap_size()));
    // False until SNTP lands; before that the clock is the 1970 default.
    json.AddItem("clock_set", static_cast<bool>(time(nullptr) > 1600000000));
    // "mqtt" latches on first connect; "buttons" is what a tap publishes to.
    json.AddItem("wifi",   static_cast<bool>(m_wifiUp && m_wifiUp->load()));
    json.AddItem("mqtt",   static_cast<bool>(m_mqttUp && m_mqttUp->load()));
    json.AddItem("broker", m_broker);
    json.AddItem("sensor", m_sensor);
    json.AddItem("config_topic", "cmnd/" + m_sensor + "/config");
    json.AddItem("buttons", m_buttons);
    json.AddItem("min_brightness", ui::minimumBrightness());
    json.AddItem("night_mode", ui::nightModeActive());
    json.AddItem("night_clock", ui::nightClockActive());
    json.AddItem("night_forced", ui::nightForced());
    json.AddItem("night_brightness", ui::nightClockBrightness());
    const auto fs = display::stats();
    json.AddItem("last_render_ms", ui::lastRenderMs());
    json.AddItem("render_count", ui::renderCount());
    json.AddItem("flush_count", static_cast<int>(fs.count));
    json.AddItem("flush_timeouts", static_cast<int>(fs.timeouts));
    json.AddItem("flush_max_ms", static_cast<int>(fs.maxUs / 1000));
    const auto ts = display::touchStats();
    json.AddItem("touch_reads", static_cast<int>(ts.reads));
    json.AddItem("touch_read_errors", static_cast<int>(ts.errors));
    json.AddItem("touch_read_max_ms", static_cast<int>(ts.maxUs / 1000));
    json.AddItem("taps_accepted", ui::tapsAccepted());
    json.AddItem("taps_rejected", ui::tapsRejected());
    json.AddItem("last_press_move", ui::lastPressMove());
    json.AddItem("last_press_samples", ui::lastPressSamples());
    // NVS holds the only copy of a fitted map, so it is reported for backup.
    ui::TouchMap cal{};
    const bool fitted = ui::calibration(cal);
    json.AddItem("touch_cal", std::string(fitted ? "fitted" : "board"));
    if (fitted)
        for (size_t i = 0; i < cal.size(); i++)
            json.AddItem(std::string("cal_") + "abcdef"[i], cal[i]);
}

// POST /firmware: raw .bin into the inactive slot, then reboot.
esp_err_t PanelWebServer::firmware_post_handler(httpd_req_t* req) {
    if (req->content_len <= 0) return sendJsonError(req, 400, "Content-Length required");

    const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
    if (target == nullptr) return sendJsonError(req, 500, "no OTA partition available");
    if (req->content_len > static_cast<int>(target->size)) {
        return sendJsonError(req, 413, "image larger than OTA partition");
    }
    ESP_LOGI(TAG, "OTA: writing %d bytes to %s @ 0x%" PRIx32,
        req->content_len, target->label, target->address);

    esp_ota_handle_t handle = 0;
    esp_err_t err = esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &handle);
    if (err != ESP_OK) return sendJsonError(req, 500, esp_err_to_name(err));

    // 1 KB: the body goes straight into flash, so a small buffer costs nothing.
    char buf[1024];
    int remaining = req->content_len;
    int written = 0;
    while (remaining > 0) {
        int got = httpd_req_recv(req, buf, std::min<int>(remaining, static_cast<int>(sizeof buf)));
        if (got == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (got <= 0) {
            esp_ota_abort(handle);
            return sendJsonError(req, 400, "request body truncated");
        }
        err = esp_ota_write(handle, buf, got);
        if (err != ESP_OK) {
            esp_ota_abort(handle);
            return sendJsonError(req, 500, esp_err_to_name(err));
        }
        written   += got;
        remaining -= got;
    }

    err = esp_ota_end(handle);
    if (err != ESP_OK) return sendJsonError(req, 400, esp_err_to_name(err));
    err = esp_ota_set_boot_partition(target);
    if (err != ESP_OK) return sendJsonError(req, 500, esp_err_to_name(err));

    ESP_LOGW(TAG, "OTA: %d bytes written to %s; rebooting", written, target->label);
    JsonWrapper resp;
    resp.AddItem("status",    std::string("ok"));
    resp.AddItem("written",   written);
    resp.AddItem("partition", std::string(target->label));
    send_json(req, resp);

    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
    return ESP_OK;
}

esp_err_t PanelWebServer::firmware_get_handler(httpd_req_t* req) {
    const esp_app_desc_t*  desc    = esp_app_get_description();
    const esp_partition_t* running = esp_ota_get_running_partition();
    JsonWrapper resp;
    resp.AddItem("version",   std::string(desc->version));
    resp.AddItem("idf_ver",   std::string(desc->idf_ver));
    resp.AddItem("date",      std::string(desc->date));
    resp.AddItem("time",      std::string(desc->time));
    resp.AddItem("partition", std::string(running->label));
    return send_json(req, resp);
}
