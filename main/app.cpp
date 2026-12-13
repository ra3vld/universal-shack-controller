#include "platform.hpp"
#include "network.hpp"
#include "wifi.hpp"
#include "setup_network.hpp"
#include "usc/screen.hpp"
#include "usc/frame.hpp"
#include "web_assets.hpp"
#include "pd3050_installer_page.hpp"
#include "usb_api.hpp"
#include "remote_api.hpp"
#include "firmware.hpp"
#include "bluetooth.hpp"
#include "mbedtls/sha256.h"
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
#include "lwip/sockets.h"
#include <atomic>
#include <array>
#include <charconv>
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
SemaphoreHandle_t imageSlots = nullptr;
SemaphoreHandle_t encoderMutex = nullptr;
FrameStream imageStream;
bool previousImage = false;
uint32_t imageRevision = 0;
using Frame = FrameBytes;
std::shared_ptr<const PublishedFrame> latestFrame;
std::atomic<bool> snapshotRequested{true};
struct FrameJob {
    httpd_req_t *request;
    Frame bytes;
    std::shared_ptr<const PublishedFrame> source;
    bool stream = false;
    bool continuous = false;
    uint32_t base = 0;
    int64_t queuedAt = 0;
    bool raw = false;
};
struct Performance {
    std::atomic<uint32_t> frames{0}, renderUs{0}, renderMaxUs{0}, waitMaxUs{0},
        presentUs{0}, encodeUs{0}, frameBytes{0}, imageWaitUs{0}, imageSendUs{0}, imageCompleteUs{0}, imageStage{0}, imageActive{0}, captureUs{0}, skippedSnapshots{0},displayStackFree{0},controlStackFree{0};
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
bool beginUpdate() {
    Lock lock;if(updating||app->setupEditing()||app->trial()||usc::idf::rotatorIspActive())return false;
    if(!app->runtime().readyForUpdate(nowMs()))return false;
    updating=true;screen->cancel(nowMs());app->runtime().shutdown(nowMs());return true;
}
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
    int nodelay = 1;
    setsockopt(httpd_req_to_sockfd(req), IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof nodelay);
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
Frame encodeImage(const PublishedFrame &f, bool stream, uint32_t base) {
    const auto started = esp_timer_get_time();
    Frame bytes;
    if (stream) {
        xSemaphoreTake(encoderMutex, portMAX_DELAY);
        auto frame = imageStream.publish(*f.pixels, f.width, f.height, f.sequence,
            f.sampledAt, f.pixels, previousImage && imageRevision == f.revision);
        bytes = frame->packet(base);
        imageRevision = f.revision; previousImage = true;
        xSemaphoreGive(encoderMutex);
    } else bytes = std::make_shared<const std::vector<uint8_t>>(encodeFrame(
        *f.pixels, f.width, f.height, f.sequence, f.sampledAt));
    performance.encodeUs = esp_timer_get_time() - started;
    performance.frameBytes = bytes->size();
    return bytes;
}
std::shared_ptr<const PublishedFrame> freshSnapshot(Millis requestedAt) {
    for (;;) {
        xSemaphoreTake(frameMutex, portMAX_DELAY);
        auto frame = latestFrame;
        xSemaphoreGive(frameMutex);
        if (frame && int32_t(frame->sampledAt - requestedAt) >= 0) return frame;
        snapshotRequested = true;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
// A stream keeps only the newest immutable frame; socket backpressure drops old samples.
// Поток хранит только свежий снимок; медленная сеть пропускает старые отсчёты.
void liveFrames(FrameJob &job) {
    int nodelay = 1;
    setsockopt(httpd_req_to_sockfd(job.request), IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof nodelay);
    httpd_resp_set_type(job.request, "application/x-usc-frames");
    httpd_resp_set_hdr(job.request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(job.request, "X-Content-Type-Options", "nosniff");
    uint32_t sent = 0;
    std::vector<uint8_t> wire;
    for (;;) {
        xSemaphoreTake(frameMutex, portMAX_DELAY);
        auto source = latestFrame;
        xSemaphoreGive(frameMutex);
        if (!source || source->sequence == sent) {
            snapshotRequested = true;
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        performance.imageStage = 1;
        auto bytes = encodeImage(*source, true, job.base);
        wire.resize(4 + bytes->size());
        for (unsigned i = 0; i < 4; ++i) wire[i] = uint32_t(bytes->size()) >> (i * 8);
        std::memcpy(wire.data() + 4, bytes->data(), bytes->size());
        performance.imageStage = 2;
        auto started = esp_timer_get_time();
        auto result = httpd_resp_send_chunk(job.request,
            reinterpret_cast<const char *>(wire.data()), wire.size());
        performance.imageSendUs = esp_timer_get_time() - started;
        if (result != ESP_OK) break;
        sent = source->sequence;
        if ((*bytes)[16] != 2) {
            job.base = 0;
            for (unsigned i = 0; i < 4; ++i) job.base |= uint32_t((*bytes)[8 + i]) << (i * 8);
        }
        performance.imageStage = 0;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
void frameSender(void *) {
    FrameJob *job = nullptr;
    for (;;) {
        if (xQueueReceive(frameQueue, &job, portMAX_DELAY) == pdTRUE) {
            ++performance.imageActive;
            performance.imageWaitUs = esp_timer_get_time() - job->queuedAt;
            if (job->source) {
                job->source.reset();
                job->source = freshSnapshot(Millis(job->queuedAt / 1000));
            }
            if (job->continuous) {
                job->source.reset();
                liveFrames(*job);
            }
            else {
                performance.imageStage = 1;
                if (!job->bytes && !job->raw) job->bytes = encodeImage(*job->source, job->stream, job->base);
                performance.imageStage = 2;
                auto started = esp_timer_get_time();
                const auto *data = job->raw ? reinterpret_cast<const uint8_t *>(job->source->pixels->data()) : job->bytes->data();
                const size_t size = job->raw ? job->source->pixels->size() * 2 : job->bytes->size();
                send(job->request, 200, {reinterpret_cast<const char *>(data), size}, "application/octet-stream");
                performance.imageSendUs = esp_timer_get_time() - started;
            }
            performance.imageStage = 3;
            auto completing = esp_timer_get_time();
            httpd_req_async_handler_complete(job->request);
            performance.imageCompleteUs = esp_timer_get_time() - completing;
            performance.imageStage = 0;
            --performance.imageActive;
            xSemaphoreGive(imageSlots);
            delete job;
        }
    }
}
esp_err_t sendFrame(httpd_req_t *req, Frame bytes,
                    std::shared_ptr<const PublishedFrame> source = {}, bool stream = false, uint32_t base = 0, bool continuous = false, bool raw = false) {
    if (!frameQueue || (!bytes && !source))
        return send(req, 503, "{\"error\":\"frame_unavailable\"}");
    auto *job = new (std::nothrow) FrameJob{nullptr, std::move(bytes), std::move(source), stream, continuous, base, esp_timer_get_time(), raw};
    if (!job)
        return send(req, 503, "{\"error\":\"frame_busy\"}");
    if (xSemaphoreTake(imageSlots, 0) != pdTRUE) {
        delete job;
        return send(req, 503, "{\"error\":\"frame_busy\"}");
    }
    if (httpd_req_async_handler_begin(req, &job->request) != ESP_OK) {
        xSemaphoreGive(imageSlots);
        delete job;
        return send(req, 503, "{\"error\":\"frame_busy\"}");
    }
    if (xQueueSend(frameQueue, &job, 0) != pdTRUE) {
        send(job->request, 503, "{\"error\":\"frame_busy\"}");
        httpd_req_async_handler_complete(job->request);
        xSemaphoreGive(imageSlots);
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
std::string wifiStatus() {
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
        return data;
    }
std::string performanceStatus() {
        JsonDocument d;
        d["now"] = nowMs();
        d["displayCore"] = 1;
        d["imageCore"] = 0;
        d["lcdFramebuffers"] = 2;
        d["alignedDrawBuffers"] = (uintptr_t(screen->pixels().data()) % 64) == 0;
#ifdef CONFIG_LV_USE_PPA
        d["lvglPpa"] = true;
#else
        d["lvglPpa"] = false;
#endif
        d["frames"] = performance.frames.load();
        d["renderUs"] = performance.renderUs.load();
        d["renderMaxUs"] = performance.renderMaxUs.load();
        d["lockWaitMaxUs"] = performance.waitMaxUs.load();
        d["presentUs"] = performance.presentUs.load();
        d["encodeUs"] = performance.encodeUs.load();
        d["frameBytes"] = performance.frameBytes.load();
        d["imageWaitUs"] = performance.imageWaitUs.load();
        d["imageSendUs"] = performance.imageSendUs.load();
        d["imageCompleteUs"] = performance.imageCompleteUs.load();
        d["imageStage"] = performance.imageStage.load();
        d["imagePriority"] = 2;
        d["displayPriority"] = 4;
        d["controlPriority"] = 8;
        d["imageWorkers"] = 2;
        d["networkStackFree"] = idf::networkStackFree();
        d["displayStackFree"]=performance.displayStackFree.load();
        d["controlStackFree"]=performance.controlStackFree.load();
        d["freeInternal"]=heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        d["minimumInternal"]=heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
        d["largestInternal"]=heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
        d["freePsram"]=heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        d["imageActive"] = performance.imageActive.load();
        d["snapshotBuffers"] = 4;
        d["captureUs"] = performance.captureUs.load();
        d["skippedSnapshots"] = performance.skippedSnapshots.load();
        char image[65];
        const auto *description = esp_app_get_description();
        for (unsigned i = 0; i < 32; ++i)
            snprintf(image + i * 2, 3, "%02x", description->app_elf_sha256[i]);
        d["image"] = image;
        std::string data;
        serializeJson(d, data);
        return data;
    }
esp_err_t handler(httpd_req_t *req) {
    std::string_view path(req->uri);
    path = path.substr(0, path.find('?'));
    if (req->method == HTTP_GET && (path == "/" || path == "/style.css" || path == "/app.js" || path == "/controls.js" || path == "/peripherals.js")) {
        const unsigned char *data = path == "/"            ? assets::index
                                    : path == "/style.css" ? assets::style
                                                           : path == "/controls.js" ? assets::controls : path == "/peripherals.js" ? assets::peripherals : assets::app;
        size_t size = path == "/"            ? sizeof assets::index
                      : path == "/style.css" ? sizeof assets::style
                                             : path == "/controls.js" ? sizeof assets::controls : path == "/peripherals.js" ? sizeof assets::peripherals : sizeof assets::app;
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        return send(req, 200, {reinterpret_cast<const char *>(data), size},
                    path == "/"            ? "text/html; charset=utf-8"
                    : path == "/style.css" ? "text/css"
                                           : "text/javascript");
    }
    if (req->method == HTTP_GET && path == "/pd3050") {
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        return send(req, 200, {reinterpret_cast<const char *>(pd3050::installerPage), sizeof pd3050::installerPage},
                    "text/html; charset=utf-8");
    }
    if (!authorized(req))
        return send(req, 403, "{\"error\":\"authentication_required\"}");
    if (path == "/api/pd3050-isp" && req->method == HTTP_POST) {
        if (header(req, "X-PD3050-ISP") != "1")
            return send(req, 403, "Доступ закрыт.", "text/plain; charset=utf-8");
        char body[256];
        if (!req->content_len || req->content_len > sizeof body)
            return send(req, 400, "Неверный размер команды.", "text/plain; charset=utf-8");
        size_t used = 0;
        while (used < req->content_len) {
            const int n = httpd_req_recv(req, body + used, req->content_len - used);
            if (n <= 0) return ESP_FAIL;
            used += n;
        }
        const std::string_view command(body, used);
        pd3050::Reply reply;
        {
            Lock lock;
            if (command.starts_with("open ") && (updating || app->setupEditing() || app->trial() ||
                !app->runtime().readyForUpdate(nowMs())))
                reply = pd3050::error(409, "Завершите движение, настройку или обновление пульта.");
            else
                reply = usc::idf::rotatorIspRequest(command);
        }
        return send(req, reply.status, {reply.text, reply.size}, "text/plain; charset=utf-8");
    }
    if (path == "/api/v1/restart" && req->method == HTTP_POST) {
        {
            Lock lock;
            if (usc::idf::rotatorIspActive())
                return send(req, 409, "{\"error\":\"rotator_isp_active\"}");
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
        // Keep OTA scratch space out of every ordinary HTTP request's stack frame.
        // Буфер OTA не должен занимать стек каждого обычного HTTP-запроса.
        constexpr size_t chunkSize = 4096;
        auto buffer = std::unique_ptr<char[]>(new (std::nothrow) char[chunkSize]);
        if (!buffer)
            return send(req, 503, "{\"error\":\"update_memory\"}");
        if(!beginUpdate())return send(req,409,"{\"error\":\"update_busy_or_motion\"}");
        esp_ota_handle_t update = 0;
        esp_err_t error = esp_ota_begin(partition, req->content_len, &update);
        size_t left = req->content_len;
        while (error == ESP_OK && left) {
            int n = httpd_req_recv(req, buffer.get(), std::min(left, chunkSize));
            if (n <= 0) {
                error = ESP_FAIL;
                break;
            }
            error = esp_ota_write(update, buffer.get(), n);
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
    if(path=="/api/v1/firmware") {
        Configuration active;{Lock lock;active=app->config();}
        const auto response=usc::idf::firmwareRequest(req->method==HTTP_GET?"GET":"POST",body,active);
        return send(req,response.status,response.body);
    }
    if (path == "/api/v1/wifi" && req->method == HTTP_GET)
        return send(req, 200, wifiStatus());

    if (path == "/api/v1/performance" && req->method == HTTP_GET)
        return send(req, 200, performanceStatus());
    if (path == "/api/v1/frame/stream" && req->method == HTTP_GET) {
        xSemaphoreTake(frameMutex, portMAX_DELAY);
        auto frame = latestFrame;
        xSemaphoreGive(frameMutex);
        return sendFrame(req, {}, std::move(frame), true, 0, true);
    }
    if (path == "/api/v1/frame" && req->method == HTTP_GET) {
        xSemaphoreTake(frameMutex, portMAX_DELAY);
        auto frame = latestFrame;
        xSemaphoreGive(frameMutex);
        if (!frame) return sendFrame(req, {});
        char query[96], value[16];
        if (httpd_req_get_url_query_str(req, query, sizeof query) == ESP_OK &&
            httpd_query_key_value(query, "base", value, sizeof value) == ESP_OK) {
            uint32_t base = 0;
            auto parsed = std::from_chars(value, value + strlen(value), base);
            if (parsed.ec != std::errc{} || *parsed.ptr)
                return send(req, 400, "{\"error\":\"invalid_frame_base\"}");
            return sendFrame(req, {}, std::move(frame), true, base);
        }
        return sendFrame(req, {}, std::move(frame));
    }
    if (path == "/api/v1/screen" && req->method == HTTP_GET) {
        xSemaphoreTake(frameMutex, portMAX_DELAY);
        auto frame = latestFrame;
        xSemaphoreGive(frameMutex);
        return sendFrame(req, {}, std::move(frame), false, 0, false, true);
    }
    if (path == "/api/v1/remote" && req->method == HTTP_POST) {
        Configuration active;
        { Lock lock; if (updating) return send(req,423,"{}"); active = app->config(); }
        const auto response = usc::idf::remoteRequest(active,body);
        return send(req,response.status,response.body);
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
usc::idf::UsbReply usbRequest(const UsbRequest &request, const usc::idf::UsbRead &read) {
    using usc::idf::UsbReply;
    const auto &path = request.path;
    const bool post = request.method == "POST";
    if (!post && path == "/api/v1/wifi") return {200, wifiStatus()};
    if (!post && path == "/api/v1/performance") return {200, performanceStatus()};
    if (!post && (path == "/api/v1/frame" || path == "/api/v1/screen" || path.starts_with("/api/v1/frame?base="))) {
        const auto at = nowMs();
        snapshotRequested = true;
        std::shared_ptr<const PublishedFrame> frame;
        do {
            xSemaphoreTake(frameMutex, portMAX_DELAY); frame = latestFrame; xSemaphoreGive(frameMutex);
            if (frame && int32_t(frame->sampledAt - at) >= 0) break;
            snapshotRequested = true;
            vTaskDelay(pdMS_TO_TICKS(5));
        } while (!elapsed(nowMs(), at, 1000));
        if (!frame || int32_t(frame->sampledAt - at) < 0)
            return {503, "{\"error\":\"frame_unavailable\"}"};
        if (path == "/api/v1/screen") {
            auto bytes = std::make_shared<std::vector<uint8_t>>(frame->pixels->size() * 2);
            memcpy(bytes->data(), frame->pixels->data(), bytes->size());
            return {200, "{\"width\":800,\"height\":480,\"format\":\"rgb565le\"}", bytes};
        }
        uint32_t base = 0;
        const bool delta = path.starts_with("/api/v1/frame?base=");
        if (delta) {
            const auto value = std::string_view(path).substr(19);
            const auto parsed = std::from_chars(value.data(), value.data()+value.size(), base);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data()+value.size())
                return {400, "{\"error\":\"invalid_frame_base\"}"};
        }
        return {200, "{\"format\":\"USF1\"}", encodeImage(*frame, delta, base)};
    }
    if (post && path == "/api/v1/ota") {
        const auto *partition = esp_ota_get_next_update_partition(nullptr);
        if (!partition || request.bytes < 1024 || request.bytes > partition->size)
            return {400, "{\"error\":\"image_size\"}"};
        auto buffer = std::unique_ptr<uint8_t[]>(new (std::nothrow) uint8_t[4096]);
        if (!buffer) return {503, "{\"error\":\"update_memory\"}"};
        if(!beginUpdate())return {409,"{\"error\":\"update_busy_or_motion\"}"};
        esp_ota_handle_t update = 0;
        auto error = esp_ota_begin(partition, request.bytes, &update);
        mbedtls_sha256_context hash;
        mbedtls_sha256_init(&hash); mbedtls_sha256_starts(&hash, 0);
        size_t left = request.bytes;
        while (error == ESP_OK && left) {
            int n = read(buffer.get(), std::min(left, size_t(4096)));
            if (n <= 0) { error = ESP_ERR_TIMEOUT; break; }
            mbedtls_sha256_update(&hash, buffer.get(), n);
            error = esp_ota_write(update, buffer.get(), n); left -= n;
        }
        std::array<unsigned char, 32> digest{};
        mbedtls_sha256_finish(&hash, digest.data()); mbedtls_sha256_free(&hash);
        constexpr char digits[] = "0123456789abcdef";
        std::string checksum;
        for (auto b : digest) { checksum += digits[b >> 4]; checksum += digits[b & 15]; }
        if (error == ESP_OK && checksum != request.sha256) error = ESP_ERR_INVALID_CRC;
        if (error == ESP_OK) error = esp_ota_end(update);
        else if (update) esp_ota_abort(update);
        if (error == ESP_OK) error = esp_ota_set_boot_partition(partition);
        if (error != ESP_OK) {
            Lock lock; updating = false;
            return {400, error == ESP_ERR_TIMEOUT ? "{\"error\":\"upload_timeout\"}" :
                error == ESP_ERR_INVALID_CRC ? "{\"error\":\"sha256_mismatch\"}" : "{\"error\":\"image_rejected\"}"};
        }
        return {200, "{\"result\":\"restarting\"}", {}, true};
    }
    if (post && path == "/api/v1/remote") {
        Configuration active;
        { Lock lock; if (updating) return {423,"{}"}; active = app->config(); }
        auto response = usc::idf::remoteRequest(active,request.body);
        return {response.status,std::move(response.body)};
    }
    if(path=="/api/v1/firmware") {
        Configuration active;{Lock lock;active=app->config();}
        auto response=usc::idf::firmwareRequest(post?"POST":"GET",request.body,active);
        return {response.status,std::move(response.body)};
    }
    Lock lock;
    if (updating && post) return {423, "{\"error\":\"updating\"}"};
    if (post && path == "/api/v1/restart") {
        screen->cancel(nowMs()); app->runtime().shutdown(nowMs()); updating = true;
        return {200, "{\"result\":\"restarting\"}", {}, true};
    }
    if (post && (path == "/api/v1/touch" || path == "/api/v1/page")) {
        JsonDocument d;
        if (deserializeJson(d, request.body)) return {400, "{\"error\":\"invalid_json\"}"};
        if (path.ends_with("touch")) {
            if (!d["x"].is<double>() || !d["y"].is<double>() || !d["down"].is<bool>() ||
                d["x"].as<double>() < 0 || d["x"].as<double>() >= 800 ||
                d["y"].as<double>() < 0 || d["y"].as<double>() >= 480)
                return {400, "{\"error\":\"touch_coordinates\"}"};
            screen->touch({d["healthy"] | true, d["down"] | false,
                {d["x"].as<double>(), d["y"].as<double>()}, nowMs(), 1});
        } else screen->page(d["index"] | 0u, nowMs());
        return {};
    }
    auto response = app->request(request.method, path, request.body, nowMs());
    return {response.status, std::move(response.body)};
}
void controls(void *) {
    Millis restartAt = 0;
    for (;;) {
        {
            Lock lock;
            if (!updating) {
                auto now = nowMs();
                if(idf::bluetoothDisconnected()) {
                    if(auto *device=app->runtime().find(idf::bluetoothTarget())){device->shutdown(now);if(auto *rotor=device->protocolRotator())rotor->protocol().resetSession();}
                    app->runtime().invalidateControl(idf::bluetoothTarget());
                }
                idf::Packet packet;
                for (unsigned n = 0; n < 8 && idf::networkReceive(packet); ++n) {
                    if(packet.peer.starts_with("legacy:spp:")&&!idf::bluetoothCurrent(packet.peer))continue;
                    if (packet.peer.starts_with("legacy:")) {
                        const auto response=app->request("POST","/api/v1/legacy",packet.data,now);
                        JsonDocument reply;deserializeJson(reply,response.body);
                        idf::networkSend(packet.peer,reply["reply"]|"");
                        continue;
                    }
                    if (factory->ingest(packet.peer, packet.data, app->runtime(), now))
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
                performance.controlStackFree=uxTaskGetStackHighWaterMark(nullptr);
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
    std::shared_ptr<const std::vector<uint16_t>> pixels;
    std::array<std::shared_ptr<std::vector<uint16_t>>, 4> snapshots;
    for (auto &buffer : snapshots) buffer = std::make_shared<std::vector<uint16_t>>(800 * 480);
    uint32_t revision = 0;
    bool firstFrame = true;
    Millis rendered = 0;
    Millis diagnosticsAt = 0;
    unsigned brightness=0;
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
            const unsigned requestedBrightness=app->brightness();
            if(brightness!=requestedBrightness){board_p4_set_brightness((requestedBrightness*255+50)/100);brightness=requestedBrightness;}
            if (!updating)
                screen->touch({read == ESP_OK, pressed, {double(x), double(y)}, now, 0});
            if (firstFrame || elapsed(now, rendered, 33)) {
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
                performance.displayStackFree=uxTaskGetStackHighWaterMark(nullptr);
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
            bool publish = false;
            // Capture only when a low-priority consumer is ready for another sample.
            // Снимок нужен только когда низкоприоритетный читатель готов к новому отсчёту.
            const bool requested = snapshotRequested.exchange(false);
            if (requested || !pixels) {
                publish = true;
                if (!pixels || revision != screen->frameRevision()) {
                    publish = false;
                    // Never wait for a network reader or allocate a raster in the display loop.
                    // Дисплей не ждёт сетевого читателя и не выделяет растр в цикле вывода.
                    for (auto &buffer : snapshots) if (buffer.use_count() == 1) {
                        auto captured = esp_timer_get_time();
                        std::memcpy(buffer->data(), screen->pixels().data(), buffer->size() * 2);
                        performance.captureUs = esp_timer_get_time() - captured;
                        pixels = buffer;
                        revision = screen->frameRevision();
                        publish = true;
                        break;
                    }
                    if (!publish) { ++performance.skippedSnapshots; snapshotRequested = true; }
                }
            }
            if (publish) {
                auto bytes = std::make_shared<PublishedFrame>();
                bytes->pixels = pixels; bytes->width = 800; bytes->height = 480;
                bytes->sequence = performance.frames.load() + 1; bytes->sampledAt = rendered;
                bytes->revision = revision;
                xSemaphoreTake(frameMutex, portMAX_DELAY);
                latestFrame = std::move(bytes);
                xSemaphoreGive(frameMutex);
            }
            ++performance.frames;
            if (firstFrame) {
                ESP_LOGI("usc-ui", "First frame: render %u us; PPA %u us; encode %u us; stack %u bytes",
                         unsigned(performance.renderUs.load()), unsigned(performance.presentUs.load()),
                         unsigned(performance.encodeUs.load()), unsigned(uxTaskGetStackHighWaterMark(nullptr)));
                firstFrame = false;
            }
        }
        if (xTaskDelayUntil(&wake, pdMS_TO_TICKS(5)) == pdFALSE) {
            // Yield after a slow frame; do not accumulate catch-up polls.
            // Уступить CPU после медленного кадра без опросов вдогонку.
            vTaskDelay(1);
            wake = xTaskGetTickCount();
        }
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
    imageSlots = xSemaphoreCreateCounting(2, 2);
    encoderMutex = xSemaphoreCreateMutex();
    configASSERT(mutex && frameMutex && frameQueue && encoderMutex && imageSlots);
    // Two bounded senders keep a slow snapshot client from blocking the live viewer.
    // Два передатчика не дают медленному клиенту снимков задерживать веб-просмотр.
    for (unsigned i = 0; i < 2; ++i)
        configASSERT(xTaskCreatePinnedToCore(frameSender, "usc-frame", 6144, nullptr, 2, nullptr, 0) == pdPASS);
    static usc::Screen displayScreen(*app);
    screen = &displayScreen;
    bool network = usc::idf::networkStart(app->config());
    if (!network) startupError += (startupError.empty() ? "" : " · ") + std::string("network_start");
    screen->attachWifi(usc::idf::wifiService());
    screen->attachSetup(usc::idf::mqttService(), usc::idf::discoveryService());
    httpd_config_t http = HTTPD_DEFAULT_CONFIG();
    http.uri_match_fn = httpd_uri_match_wildcard;
    http.max_uri_handlers = 8;
    // Browsers retain idle/preconnect sockets alongside the two image streams.
    // Браузеры держат свободные соединения рядом с двумя потоками изображений.
    http.max_open_sockets = 12;
    http.lru_purge_enable = true;
    http.stack_size = 12288;
    http.core_id = 0;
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
    if (!usc::idf::usbApiStart(usbRequest)) ESP_LOGE("usc", "USB API start failed");
    if(!usc::idf::firmwareStart({beginUpdate,[]{Lock lock;updating=false;},[]{esp_restart();}}))ESP_LOGE("usc","Firmware service start failed");
    xTaskCreatePinnedToCore(controls, "usc-control", 12288, nullptr, 8, nullptr, 0);
    xTaskCreatePinnedToCore(display, "usc-display", 12288, nullptr, 4, nullptr, 1);
    if (error.empty() && network)
        esp_ota_mark_app_valid_cancel_rollback();
}
