// SPDX-License-Identifier: GPL-3.0-or-later
#include "usb_api.hpp"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "mbedtls/sha256.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <array>
#include <cstring>
namespace usc::idf {
namespace {
UsbHandler handler;
std::string digest(const std::vector<uint8_t> &bytes) {
    std::array<unsigned char, 32> hash{};
    mbedtls_sha256(bytes.data(), bytes.size(), hash.data(), 0);
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    for (auto b : hash) { out += digits[b >> 4]; out += digits[b & 15]; }
    return out;
}
bool writeAll(const void *data, size_t length) {
    auto *p = static_cast<const uint8_t *>(data);
    while (length) {
        auto size = std::min(length, size_t(1024));
        int n = usb_serial_jtag_write_bytes(p, size, pdMS_TO_TICKS(500));
        if (n <= 0) return false;
        p += n; length -= n;
        taskYIELD();
    }
    return true;
}
bool reply(std::string_view id, const UsbReply &r) {
    auto header = encodeUsbResponse(id, r.status, r.body, r.binary ? r.binary->size() : 0,
                                    r.binary ? digest(*r.binary) : std::string());
    return writeAll(header.data(), header.size()) &&
        (!r.binary || (writeAll(r.binary->data(), r.binary->size()) && writeAll("\n", 1)));
}
void worker(void *) {
    UsbLineReader parser;
    std::array<uint8_t, 512> buffer{};
    size_t pos = 0, size = 0;
    int64_t lastByte = 0;
    const auto read = [&](void *out, size_t count) -> int {
        if (pos == size) {
            int n = usb_serial_jtag_read_bytes(buffer.data(), buffer.size(), pdMS_TO_TICKS(50));
            if (n <= 0) return 0;
            pos = 0; size = n;
        }
        auto n = std::min(count, size - pos);
        memcpy(out, buffer.data() + pos, n); pos += n;
        return int(n);
    };
    for (;;) {
        char c;
        if (!read(&c, 1)) {
            if (!parser.empty() && esp_timer_get_time() - lastByte > 2000000) {
                parser.reset(); reply({}, {408, "{\"error\":\"request_timeout\"}"});
            }
            continue;
        }
        lastByte = esp_timer_get_time();
        if (!parser.push(c)) continue;
        if (parser.empty()) { parser.reset(); continue; }
        UsbRequest request;
        std::string error;
        if (parser.overflow() || !decodeUsbRequest(parser.line(), request, error)) {
            reply({}, {400, "{\"error\":\"invalid_usb_request\"}"}); parser.reset(); continue;
        }
        parser.reset();
        // Once a client starts a framed session, logs must not corrupt binary replies.
        // После начала сессии журнал не должен попадать внутрь бинарных ответов.
        esp_log_level_set("*", ESP_LOG_NONE);
        size_t remaining = request.bytes;
        int64_t progress = esp_timer_get_time();
        bool announced = false;
        size_t window = 0;
        const UsbRead payload = [&](void *out, size_t count) -> int {
            while (remaining) {
                if (!announced || window == 1024) {
                    auto body = std::string("{\"upload\":\"") + (announced ? "continue" : "ready") +
                        "\",\"chunkBytes\":1024,\"received\":" + std::to_string(request.bytes - remaining) + "}";
                    if (!reply(request.id, {100, body})) return -1;
                    announced = true; window = 0; progress = esp_timer_get_time();
                }
                int n = read(out, std::min({count, remaining, size_t(1024) - window}));
                if (n > 0) { remaining -= n; window += n; progress = esp_timer_get_time(); return n; }
                if (esp_timer_get_time() - progress > 2000000) return -1;
            }
            return 0;
        };
        auto response = handler(request, payload);
        // The sender waits for READY and each 1 KiB acknowledgement, so flash
        // erase/write cannot overflow the interrupt driver's bounded RX ring.
        // Отправитель ждёт READY и подтверждение каждого КиБ: RX не переполняется.
        if (remaining && announced) {
            const auto until = esp_timer_get_time() + 100000;
            std::array<uint8_t, 128> discard{};
            while (esp_timer_get_time() < until && read(discard.data(), discard.size()) > 0) {}
            pos = size; parser.reset();
        }
        reply(request.id, response);
        if (response.restart) {
            usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(500));
            vTaskDelay(pdMS_TO_TICKS(200)); esp_restart();
        }
    }
}
} // namespace
bool usbApiStart(UsbHandler callback) {
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t config{};
        config.tx_buffer_size = 4096; config.rx_buffer_size = 4096;
        if (usb_serial_jtag_driver_install(&config) != ESP_OK) return false;
    }
    handler = std::move(callback);
    return xTaskCreatePinnedToCore(worker, "usc-usb", 12288, nullptr, 2, nullptr, 0) == pdPASS;
}
} // namespace usc::idf
