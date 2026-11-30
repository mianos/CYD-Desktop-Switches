#pragma once

#include <atomic>
#include <string>

#include "esp_err.h"
#include "esp_http_server.h"

#include "JsonWrapper.h"
#include "WifiWebServer.h"

// Adds the OTA routes to the shared mianesp web server (/reset, /set_hostname,
// /healthz):
//   GET  /firmware   running version and partition
//   POST /firmware   raw .bin into the inactive slot, then reboot
class PanelWebServer : public WifiWebServer {
public:
    PanelWebServer(WifiWebContext* ctx, std::string broker, std::string sensor,
                   std::string buttons, const std::atomic<bool>* wifiUp,
                   const std::atomic<bool>* mqttUp);

    esp_err_t start() override;

protected:
    void populate_healthz_fields(WebContext* ctx, JsonWrapper& json) override;

private:
    static esp_err_t firmware_get_handler(httpd_req_t* req);
    static esp_err_t firmware_post_handler(httpd_req_t* req);

    std::string m_broker;
    std::string m_sensor;
    std::string m_buttons;
    const std::atomic<bool>* m_wifiUp;
    const std::atomic<bool>* m_mqttUp;
};
