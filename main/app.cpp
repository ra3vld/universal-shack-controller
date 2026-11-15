#include "platform.hpp"
#include "network.hpp"
#include "wifi.hpp"
#include "setup_network.hpp"
#include "usc/screen.hpp"
#include "usc/frame.hpp"
#include "web_assets.hpp"
#include "board_p4.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <cstring>
#include <atomic>
#include <new>
#include "freertos/queue.h"
namespace {
using namespace usc;
Application *app = nullptr;
usc::idf::Factory *factory = nullptr;
Screen *screen = nullptr;
std::string startupError;
SemaphoreHandle_t mutex = nullptr;
bool updating = false;
SemaphoreHandle_t frameMutex = nullptr;
QueueHandle_t frameQueue = nullptr;
using Frame = std::shared_ptr<const std::vector<uint8_t>>;
Frame latestFrame;
struct FrameJob { httpd_req_t *request; Frame bytes; };
struct Performance {
    std::atomic<uint32_t> frames{0}, renderUs{0}, renderMaxUs{0}, waitMaxUs{0},
        presentUs{0}, encodeUs{0}, frameBytes{0};
} performance;
void maximum(std::atomic<uint32_t> &value, uint32_t sample) {
    auto previous = value.load();
    while (sample > previous && !value.compare_exchange_weak(previous, sample)) {}
}
Millis nowMs() {
    return esp_timer_get_time() / 1000;
}
struct Lock {
    Lock() {
        xSemaphoreTake(mutex, portMAX_DELAY);
    }
    ~Lock() {
        xSemaphoreGive(mutex);
    }
};
std::string header(httpd_req_t *req, const char *name) {
    size_t n = httpd_req_get_hdr_value_len(req, name);
    if (n > 512)
        return {};
    std::string out(n + 1, '\0');
    if (httpd_req_get_hdr_value_str(req, name, out.data(), out.size()) != ESP_OK)
        return {};
    out.resize(n);
    return out;
}
esp_err_t send(httpd_req_t *req, int status, std::string_view data,
               const char *type = "application/json") {
    char text[64];
    snprintf(text, sizeof text, "%d %s", status,
             status < 300    ? "OK"
             : status == 401 ? "Unauthorized"
             : status == 403 ? "Forbidden"
                             : "Error");
    httpd_resp_set_status(req, text);
    httpd_resp_set_type(req, type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    return httpd_resp_send(req, data.data(), data.size());
}
// Network writes run outside both the HTTP dispatcher and the control mutex.
// Запись в сеть не блокирует HTTP-диспетчер и замок управления.
void frameSender(void *) {
    FrameJob *job = nullptr;
    for (;;) {
        if (xQueueReceive(frameQueue, &job, portMAX_DELAY) == pdTRUE) {
            send(job->request, 200,
                 {reinterpret_cast<const char *>(job->bytes->data()), job->bytes->size()},
                 "application/octet-stream");
            httpd_req_async_handler_complete(job->request);
            delete job;
        }
    }
}
esp_err_t sendFrame(httpd_req_t *req, Frame bytes) {
    if (!frameQueue || !bytes)
        return send(req, 503, "{\"error\":\"frame_unavailable\"}");
    auto *job = new (std::nothrow) FrameJob{nullptr, std::move(bytes)};
    if (!job)
        return send(req, 503, "{\"error\":\"frame_busy\"}");
    if (httpd_req_async_handler_begin(req, &job->request) != ESP_OK) {
        delete job;
        return send(req, 503, "{\"error\":\"frame_busy\"}");
    }
    if (xQueueSend(frameQueue, &job, 0) != pdTRUE) {
        send(job->request, 503, "{\"error\":\"frame_busy\"}");
        httpd_req_async_handler_complete(job->request);
        delete job;
    }
    return ESP_OK;
}
bool authorized(httpd_req_t *req) {
    std::string password = usc::idf::apiPassword();
    if (!password.empty() && header(req, "Authorization") != "Bearer " + password)
        return false;
    if (req->method != HTTP_GET) {
        if (header(req, "X-USC-Request") != "1")
            return false;
        auto origin = header(req, "Origin");
        auto host = header(req, "Host");
        if (!origin.empty() && origin != "http://" + host && origin != "https://" + host)
            return false;
    }
    return true;
}
esp_err_t handler(httpd_req_t *req) {
    std::string_view path(req->uri);
    path = path.substr(0, path.find('?'));
    if (req->method == HTTP_GET && (path == "/" || path == "/style.css" || path == "/app.js")) {
        const unsigned char *data = path == "/"            ? assets::index
                                    : path == "/style.css" ? assets::style
                                                           : assets::app;
        size_t size = path == "/"            ? sizeof assets::index
                      : path == "/style.css" ? sizeof assets::style
                                             : sizeof assets::app;
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        return send(req, 200, {reinterpret_cast<const char *>(data), size},
                    path == "/"            ? "text/html; charset=utf-8"
                    : path == "/style.css" ? "text/css"
                                           : "text/javascript");
    }
    if (!authorized(req))
        return send(req, 403, "{\"error\":\"authentication_required\"}");
    if (path == "/api/v1/restart" && req->method == HTTP_POST) {
        {
            Lock lock;
            screen->cancel(nowMs());
            app->runtime().shutdown(nowMs());
            updating = true;
        }
        send(req, 200, "{\"result\":\"restarting\"}");
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_restart();
        return ESP_OK;
    }
    if (path == "/api/v1/ota" && req->method == HTTP_POST) {
        const esp_partition_t *partition = esp_ota_get_next_update_partition(nullptr);
        if (!partition || req->content_len < 1024 || req->content_len > partition->size)
            return send(req, 400, "{\"error\":\"image_size\"}");
        {
            Lock lock;
            if (updating)
                return send(req, 409, "{\"error\":\"update_busy\"}");
            updating = true;
            screen->cancel(nowMs());
            app->runtime().shutdown(nowMs());
        }
        esp_ota_handle_t update = 0;
        esp_err_t error = esp_ota_begin(partition, req->content_len, &update);
        char buffer[4096];
        size_t left = req->content_len;
        while (error == ESP_OK && left) {
            int n = httpd_req_recv(req, buffer, std::min(left, sizeof buffer));
            if (n <= 0) {
                error = ESP_FAIL;
                break;
            }
            error = esp_ota_write(update, buffer, n);
            left -= n;
        }
        if (error == ESP_OK)
            error = esp_ota_end(update);
        else if (update)
            esp_ota_abort(update);
        if (error == ESP_OK)
            error = esp_ota_set_boot_partition(partition);
        if (error != ESP_OK) {
            Lock lock;
            updating = false;
            return send(req, 400, "{\"error\":\"image_rejected\"}");
        }
        send(req, 200, "{\"result\":\"restarting\"}");
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_restart();
        return ESP_OK;
    }
    if (req->content_len > 131072)
        return send(req, 413, "{\"error\":\"body_too_large\"}");
    std::string body(req->content_len, '\0');
    size_t offset = 0;
    while (offset < body.size()) {
        int n = httpd_req_recv(req, body.data() + offset, body.size() - offset);
        if (n <= 0)
            return ESP_FAIL;
        offset += n;
    }
    if (path == "/api/v1/wifi" && req->method == HTTP_GET) {
        auto state = usc::idf::wifiService().status();
        JsonDocument d;
        d["connected"] = state.connected;
        d["connecting"] = state.connecting;
        d["scanning"] = state.scanning;
        d["trial"] = state.trial;
        d["ssid"] = state.ssid;
        d["ip"] = state.ip;
        d["error"] = state.error;
        std::string data;
        serializeJson(d, data);
        return send(req, 200, data);
    }
    if (path == "/api/v1/performance" && req->method == HTTP_GET) {
        JsonDocument d;
        d["now"] = nowMs();
        d["frames"] = performance.frames.load();
        d["renderUs"] = performance.renderUs.load();
        d["renderMaxUs"] = performance.renderMaxUs.load();
        d["lockWaitMaxUs"] = performance.waitMaxUs.load();
        d["presentUs"] = performance.presentUs.load();
        d["encodeUs"] = performance.encodeUs.load();
        d["frameBytes"] = performance.frameBytes.load();
        std::string data;
        serializeJson(d, data);
        return send(req, 200, data);
    }
    if (path == "/api/v1/frame" && req->method == HTTP_GET) {
        xSemaphoreTake(frameMutex, portMAX_DELAY);
        auto bytes = latestFrame;
        xSemaphoreGive(frameMutex);
        return sendFrame(req, std::move(bytes));
    }
    if (path == "/api/v1/screen" && req->method == HTTP_GET) {
        auto copy = std::make_shared<std::vector<uint8_t>>();
        copy->resize(800 * 480 * 2);
        {
            Lock lock;
            std::memcpy(copy->data(), screen->pixels().data(), copy->size());
        }
        return sendFrame(req, std::move(copy));
    }
    HttpResponse result;
    {
        Lock lock;
        if (updating && req->method != HTTP_GET)
            return send(req, 423, "{\"error\":\"updating\"}");
        if ((path == "/api/v1/touch" || path == "/api/v1/page") && req->method == HTTP_POST) {
            JsonDocument d;
            if (deserializeJson(d, body))
                return send(req, 400, "{}");
            if (path.ends_with("touch"))
                screen->touch({d["healthy"] | true,
                               d["down"] | false,
                               {d["x"] | 0., d["y"] | 0.},
                               nowMs(),
                               1});
            else
                screen->page(d["index"] | 0u, nowMs());
            result = {200, "{}"};
        } else
            result = app->request(req->method == HTTP_GET ? "GET" : "POST", path, body, nowMs());
    }
    return send(req, result.status, result.body);
}
void controls(void *) {
    Millis restartAt = 0;
    for (;;) {
        {
            Lock lock;
            if (!updating) {
                auto now = nowMs();
                idf::Packet packet;
                for (unsigned n = 0; n < 8 && idf::networkReceive(packet); ++n) {
                    if (factory->ingest(packet.peer, packet.data, now))
                        continue;
                    JsonDocument d;
                    if (deserializeJson(d, packet.data) || d["v"] != 1)
                        continue;
                    std::string type = d["type"] | "";
                    JsonDocument reply;
                    reply["v"] = 1;
                    if (type == "query") {
                        reply["type"] = "state";
                        JsonDocument state;
                        deserializeJson(state, app->state(now));
                        reply["state"].set(state);
                    } else if (type == "operation") {
                        std::string body;
                        serializeJson(d, body);
                        auto r = app->request("POST", "/api/v1/operation", body, now);
                        reply["type"] = "reply";
                        JsonDocument result;
                        deserializeJson(result, r.body);
                        reply["reply"].set(result);
                    } else if (type == "command") {
                        d["command"]["owner"] = "peer:" + packet.peer;
                        std::string command;
                        serializeJson(d["command"], command);
                        auto r = app->request("POST", "/api/v1/command", command, now);
                        reply["type"] = "reply";
                        JsonDocument result;
                        deserializeJson(result, r.body);
                        reply["reply"].set(result);
                    } else
                        continue;
                    std::string payload;
                    serializeJson(reply, payload);
                    idf::networkSend(packet.peer, payload);
                }
                factory->controlsEnabled(!app->setupEditing());
                app->tick(now);
                if (app->restartRequested()) {
                    app->runtime().shutdown(now);
                    updating = true;
                    restartAt = now;
                }
            }
        }
        if (restartAt && elapsed(nowMs(), restartAt, 500))
            esp_restart();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
void display(void *) {
    bool firstFrame = true;
    Millis rendered = 0;
    Millis diagnosticsAt = 0;
    int x = 0, y = 0;
    auto wake = xTaskGetTickCount();
    for (;;) {
        bool pressed = false;
        esp_err_t read = esp_lcd_touch_read_data(board_p4_get_touch_handle());
        uint16_t tx = 0, ty = 0, strength = 0;
        uint8_t count = 0;
        if (read == ESP_OK)
            pressed = esp_lcd_touch_get_coordinates(board_p4_get_touch_handle(), &tx, &ty,
                                                    &strength, &count, 1);
        if (pressed) {
            x = ty;
            y = 479 - tx;
        }
        bool frameReady = false;
        auto waiting = esp_timer_get_time();
        {
            Lock lock;
            maximum(performance.waitMaxUs, esp_timer_get_time() - waiting);
            auto now = nowMs();
            if (!updating)
                screen->touch({read == ESP_OK, pressed, {double(x), double(y)}, now, 0});
            if (firstFrame || elapsed(now, rendered, 40)) {
                if (firstFrame || elapsed(now, diagnosticsAt, 1000)) {
                    SystemDiagnostics status;
                    status.freeRam = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
                    status.freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                    status.error = startupError;
                    auto *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
                    esp_netif_ip_info_t ip{};
                    if (ap && esp_netif_is_netif_up(ap) && esp_netif_get_ip_info(ap, &ip) == ESP_OK && ip.ip.addr) {
                        char address[16];
                        snprintf(address, sizeof address, IPSTR, IP2STR(&ip.ip));
                        status.apIp = address;
                    }
                    screen->diagnostics(std::move(status));
                    diagnosticsAt = now;
                }
                auto started = esp_timer_get_time();
                screen->render(now);
                auto duration = uint32_t(esp_timer_get_time() - started);
                performance.renderUs = duration;
                maximum(performance.renderMaxUs, duration);
                rendered = now;
                frameReady = true;
            }
        }
        // Only this task writes screen pixels; PPA and encoding need no application lock.
        // Пиксели меняет только эта задача: PPA и кодирование не держат замок приложения.
        if (frameReady) {
            auto started = esp_timer_get_time();
            board_p4_present_rotated(screen->pixels().data(), 800, 480);
            performance.presentUs = esp_timer_get_time() - started;
            started = esp_timer_get_time();
            auto bytes = std::make_shared<const std::vector<uint8_t>>(encodeFrame(
                screen->pixels(), 800, 480, performance.frames.load() + 1, rendered));
            performance.encodeUs = esp_timer_get_time() - started;
            performance.frameBytes = bytes->size();
            xSemaphoreTake(frameMutex, portMAX_DELAY);
            latestFrame = std::move(bytes);
            xSemaphoreGive(frameMutex);
            ++performance.frames;
            if (firstFrame) {
                ESP_LOGI("usc-ui", "First frame: render %u us; PPA %u us; encode %u us; stack %u bytes",
                         unsigned(performance.renderUs.load()), unsigned(performance.presentUs.load()),
                         unsigned(performance.encodeUs.load()), unsigned(uxTaskGetStackHighWaterMark(nullptr)));
                firstFrame = false;
            }
        }
        if (xTaskDelayUntil(&wake, pdMS_TO_TICKS(5)) == pdFALSE)
            vTaskDelay(1);
    }
}
} // namespace
extern "C" void app_main() {
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(board_p4_display_init());
    ESP_ERROR_CHECK(board_p4_touch_init());
    static usc::idf::Storage storage;
    static usc::idf::Factory hardware;
    factory = &hardware;
    uint64_t boot = (uint64_t(esp_random()) << 32) | esp_random();
    static usc::Application application(storage, hardware, boot);
    app = &application;
    std::string error;
    if (!app->begin(nowMs(), error)) {
        ESP_LOGE("usc", "Configuration: %s", error.c_str());
    }
    startupError = error;
    mutex = xSemaphoreCreateMutex();
    frameMutex = xSemaphoreCreateMutex();
    frameQueue = xQueueCreate(2, sizeof(FrameJob *));
    configASSERT(mutex && frameMutex && frameQueue);
    configASSERT(xTaskCreate(frameSender, "usc-frame", 6144, nullptr, 3, nullptr) == pdPASS);
    static usc::Screen displayScreen(*app);
    screen = &displayScreen;
    bool network = usc::idf::networkStart(app->config());
    if (!network) startupError += (startupError.empty() ? "" : " · ") + std::string("network_start");
    screen->attachWifi(usc::idf::wifiService());
    screen->attachSetup(usc::idf::mqttService(), usc::idf::discoveryService());
    httpd_config_t http = HTTPD_DEFAULT_CONFIG();
    http.uri_match_fn = httpd_uri_match_wildcard;
    http.max_uri_handlers = 8;
    http.stack_size = 12288;
    http.recv_wait_timeout = 5;
    http.send_wait_timeout = 5;
    httpd_handle_t server = nullptr;
    if (network && httpd_start(&server, &http) == ESP_OK) {
        httpd_uri_t get{};
        get.uri = "/*";
        get.method = HTTP_GET;
        get.handler = handler;
        httpd_register_uri_handler(server, &get);
        get.method = HTTP_POST;
        httpd_register_uri_handler(server, &get);
    }
    xTaskCreate(controls, "usc-control", 12288, nullptr, 8, nullptr);
    xTaskCreate(display, "usc-display", 12288, nullptr, 4, nullptr);
    if (error.empty() && network)
        esp_ota_mark_app_valid_cancel_rollback();
}
