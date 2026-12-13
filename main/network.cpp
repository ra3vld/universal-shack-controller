#include "network.hpp"
#include "legacy_network.hpp"
#include "wifi.hpp"
#include "setup_network.hpp"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_netif.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "esp_random.h"
#include "nvs.h"
#include "esp_crt_bundle.h"
#include "esp_websocket_client.h"
#include "mqtt_client.h"
#include "esp_http_client.h"
#include "esp_sntp.h"
#include "driver/uart.h"
#include "hud.hpp"
#include "hud_uart_tx.hpp"
#include "hud_uart_gate.hpp"
#include "bluetooth.hpp"
#include "driver/gpio.h"
#include "mdns.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"
#include <fcntl.h>
#include <cstring>
#include <memory>
namespace usc::idf {
namespace {
Configuration config;
QueueHandle_t incoming = nullptr, outgoing = nullptr;
int udp = -1;

std::string node;
esp_websocket_client_handle_t tci = nullptr;
ldg::TciProtocol radio;
SemaphoreHandle_t radioLock = nullptr;
SemaphoreHandle_t serialLock = nullptr;
pd3050::IspBridge rotatorIsp;
struct SerialLock {
    SerialLock() { xSemaphoreTake(serialLock, portMAX_DELAY); }
    ~SerialLock() { xSemaphoreGive(serialLock); }
};
bool subscribed = false;
TaskHandle_t networkTask = nullptr;
constexpr size_t UdpBufferSize = 8192;
struct SerialPeer {
    std::string id;
    uart_port_t port;
    bool ttl = false;
    uart_parity_t parity = UART_PARITY_DISABLE;
    uart_stop_bits_t stop = UART_STOP_BITS_1;
    forkrot::HudUartDecoder decoder;
    std::unique_ptr<forkrot::HudUartTx> tx;
    forkrot::HudUartGate gate;
    forkrot::HudLinkConfig link;
    int aux=-1;
    bool readyHigh=true;
};
std::vector<SerialPeer> serial;
Millis nowMs() {
    return esp_timer_get_time() / 1000;
}
bool enqueue(QueueHandle_t queue, std::string_view peer, std::string_view bytes) {
    if (!queue || bytes.size() > 32768)
        return false;
    auto *p = new (std::nothrow) Packet{std::string(peer), std::string(bytes)};
    if (!p)
        return false;
    if (xQueueSend(queue, &p, 0) == pdTRUE)
        return true;
    delete p;
    return false;
}
JsonVariantConst peerConfig(std::string_view id);
void mqttEvent(void *, esp_event_base_t, int32_t id, void *value) {
    auto *e = static_cast<esp_mqtt_event_handle_t>(value);
    static std::string payload, peer;
    static int expected = 0;
    static bool retained=false;static Millis received=0;
    if (id == MQTT_EVENT_CONNECTED) {
        std::string topic = "usc/" + node + "/in/+";
        esp_mqtt_client_subscribe(e->client, topic.c_str(), 1);
        esp_mqtt_client_subscribe(e->client,("usc/"+node+"/ha/+/set/+").c_str(),0);
        esp_mqtt_client_subscribe(e->client,"homeassistant/status",0);
        esp_mqtt_client_subscribe(e->client,("homeassistant/+/usc_"+node+"/+/config").c_str(),1);
        esp_mqtt_client_enqueue(e->client,("usc/"+node+"/availability").c_str(),"online",6,1,true,false);
        for (auto p : config.network["peers"].as<JsonArrayConst>())
            if (std::string_view(p["transport"] | "") == "ldg_mqtt") {
                std::string t = std::string(p["baseTopic"] | "") + "/state";
                esp_mqtt_client_subscribe(e->client, t.c_str(), 1);
            }
    }
    if (id != MQTT_EVENT_DATA)
        return;
    if (e->current_data_offset == 0 && e->data_len == e->total_data_len && e->data_len >= 21 &&
        std::string_view(e->topic, e->topic_len).starts_with("g5500/hud/") &&
        std::string_view(e->data, e->data_len).starts_with("HUD")) {
        uint64_t source = 0;
        for (unsigned i = 0; i < 8; ++i)
            source |= uint64_t(uint8_t(e->data[5 + i])) << (8 * i);
        for (auto d : config.devices.as<JsonArrayConst>())
            if (std::string_view(d["driver"] | "") == "g5500_hud") {
                uint64_t expected = 0;
                if (decodeEpoch(d["node"], expected) && source == expected)
                    enqueue(incoming, d["peer"] | "", std::string_view(e->data, e->data_len));
            }
        return;
    }
    if (e->current_data_offset == 0) {
        payload.clear();
        peer.clear();
        expected = e->total_data_len;
        if (expected > 32768)
            return;
        std::string topic(e->topic, e->topic_len), prefix = "usc/" + node + "/in/";
        retained=e->retain;received=nowMs();
        if(topic=="homeassistant/status"||topic.starts_with("usc/"+node+"/ha/")||
           (topic.starts_with("homeassistant/")&&topic.find("/usc_"+node+"/")!=topic.npos))peer="ha:"+topic;
        else if (topic.starts_with(prefix))
            peer = topic.substr(prefix.size());
        else
            for (auto p : config.network["peers"].as<JsonArrayConst>())
                if (topic == std::string(p["baseTopic"] | "") + "/state")
                    peer = p["id"] | "";
    }
    if (!peer.empty() && !peer.starts_with("ha:")) {
        if(retained){peer.clear();return;}
        auto p = peerConfig(peer);
        std::string t = p["transport"] | "";
        if (p.isNull() || (t != "mqtt" && t != "ldg_mqtt"))
            peer.clear();
    }
    if (peer.empty() || int(payload.size()) != e->current_data_offset || e->data_len < 0 ||
        int(payload.size()) + e->data_len > expected) {
        peer.clear();
        return;
    }
    payload.append(e->data, e->data_len);
    if (int(payload.size()) == expected) {
        if(peer.starts_with("ha:")){JsonDocument d;d["payload"]=payload;d["retained"]=retained;d["received"]=received;std::string data;serializeJson(d,data);enqueue(incoming,peer,data);}
        else enqueue(incoming, peer, payload);
        peer.clear();
    }
}
void tciEvent(void *, esp_event_base_t, int32_t id, void *data) {
    auto *e = static_cast<esp_websocket_event_data_t *>(data);
    xSemaphoreTake(radioLock, portMAX_DELAY);
    if (id == WEBSOCKET_EVENT_CONNECTED) {
        radio.connect(config.network["tciReceiver"] | 0u, nowMs());
        subscribed = false;
    } else if (id == WEBSOCKET_EVENT_DISCONNECTED || id == WEBSOCKET_EVENT_ERROR) {
        radio.disconnect(true, "tci_disconnected");
        subscribed = false;
    } else if (id == WEBSOCKET_EVENT_DATA) {
        if (e->op_code == 1 || e->op_code == 0)
            radio.feed(reinterpret_cast<const uint8_t *>(e->data_ptr), e->data_len, nowMs());
        else if (e->op_code == 9 || e->op_code == 10)
            radio.heartbeat(nowMs());
    }
    xSemaphoreGive(radioLock);
}
JsonVariantConst peerConfig(std::string_view id) {
    for (auto p : config.network["peers"].as<JsonArrayConst>())
        if (id == (p["id"] | ""))
            return p;
    return {};
}
void legacyHttp(JsonVariantConst peer, const Packet &packet) {
    JsonDocument command;
    if (deserializeJson(command, packet.data))
        return;
    std::string type = command["type"] | "", operation = command["operation"] | "";
    bool write = type == "ldg_command";
    if (type != "ldg_query" && !write)
        return;
    if (write && int32_t((command["expires"] | 0u) - nowMs()) <= 0)
        return;
    std::string base = peer["url"] | "",
                url = base + (write ? "/api/command/" + operation : "/api/status"),
                user = peer["username"] | "", password = peer["password"] | "";
    esp_http_client_config_t cfg{};
    cfg.url = url.c_str();
    cfg.username = user.c_str();
    cfg.password = password.c_str();
    cfg.auth_type = HTTP_AUTH_TYPE_BASIC;
    cfg.timeout_ms = 1000;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.buffer_size = 1024;
    auto client = esp_http_client_init(&cfg);
    if (!client)
        return;
    if (write)
        esp_http_client_set_method(client, HTTP_METHOD_POST);
    bool ok = esp_http_client_open(client, 0) == ESP_OK;
    if (ok)
        esp_http_client_fetch_headers(client);
    std::string bytes;
    char chunk[1024];
    while (ok && bytes.size() < 16384) {
        int n = esp_http_client_read(client, chunk, sizeof chunk);
        if (n < 0) {
            ok = false;
            break;
        }
        if (n == 0)
            break;
        bytes.append(chunk, n);
    }
    if (ok && !write && esp_http_client_get_status_code(client) == 200 &&
        esp_http_client_is_complete_data_received(client))
        enqueue(incoming, packet.peer, bytes);
    esp_http_client_cleanup(client);
}
void worker(void *buffer) {
    std::unique_ptr<char[]> bytes(static_cast<char *>(buffer));
    ESP_LOGI("usc-network", "Worker started; stack headroom: %u bytes",
             unsigned(uxTaskGetStackHighWaterMark(nullptr)));
    for (;;) {
        legacyPoll(bytes.get(),UdpBufferSize,[](std::string_view peer,std::string_view data){enqueue(incoming,peer,data);});
        bluetoothPoll([](std::string_view peer,std::string_view data){enqueue(incoming,peer,data);});
        for (auto &peer : serial) {
            SerialLock lock;
            rotatorIsp.service(nowMs());
            if (rotatorIsp.owns(peer.port)) continue;
            size_t available=0;uart_get_tx_buffer_free_size(peer.port,&available);
            const bool ready=peer.aux<0||bool(gpio_get_level(gpio_num_t(peer.aux)))==peer.readyHigh;
            peer.gate.service(nowMs(),peer.link,peer.aux>=0,ready,std::min(available,size_t(256)),*peer.tx,[&](const uint8_t *data,size_t size){return size_t(std::max(0,uart_write_bytes(peer.port,data,size)));});
            uint8_t input[256], decoded[forkrot::HUD_FRAME_MAX];
            int count = uart_read_bytes(peer.port, input, sizeof input, 0);
            for (int i = 0; i < count; ++i) {
                auto size = peer.decoder.feed(input[i], decoded, sizeof decoded);
                if (size)
                    enqueue(incoming, peer.id, {reinterpret_cast<char *>(decoded), size});
            }
        }
        sockaddr_in from{};
        socklen_t size = sizeof from;
        int n = udp >= 0 ? recvfrom(udp, bytes.get(), UdpBufferSize, 0,
                                    reinterpret_cast<sockaddr *>(&from), &size)
                         : -1;
        if (n > 0) {
            auto reply = discoveryReply(std::string_view(bytes.get(), n));
            if (!reply.empty())
                sendto(udp, reply.data(), reply.size(), 0, reinterpret_cast<sockaddr *>(&from),
                       size);
            for (auto p : config.network["peers"].as<JsonArrayConst>())
                if (std::string_view(p["transport"] | "udp") == "udp" &&
                    inet_addr(p["host"] | "") == from.sin_addr.s_addr &&
                    ntohs(from.sin_port) == (p["port"] | 4535u)) {
                    std::string_view raw(bytes.get(), n);
                    if (n >= 4 && raw.substr(0, 3) == "HUD")
                        enqueue(incoming, p["id"] | "", raw);
                    else {
                        JsonDocument d;
                        if (!deserializeJson(d, bytes.get(), n)) {
                            std::string key = p["key"] | "";
                            if (key.size() >= 16 && key == (d["key"] | ""))
                                enqueue(incoming, p["id"] | "", raw);
                        }
                    }
                }
        }
        Packet *packet = nullptr;
        if (xQueueReceive(outgoing, &packet, pdMS_TO_TICKS(10)) == pdTRUE) {
            if(packet->peer=="n1mm:report"){legacyReport(packet->data);delete packet;continue;}
            if(bluetoothSend(packet->peer,packet->data)){delete packet;continue;}
            if (legacySend(packet->peer,packet->data)) { delete packet; continue; }
            if(packet->peer.starts_with("ha:")) {
                const auto topic=packet->peer.substr(3);
                mqttPublish(topic,packet->data,1,topic.ends_with("/config")||topic.ends_with("/state"));
                delete packet;continue;
            }
            auto p = peerConfig(packet->peer);
            if (!p.isNull()) {
                std::string transport = p["transport"] | "udp";
                if (transport == "ldg_http")
                    legacyHttp(p, *packet);
                else if (transport == "ldg_mqtt") {
                    JsonDocument d;
                    if (mqttService().status().connected && !deserializeJson(d, packet->data) &&
                        std::string_view(d["type"] | "") == "ldg_command" &&
                        int32_t((d["expires"] | 0u) - nowMs()) > 0) {
                        std::string topic = std::string(p["baseTopic"] | "") + "/command",
                                    operation = d["operation"] | "";
                        JsonDocument command;
                        command["command"] = operation;
                        std::string payload;
                        serializeJson(command, payload);
                        mqttPublish(topic, payload, 0, false);
                    }
                } else if (transport == "uart" || transport == "rs485") {
                    SerialLock lock;
                    for(auto &link:serial)if(link.id==packet->peer && !rotatorIsp.owns(link.port))
                        link.tx->enqueue(reinterpret_cast<const uint8_t *>(packet->data.data()),packet->data.size());
                } else if (transport == "mqtt") {
                    if (mqttService().status().connected) {
                        std::string topic = "usc/" + packet->peer + "/in/" + node;
                        if (packet->data.size() >= 21 && packet->data.starts_with("HUD")) {
                            uint64_t target = 0;
                            for (unsigned i = 0; i < 8; ++i)
                                target |= uint64_t(uint8_t(packet->data[13 + i])) << (8 * i);
                            char name[64];
                            snprintf(name, sizeof name, "g5500/hud/%012llx/rx",
                                     static_cast<unsigned long long>(target));
                            topic = name;
                        }
                        mqttPublish(topic, packet->data, 1, false);
                    }
                } else if (udp >= 0) {
                    std::string payload = packet->data;
                    if (payload.starts_with("{")) {
                        JsonDocument d;
                        if (!deserializeJson(d, payload)) {
                            d["key"] = p["key"] | "";
                            payload.clear();
                            serializeJson(d, payload);
                        }
                    }
                    sockaddr_in destination{};
                    destination.sin_family = AF_INET;
                    destination.sin_addr.s_addr = inet_addr(p["host"] | "");
                    destination.sin_port = htons(p["port"] | 4535u);
                    if (payload.size() <= 8192)
                        sendto(udp, payload.data(), payload.size(), 0,
                               reinterpret_cast<sockaddr *>(&destination), sizeof destination);
                }
            }
            delete packet;
        }
        if (tci) {
            xSemaphoreTake(radioLock, portMAX_DELAY);
            bool query = radio.initialized() && !subscribed;
            unsigned count = radio.receiverCount();
            if (query)
                subscribed = true;
            xSemaphoreGive(radioLock);
            if (query) {
                char query[160];
                unsigned receiver = config.network["tciReceiver"] | 0u;
                snprintf(
                    query, sizeof query,
                    "vfo:%u,0;vfo:%u,1;split_enable:%u;xit_enable:%u;xit_offset:%u;modulation:%u;",
                    receiver, receiver, receiver, receiver, receiver, receiver);
                esp_websocket_client_send_text(tci, query, strlen(query), pdMS_TO_TICKS(500));
                for (unsigned i = 0; i < count; ++i) {
                    snprintf(query, sizeof query, "trx:%u;tune:%u;", i, i);
                    esp_websocket_client_send_text(tci, query, strlen(query), pdMS_TO_TICKS(500));
                }
            }
        }
    }
}
} // namespace
bool networkStart(const Configuration &c) {
    config = c;
    incoming = xQueueCreate(16, sizeof(Packet *));
    outgoing = xQueueCreate(16, sizeof(Packet *));
    radioLock = xSemaphoreCreateMutex();
    serialLock = xSemaphoreCreateMutex();
    if (!incoming || !outgoing || !radioLock || !serialLock)
        return false;
    node = networkNode(config);
    if (!wifiStart(config.network))
        return false;
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0,"pool.ntp.org");
    esp_sntp_setservername(1,"time.cloudflare.com");
    esp_sntp_init();
    mdns_init();
    mdns_hostname_set(node.c_str());
    mdns_instance_name_set("Universal Shack Controller");
    mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0);
    udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (udp >= 0) {
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(config.network["udpPort"] | 4535u);
        addr.sin_addr.s_addr = INADDR_ANY;
        if (bind(udp, reinterpret_cast<sockaddr *>(&addr), sizeof addr) != 0) {
            close(udp);
            udp = -1;
        } else
            fcntl(udp, F_SETFL, O_NONBLOCK);
    }
    for (auto p : config.network["peers"].as<JsonArrayConst>()) {
        std::string transport = p["transport"] | "";
        if (transport != "uart" && transport != "rs485")
            continue;
        auto port = uart_port_t(p["uart"].as<unsigned>());
        uart_config_t uart{};
        uart.baud_rate = p["baud"] | 115200u;
        uart.data_bits = UART_DATA_8_BITS;
        uart.stop_bits = (p["stopBits"]|1u)==2?UART_STOP_BITS_2:UART_STOP_BITS_1;
        const unsigned parity=p["parity"]|0u;uart.parity=parity==1?UART_PARITY_EVEN:parity==2?UART_PARITY_ODD:UART_PARITY_DISABLE;
        uart.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
        uart.source_clk = UART_SCLK_DEFAULT;
        if (uart_param_config(port, &uart) != ESP_OK ||
            uart_set_pin(port, p["tx"], p["rx"],
                         transport == "rs485" ? p["de"].as<int>() : UART_PIN_NO_CHANGE,
                         UART_PIN_NO_CHANGE) != ESP_OK ||
            uart_driver_install(port, 2048, 2048, 0, nullptr, 0) != ESP_OK)
            return false;
        if (transport == "rs485" && uart_set_mode(port, UART_MODE_RS485_HALF_DUPLEX) != ESP_OK)
            return false;
        SerialPeer link;link.id=p["id"]|"";link.port=port;link.tx=std::make_unique<forkrot::HudUartTx>();
        link.ttl = transport == "uart";
        link.parity = uart.parity;
        link.stop = uart.stop_bits;
        link.aux=p["aux"]|-1;link.readyHigh=p["readyHigh"]|true;link.link.baud=p["baud"]|115200u;link.link.intervalMs=p["intervalMs"]|100u;link.link.frameBits=9+(parity!=0)+(p["stopBits"]|1u);
        link.tx->setPaced(link.aux>=0||link.link.paced());
        if(link.aux>=0)gpio_set_direction(gpio_num_t(link.aux),GPIO_MODE_INPUT);
        serial.push_back(std::move(link));
    }
    if (!legacyStart(config) || !bluetoothStart(config)) return false;
    if (!setupNetworkStart(config, mqttEvent))
        return false;
    std::string tciUri = config.network["tciUri"] | "";
    if (!tciUri.empty()) {
        esp_websocket_client_config_t cfg{};
        cfg.uri = tciUri.c_str();
        cfg.buffer_size = 1024;
        cfg.network_timeout_ms = 3000;
        cfg.reconnect_timeout_ms = 2000;
        cfg.ping_interval_sec = 1;
        cfg.pingpong_timeout_sec = 3;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        tci = esp_websocket_client_init(&cfg);
        if (tci) {
            esp_websocket_register_events(tci, WEBSOCKET_EVENT_ANY, tciEvent, nullptr);
            esp_websocket_client_start(tci);
        }
    }
    auto buffer = std::unique_ptr<char[]>(new (std::nothrow) char[UdpBufferSize]);
    if (!buffer || xTaskCreate(worker, "usc-network", 6144, buffer.get(), 3, &networkTask) != pdPASS)
        return false;
    buffer.release();
    return true;
}
bool rotatorIspActive() {
    if (!serialLock) return false;
    SerialLock lock;
    return rotatorIsp.active();
}
pd3050::Reply rotatorIspRequest(std::string_view command) {
    if (!networkTask) return pd3050::error(503, "Сетевой UART недоступен.");
    SerialLock lock;
    if (command == "ports") {
        pd3050::Reply reply;
        for (const auto &peer : serial) {
            if (!peer.ttl || peer.id.size() + 1 >= sizeof reply.text - reply.size) continue;
            std::memcpy(reply.text + reply.size, peer.id.data(), peer.id.size());
            reply.size += peer.id.size();
            reply.text[reply.size++] = '\n';
        }
        return reply;
    }
    if (command.starts_with("open ")) {
        for (auto &peer : serial) {
            if (!peer.ttl || peer.id != command.substr(5)) continue;
            const auto reply = rotatorIsp.open(peer.port, peer.link.baud, peer.parity, peer.stop, nowMs());
            if (reply.status == 200) {
                peer.decoder.clear();
                peer.tx->~HudUartTx();
                new (peer.tx.get()) forkrot::HudUartTx();
                peer.tx->setPaced(peer.aux >= 0 || peer.link.paced());
                peer.gate = {};
            }
            return reply;
        }
        return pd3050::error(409, "Выберите настроенное TTL UART-устройство.");
    }
    return rotatorIsp.request(command, nowMs());
}
bool networkSend(std::string_view peer, std::string_view data) {
    if (serialLock) {
        SerialLock lock;
        for (const auto &link : serial)
            if (link.id == peer && rotatorIsp.owns(link.port)) return false;
    }
    return enqueue(outgoing, peer, data);
}
unsigned networkStackFree() {
    return networkTask ? unsigned(uxTaskGetStackHighWaterMark(networkTask)) : 0;
}
bool networkReceive(Packet &packet) {
    Packet *p = nullptr;
    if (!incoming)
        return false;
    if (xQueueReceive(incoming, &p, 0) != pdTRUE)
        return false;
    packet = std::move(*p);
    delete p;
    return true;
}
ldg::RadioState radioState(Millis now) {
    if (!radioLock)
        return {};
    xSemaphoreTake(radioLock, portMAX_DELAY);
    auto state = radio.snapshot(now);
    xSemaphoreGive(radioLock);
    state.provider =
        config.network["tciUri"].isNull() ? ldg::RadioProvider::None : ldg::RadioProvider::Tci;
    return state;
}
std::string apiPassword() {
    return config.network["password"] | "";
}
} // namespace usc::idf
