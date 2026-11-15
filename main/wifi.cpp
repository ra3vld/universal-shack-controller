// SPDX-License-Identifier: GPL-3.0-or-later
#include "wifi.hpp"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lwip/ip4_addr.h"
#include <algorithm>
#include <cstring>
#include <memory>
namespace usc::idf {
namespace {
Millis nowMs() {
    return esp_timer_get_time() / 1000;
}
class Wifi final : public WifiService {
    SemaphoreHandle_t mutex_ = nullptr;
    esp_netif_t *station_ = nullptr;
    WifiStatus state_;
    WifiSettings saved_, active_;
    bool requestScan_ = false, scanDone_ = false, apply_ = false, associated_ = false;
    bool retry_ = false;
    Millis trialAt_ = 0, retryAt_ = 0;
    struct Lock {
        SemaphoreHandle_t m;
        Lock(SemaphoreHandle_t m) : m(m) {
            xSemaphoreTake(m, portMAX_DELAY);
        }
        ~Lock() {
            xSemaphoreGive(m);
        }
    };
    void fail(std::string why) {
        state_.error = std::move(why);
        state_.trial = false;
        state_.connecting = false;
        active_ = saved_;
        apply_ = true;
    }
    static void event(void *self, esp_event_base_t base, int32_t id, void *data) {
        static_cast<Wifi *>(self)->event(base, id, data);
    }
    void event(esp_event_base_t base, int32_t id, void *data) {
        Lock lock(mutex_);
        if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
            if (!associated_)
                return;
            auto *ip = static_cast<ip_event_got_ip_t *>(data);
            char text[16];
            snprintf(text, sizeof text, IPSTR, IP2STR(&ip->ip_info.ip));
            state_.ip = text;
            state_.ssid = active_.ssid;
            state_.connected = true;
            state_.connecting = false;
            retry_ = false;
            if (state_.trial)
                trialAt_ = nowMs();
            ESP_LOGI("usc-wifi", "Station connected; address %s", text);
        } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE)
            scanDone_ = true;
        else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
            auto *connected = static_cast<wifi_event_sta_connected_t *>(data);
            associated_ = active_.ssid == std::string(reinterpret_cast<char *>(connected->ssid),
                                                      connected->ssid_len);
        } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
            associated_ = false;
            state_.connected = false;
            state_.ip.clear();
            auto reason = static_cast<wifi_event_sta_disconnected_t *>(data)->reason;
            ESP_LOGW("usc-wifi", "Station disconnected; reason %u, pending apply %u",
                     unsigned(reason), unsigned(apply_));
            // A delayed leave event must not strand a configured station after boot.
            // Отложенное отключение не должно останавливать подключение после загрузки.
            if (apply_)
                return;
            if (state_.trial &&
                (reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                 reason == WIFI_REASON_HANDSHAKE_TIMEOUT))
                fail("wifi_auth");
            else {
                retry_ = !active_.ssid.empty();
                retryAt_ = nowMs();
            }
        }
    }
    bool configure(const WifiSettings &settings) {
        esp_wifi_disconnect();
        auto stopped = esp_netif_dhcpc_stop(station_);
        if (stopped != ESP_OK && stopped != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED)
            return false;
        esp_netif_ip_info_t ip{};
        if (!settings.dhcp) {
            ip4addr_aton(settings.ip.c_str(), reinterpret_cast<ip4_addr_t *>(&ip.ip));
            ip4addr_aton(settings.netmask.c_str(), reinterpret_cast<ip4_addr_t *>(&ip.netmask));
            ip4addr_aton(settings.gateway.c_str(), reinterpret_cast<ip4_addr_t *>(&ip.gw));
        }
        if (esp_netif_set_ip_info(station_, &ip) != ESP_OK)
            return false;
        if (settings.dhcp) {
            if (esp_netif_dhcpc_start(station_) != ESP_OK)
                return false;
        } else {
            esp_netif_dns_info_t dns{};
            dns.ip.type = ESP_IPADDR_TYPE_V4;
            auto address = settings.dns.empty() ? settings.gateway : settings.dns;
            ip4addr_aton(address.c_str(), reinterpret_cast<ip4_addr_t *>(&dns.ip.u_addr.ip4));
            if (esp_netif_set_dns_info(station_, ESP_NETIF_DNS_MAIN, &dns) != ESP_OK)
                return false;
        }
        wifi_config_t station{};
        memcpy(station.sta.ssid, settings.ssid.data(), settings.ssid.size());
        memcpy(station.sta.password, settings.password.data(), settings.password.size());
        if (esp_wifi_set_config(WIFI_IF_STA, &station) != ESP_OK)
            return false;
        return settings.ssid.empty() || esp_wifi_connect() == ESP_OK;
    }
    void loop() {
        for (;;) {
            WifiSettings settings;
            bool apply = false, scan = false, done = false, retry = false;
            {
                Lock lock(mutex_);
                auto now = nowMs();
                if (state_.trial && elapsed(now, trialAt_, state_.connected ? 60000 : 30000))
                    fail("wifi_timeout");
                if (apply_) {
                    apply = true;
                    settings = active_;
                    apply_ = false;
                    associated_ = false;
                    state_.connected = false;
                    state_.ip.clear();
                    state_.connecting = state_.trial;
                    retry_ = false;
                }
                scan = requestScan_;
                requestScan_ = false;
                done = scanDone_;
                scanDone_ = false;
                if (!apply && retry_ && elapsed(now, retryAt_, 2500)) {
                    retry = true;
                    retryAt_ = now;
                }
            }
            if (apply) {
                esp_wifi_scan_stop();
                if (!configure(settings)) {
                    Lock lock(mutex_);
                    if (state_.trial)
                        fail("wifi_unavailable");
                    else
                        state_.error = "wifi_unavailable";
                }
            }
            if (retry)
                esp_wifi_connect();
            if (scan) {
                wifi_scan_config_t config{};
                config.show_hidden = false;
                if (esp_wifi_scan_start(&config, false) != ESP_OK) {
                    Lock lock(mutex_);
                    state_.scanning = false;
                    state_.error = "wifi_scan";
                    ++state_.scanRevision;
                }
            }
            if (done) {
                uint16_t count = 32;
                auto records =
                    std::unique_ptr<wifi_ap_record_t[]>(new (std::nothrow) wifi_ap_record_t[count]);
                std::vector<WifiAccessPoint> networks;
                bool ok = records && esp_wifi_scan_get_ap_records(&count, records.get()) == ESP_OK;
                if (ok) {
                    for (unsigned i = 0; i < count; ++i) {
                        auto &r = records[i];
                        std::string ssid(reinterpret_cast<char *>(r.ssid),
                                         strnlen(reinterpret_cast<char *>(r.ssid), sizeof r.ssid));
                        if (ssid.empty())
                            continue;
                        bool supported = r.authmode == WIFI_AUTH_OPEN ||
                                         r.authmode == WIFI_AUTH_WPA_PSK ||
                                         r.authmode == WIFI_AUTH_WPA2_PSK ||
                                         r.authmode == WIFI_AUTH_WPA_WPA2_PSK ||
                                         r.authmode == WIFI_AUTH_WPA3_PSK ||
                                         r.authmode == WIFI_AUTH_WPA2_WPA3_PSK;
                        auto found = std::find_if(networks.begin(), networks.end(),
                                                  [&](const auto &n) { return n.ssid == ssid; });
                        if (found == networks.end())
                            networks.push_back(
                                {ssid, r.rssi, r.authmode != WIFI_AUTH_OPEN, supported});
                        else if (r.rssi > found->rssi)
                            *found = {ssid, r.rssi, r.authmode != WIFI_AUTH_OPEN, supported};
                    }
                    std::sort(networks.begin(), networks.end(),
                              [](const auto &a, const auto &b) { return a.rssi > b.rssi; });
                }
                Lock lock(mutex_);
                state_.networks = std::move(networks);
                state_.scanning = false;
                if (!ok)
                    state_.error = "wifi_scan";
                ++state_.scanRevision;
                ESP_LOGI("usc-wifi", "Scan complete: %u networks",
                         unsigned(state_.networks.size()));
            }
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }

  public:
    Wifi() {
        state_.available = false;
    }
    WifiStatus status() const override {
        if (!mutex_) {
            WifiStatus s;
            s.available = false;
            s.error = "wifi_unavailable";
            return s;
        }
        Lock lock(mutex_);
        return state_;
    }
    bool scan(std::string &error) override {
        if (!mutex_ || !state_.available) {
            error = "wifi_unavailable";
            return false;
        }
        Lock lock(mutex_);
        if (state_.trial || state_.connecting) {
            error = "wifi_busy";
            return false;
        }
        if (!state_.scanning) {
            state_.scanning = true;
            state_.error.clear();
            requestScan_ = true;
        }
        return true;
    }
    bool connect(const WifiSettings &settings, std::string &error) override {
        if (!mutex_ || !state_.available) {
            error = "wifi_unavailable";
            return false;
        }
        error = validateWifi(settings);
        if (!error.empty())
            return false;
        Lock lock(mutex_);
        if (state_.trial) {
            error = "wifi_busy";
            return false;
        }
        active_ = settings;
        associated_ = false;
        state_.trial = true;
        state_.connecting = true;
        state_.connected = false;
        state_.ssid = settings.ssid;
        state_.ip.clear();
        state_.error.clear();
        state_.scanning = false;
        requestScan_ = false;
        trialAt_ = nowMs();
        apply_ = true;
        return true;
    }
    void cancel() override {
        if (!mutex_)
            return;
        Lock lock(mutex_);
        if (state_.trial) {
            state_.trial = false;
            state_.connecting = false;
            active_ = saved_;
            apply_ = true;
        }
        state_.error.clear();
    }
    bool keep(const std::function<bool(std::string &)> &persist, std::string &error) override {
        Lock lock(mutex_);
        if (!state_.trial || !state_.connected || !associated_) {
            error = "wifi_not_connected";
            return false;
        }
        if (!persist(error))
            return false;
        saved_ = active_;
        state_.trial = false;
        state_.error.clear();
        return true;
    }
    const std::string &ap() const {
        return state_.apSsid;
    }
    const std::string &password() const {
        return state_.apPassword;
    }
    bool start(JsonVariantConst config) {
        mutex_ = xSemaphoreCreateMutex();
        if (!mutex_)
            return false;
        uint8_t mac[6]{};
        esp_read_mac(mac, ESP_MAC_BASE);
        char name[20];
        snprintf(name, sizeof name, "USC-%02X%02X%02X", mac[3], mac[4], mac[5]);
        state_.apSsid = name;
        state_.apPassword = config["apPassword"] | "";
        if (state_.apPassword.empty()) {
            nvs_handle_t nvs = 0;
            if (nvs_open("usc_network", NVS_READWRITE, &nvs) != ESP_OK)
                return false;
            char secret[65]{};
            size_t length = sizeof secret;
            if (nvs_get_str(nvs, "ap_key", secret, &length) != ESP_OK ||
                !initialPasswordValid(secret)) {
                auto generated = initialPassword(esp_random());
                memcpy(secret, generated.c_str(), generated.size() + 1);
                if (nvs_set_str(nvs, "ap_key", secret) != ESP_OK || nvs_commit(nvs) != ESP_OK) {
                    nvs_close(nvs);
                    return false;
                }
            }
            state_.apPassword = secret;
            nvs_close(nvs);
        }
        saved_ = active_ = decodeWifi(config);
        if (esp_netif_init() != ESP_OK || esp_event_loop_create_default() != ESP_OK)
            return false;
        if (!esp_netif_create_default_wifi_ap() ||
            !(station_ = esp_netif_create_default_wifi_sta()))
            return false;
        wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
        if (esp_wifi_init(&init) != ESP_OK)
            return false;
        if (esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK)
            return false;
        wifi_config_t ap{};
        memcpy(ap.ap.ssid, state_.apSsid.data(), state_.apSsid.size());
        ap.ap.ssid_len = state_.apSsid.size();
        memcpy(ap.ap.password, state_.apPassword.data(), state_.apPassword.size());
        ap.ap.channel = 1;
        ap.ap.max_connection = 4;
        ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
        if (esp_wifi_set_mode(WIFI_MODE_APSTA) != ESP_OK ||
            esp_wifi_set_config(WIFI_IF_AP, &ap) != ESP_OK ||
            esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event, this) != ESP_OK ||
            esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, event, this) != ESP_OK ||
            esp_wifi_start() != ESP_OK)
            return false;
        esp_wifi_set_ps(WIFI_PS_NONE);
        apply_ = !saved_.ssid.empty();
        requestScan_ = saved_.ssid.empty();
        state_.scanning = requestScan_;
        state_.available = xTaskCreate([](void *self) { static_cast<Wifi *>(self)->loop(); },
                                       "usc-wifi", 6144, this, 3, nullptr) == pdPASS;
        return state_.available;
    }
};
Wifi wifi;
} // namespace
bool wifiStart(JsonVariantConst config) {
    return wifi.start(config);
}
WifiService &wifiService() {
    return wifi;
}
const std::string &accessPoint() {
    return wifi.ap();
}
const std::string &accessPassword() {
    return wifi.password();
}
} // namespace usc::idf
