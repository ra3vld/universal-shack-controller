// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_network.hpp"
#include "usc/hud_scanner.hpp"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "mdns.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "esp_netif.h"
#include <fcntl.h>
#include <memory>
#include <algorithm>
namespace usc::idf {
uint64_t hudLocalNode() {
    uint8_t mac[6]{};
    esp_read_mac(mac, ESP_MAC_BASE);
    uint64_t node = 0;
    for (auto v : mac)
        node = (node << 8) | v;
    return node ? node : 1;
}
std::string networkNode(const Configuration &c) {
    std::string node = c.network["nodeId"] | "";
    if (!node.empty())
        return node;
    char name[32];
    snprintf(name, sizeof name, "usc-%012llx", static_cast<unsigned long long>(hudLocalNode()));
    return name;
}
namespace {
Millis nowMs() {
    return esp_timer_get_time() / 1000;
}
uint64_t wireId(const char *p) {
    uint64_t id = 0;
    for (unsigned i = 0; i < 8; ++i)
        id |= uint64_t(uint8_t(p[i])) << (i * 8);
    return id;
}
std::string hudTopic(uint64_t id) {
    char s[64];
    snprintf(s, sizeof s, "g5500/hud/%012llx/rx", static_cast<unsigned long long>(id));
    return s;
}
bool validId(std::string_view s) {
    return !s.empty() && s.size() <= 48 &&
           s.find_first_not_of(
               "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == s.npos;
}
class SetupNetwork final : public MqttService {
    SemaphoreHandle_t stateLock_ = nullptr, clientLock_ = nullptr;
    struct Lock {
        SemaphoreHandle_t m;
        explicit Lock(SemaphoreHandle_t m) : m(m) {
            xSemaphoreTake(m, portMAX_DELAY);
        }
        ~Lock() {
            xSemaphoreGive(m);
        }
    };
    struct Message {
        std::string topic, data;
        bool retained = false;
    };
    QueueHandle_t messages_ = nullptr;
    esp_mqtt_client_handle_t client_ = nullptr;
    struct EventContext {
        SetupNetwork *self;
        uint32_t generation;
    };
    std::unique_ptr<EventContext> eventContext_;
    uint32_t generation_ = 1, scanGeneration_ = 0, workerScanGeneration_ = 0;
    SearchTransport requestedTransport_ = SearchTransport::Udp;
    Kind requestedKind_ = Kind::Rotator;
    MqttReceiver receiver_ = nullptr;
    MqttSettings saved_, active_;
    MqttStatus mqttState_;
    DiscoveryStatus scanState_;
    std::shared_ptr<const Configuration> config_;
    std::string node_, uri_, fragment_, fragmentTopic_, nonce_, availabilityTopic_;
    bool fragmentRetained_ = false, apply_ = false, scanRequested_ = false;
    int fragmentExpected_ = 0, socket_ = -1;
    SearchTransport transport_ = SearchTransport::Udp;
    Kind kind_ = Kind::Rotator;
    Millis connectAt_ = 0, scanAt_ = 0;
    std::unique_ptr<HudScanner> hud_;
    void offer(DiscoveredDevice device) {
        Lock lock(stateLock_);
        if (!scanState_.scanning || workerScanGeneration_ != scanGeneration_ ||
            device.kind != kind_)
            return;
        mergeDiscovered(scanState_.devices, std::move(device));
        ++scanState_.revision;
    }
    std::string advertise(std::string_view packet) {
        std::shared_ptr<const Configuration> snapshot;
        { Lock lock(stateLock_); snapshot = config_; }
        return snapshot ? discoveryAdvertisement(*snapshot, node_, packet) : std::string{};
    }
    static void event(void *self, esp_event_base_t base, int32_t id, void *data) {
        auto &context = *static_cast<EventContext *>(self);
        {
            Lock lock(context.self->stateLock_);
            if (context.generation != context.self->generation_)
                return;
        }
        context.self->event(base, id, static_cast<esp_mqtt_event_handle_t>(data),
                            context.generation);
    }
    void event(esp_event_base_t base, int32_t id, esp_mqtt_event_handle_t e, uint32_t generation) {
        if (id == MQTT_EVENT_CONNECTED) {
            {
                Lock lock(stateLock_);
                if (generation != generation_)
                    return;
                mqttState_.connected = true;
                mqttState_.connecting = false;
                mqttState_.error.clear();
            }
            esp_mqtt_client_subscribe(e->client, "usc/discovery", 0);
            esp_mqtt_client_subscribe(e->client, ("usc/discovery/" + node_).c_str(), 0);
            esp_mqtt_client_subscribe(e->client, hudTopic(hudLocalNode()).c_str(), 0);
            esp_mqtt_client_subscribe(e->client, hudTopic(hudLocalNode() ^ 1u).c_str(), 0);
        } else if (id == MQTT_EVENT_DISCONNECTED) {
            Lock lock(stateLock_);
            if (generation != generation_)
                return;
            mqttState_.connected = false;
        } else if (id == MQTT_EVENT_ERROR) {
            Lock lock(stateLock_);
            if (generation != generation_)
                return;
            mqttState_.connected = false;
            if (active_.tls && e->error_handle &&
                (e->error_handle->esp_tls_last_esp_err || e->error_handle->esp_tls_stack_err))
                mqttState_.error = "mqtt_tls";
            else if (e->error_handle &&
                     e->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED &&
                     (e->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_BAD_USERNAME ||
                      e->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED))
                mqttState_.error = "mqtt_auth";
            else
                mqttState_.error = "mqtt_timeout";
            mqttState_.connecting = false;
        }
        if (id == MQTT_EVENT_DATA) {
            if (e->current_data_offset == 0) {
                fragment_.clear();
                fragmentTopic_.assign(e->topic, e->topic_len);
                fragmentExpected_ = e->total_data_len;
                fragmentRetained_ = e->retain;
            }
            if (fragmentExpected_ <= 8192 && fragmentExpected_ >= 0 && e->data_len >= 0 &&
                int(fragment_.size()) == e->current_data_offset &&
                int(fragment_.size()) + e->data_len <= fragmentExpected_) {
                fragment_.append(e->data, e->data_len);
                if (int(fragment_.size()) == fragmentExpected_) {
                    bool capture = fragmentTopic_ == "usc/discovery" ||
                                   fragmentTopic_ == "usc/discovery/" + node_;
                    {
                        Lock lock(stateLock_);
                        capture |= scanState_.scanning;
                    }
                    if (capture) {
                        auto *message = new (std::nothrow)
                            Message{fragmentTopic_, std::move(fragment_), fragmentRetained_};
                        if (message && xQueueSend(messages_, &message, 0) != pdTRUE)
                            delete message;
                    }
                }
            } else
                fragmentExpected_ = -1;
        }
        if (receiver_)
            receiver_(nullptr, base, id, e);
    }
    bool publish(std::string_view topic, std::string_view data, int qos, bool retained) {
        if (!clientLock_)
            return false;
        Lock lock(clientLock_);
        if (!client_ || data.size() > 32768)
            return false;
        {
            Lock state(stateLock_);
            if (!mqttState_.connected || !eventContext_ || eventContext_->generation != generation_)
                return false;
        }
        auto name = std::string(topic);
        return esp_mqtt_client_enqueue(client_, name.c_str(), data.data(), int(data.size()), qos,
                                       retained, false) >= 0;
    }
    void apply(MqttSettings settings, uint32_t generation) {
        Lock clientLock(clientLock_);
        if (client_) {
            esp_mqtt_client_stop(client_);
            esp_mqtt_client_destroy(client_);
            client_ = nullptr;
        }
        eventContext_.reset();
        if (settings.host.empty())
            return;
        eventContext_ = std::make_unique<EventContext>(EventContext{this, generation});
        uri_ = std::string(settings.tls ? "mqtts://" : "mqtt://") + settings.host + ":" +
               std::to_string(settings.port);
        esp_mqtt_client_config_t cfg{};
        cfg.broker.address.uri = uri_.c_str();
        cfg.credentials.client_id = node_.c_str();
        cfg.credentials.username = settings.user.c_str();
        cfg.credentials.authentication.password = settings.password.c_str();
        cfg.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
        availabilityTopic_="usc/"+node_+"/availability";
        cfg.session.last_will.topic=availabilityTopic_.c_str();cfg.session.last_will.msg="offline";
        cfg.session.last_will.msg_len=7;cfg.session.last_will.qos=1;cfg.session.last_will.retain=true;
        cfg.buffer.size = 4096;
        cfg.network.timeout_ms = 3000;
        client_ = esp_mqtt_client_init(&cfg);
        if (!client_ ||
            esp_mqtt_client_register_event(client_, MQTT_EVENT_ANY, event, eventContext_.get()) !=
                ESP_OK ||
            esp_mqtt_client_start(client_) != ESP_OK) {
            Lock lock(stateLock_);
            mqttState_.connecting = false;
            mqttState_.error = "mqtt_unavailable";
        }
    }
    bool sendUdp(const forkrot::HudEndpoint &e, const uint8_t *data, size_t count) {
        if (socket_ < 0)
            return false;
        sockaddr_in target{};
        target.sin_family = AF_INET;
        target.sin_addr.s_addr = e.address;
        target.sin_port = htons(e.port);
        return sendto(socket_, data, count, 0, reinterpret_cast<sockaddr *>(&target),
                      sizeof target) == int(count);
    }
    void startScan(SearchTransport transport, Kind kind, uint32_t generation) {
        transport_ = transport;
        kind_ = kind;
        workerScanGeneration_ = generation;
        if (socket_ >= 0) {
            close(socket_);
            socket_ = -1;
        }
        nonce_ = std::to_string(esp_random());
        scanAt_ = nowMs();
        hud_ = std::make_unique<HudScanner>(
            hudLocalNode() ^ 1u, uint64_t(esp_random()) << 32 | esp_random(),
            [this](const forkrot::HudEndpoint &e, const uint8_t *data, size_t size) {
                if (e.mqtt)
                    return publish("g5500/hud/discover",
                                   {reinterpret_cast<const char *>(data), size}, 0, false);
                return sendUdp(e, data, size);
            });
        JsonDocument request;
        request["v"] = 1;
        request["type"] = "discover";
        request["nonce"] = nonce_;
        request["sender"] = node_;
        std::string bytes;
        serializeJson(request, bytes);
        if (transport_ == SearchTransport::Mqtt) {
            {
                Lock lock(clientLock_);
                if (client_) {
                    esp_mqtt_client_subscribe(client_, "ldg/tuner/+/state", 0);
                    esp_mqtt_client_subscribe(client_, "homeassistant/+/+/+/config", 0);
                }
            }
            publish("usc/discovery", bytes, 0, false);
            if (kind_ == Kind::Rotator) {
                forkrot::HudEndpoint e;
                e.mqtt = true;
                hud_->scan(e, nowMs());
            }
        } else {
            socket_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (socket_ < 0) {
                Lock lock(stateLock_);
                scanState_.scanning = false;
                scanState_.error = "discovery_socket";
                ++scanState_.revision;
                return;
            }
            int yes = 1;
            setsockopt(socket_, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
            fcntl(socket_, F_SETFL, O_NONBLOCK);
            forkrot::HudEndpoint e;
            e.address = INADDR_BROADCAST;
            e.port = 4535;
            sendUdp(e, reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size());
            if (kind_ == Kind::Rotator) {
                e.port = 4534;
                hud_->scan(e, nowMs());
            }
            if (kind_ == Kind::Tuner)
                mdnsScan();
        }
    }
    void mdnsScan() {
        for (auto service : {"_http", "_https"}) {
            mdns_result_t *results = nullptr;
            if (mdns_query_ptr(service, "_tcp", 600, 8, &results) != ESP_OK)
                continue;
            for (auto *result = results; result; result = result->next) {
                bool active = false;
                {
                    Lock lock(stateLock_);
                    active = scanState_.scanning;
                }
                if (!active)
                    break;
                for (auto *address = result->addr; address; address = address->next) {
                    if (address->addr.type != ESP_IPADDR_TYPE_V4)
                        continue;
                    char ip[16];
                    snprintf(ip, sizeof ip, IPSTR, IP2STR(&address->addr.u_addr.ip4));
                    probeLdg(ip, result->port, result->hostname ? result->hostname : "LDG",
                             std::string_view(service) == "_https");
                    break;
                }
            }
            mdns_query_results_free(results);
        }
    }
    void probeLdg(const std::string &host, unsigned port, const std::string &name, bool tls) {
        std::string url = std::string(tls ? "https://" : "http://") + host + ":" +
                          std::to_string(port) + "/api/status";
        esp_http_client_config_t cfg{};
        cfg.url = url.c_str();
        cfg.timeout_ms = 600;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.buffer_size = 1024;
        auto client = esp_http_client_init(&cfg);
        if (!client)
            return;
        std::string body;
        bool ok = esp_http_client_open(client, 0) == ESP_OK;
        int status = 0;
        if (ok) {
            esp_http_client_fetch_headers(client);
            status = esp_http_client_get_status_code(client);
        }
        auto buffer = std::unique_ptr<char[]>(new (std::nothrow) char[1024]);
        while (ok && status == 200 && buffer && body.size() < 8192) {
            int n = esp_http_client_read(client, buffer.get(), 1024);
            if (n < 0) {
                ok = false;
                break;
            }
            if (!n)
                break;
            body.append(buffer.get(), n);
        }
        JsonDocument data;
        bool ldg = ok && status == 200 && !deserializeJson(data, body) &&
                   std::string_view(data["source"] | "") == "local" &&
                   data["meter_age_ms"].is<unsigned>();
        bool auth = ok && status == 401 &&
                    (name.find("ldg") != name.npos || name.find("tuner") != name.npos);
        if (ldg || auth) {
            DiscoveredDevice d;
            d.identity = "ldg:" + host + ":" + std::to_string(port);
            d.label = name;
            d.protocol = "ldg";
            d.kind = Kind::Tuner;
            d.host = host;
            d.port = port;
            d.authentication = auth;
            d.https = tls;
            offer(std::move(d));
        }
        esp_http_client_cleanup(client);
    }
    void consume(const std::string &packet, const std::string &host, unsigned port,
                 SearchTransport transport) {
        if (packet.size() >= 21 && packet.starts_with("HUD")) {
            if (!hud_)
                return;
            forkrot::HudEndpoint e;
            e.address = inet_addr(host.c_str());
            e.port = port;
            if (transport == SearchTransport::Mqtt)
                e = forkrot::HudEndpoint::mqttNode(wireId(packet.data() + 5));
            hud_->receive(e, reinterpret_cast<const uint8_t *>(packet.data()), packet.size(),
                          nowMs());
            for (auto *p = hud_->peers(); p; p = p->next.get())
                if (p->received) {
                    DiscoveredDevice d;
                    d.identity = "g5500:" + std::to_string(p->id);
                    d.label = p->label[0] ? p->label : p->state.name;
                    d.node = std::to_string(p->id);
                    d.protocol = "g5500";
                    d.kind = Kind::Rotator;
                    d.transport = transport;
                    d.port = p->endpoint.port;
                    if (transport == SearchTransport::Udp) {
                        in_addr a{};
                        a.s_addr = p->endpoint.address;
                        char text[16];
                        inet_ntop(AF_INET, &a, text, sizeof text);
                        d.host = text;
                    }
                    offer(std::move(d));
                }
            return;
        }
        for (auto &d : parseAdvertisement(packet, nonce_, node_, host, transport))
            offer(std::move(d));
    }
    void message(Message &m) {
        if (m.topic == "usc/discovery") {
            if (m.retained)
                return;
            JsonDocument request;
            if (deserializeJson(request, m.data))
                return;
            std::string sender = request["sender"] | "";
            if (!validId(sender) || sender == node_)
                return;
            auto reply = advertise(m.data);
            if (!reply.empty())
                publish("usc/discovery/" + sender, reply, 0, false);
            return;
        }
        if (m.topic.starts_with("usc/discovery/") || m.topic.starts_with("g5500/hud/")) {
            if (!m.retained)
                consume(m.data, "", 0, SearchTransport::Mqtt);
            return;
        }
        bool scanning = false;
        {
            Lock lock(stateLock_);
            scanning =
                scanState_.scanning && transport_ == SearchTransport::Mqtt && kind_ == Kind::Tuner;
        }
        if (!scanning)
            return;
        for (auto &d : parseLdgDiscovery(m.topic, m.data, m.retained))
            offer(std::move(d));
    }
    void loop() {
        ESP_LOGI("usc-setup", "Worker started; stack headroom: %u bytes",
                 unsigned(uxTaskGetStackHighWaterMark(nullptr)));
        auto bytes = std::unique_ptr<char[]>(new (std::nothrow) char[8192]);
        if (!bytes) {
            Lock lock(stateLock_);
            mqttState_.available = false;
            return;
        }
        for (;;) {
            bool apply = false, scan = false, active = false;
            MqttSettings settings;
            uint32_t generation = 0, scanGeneration = 0;
            SearchTransport scanTransport = SearchTransport::Udp;
            Kind scanKind = Kind::Rotator;
            {
                Lock lock(stateLock_);
                if (apply_) {
                    apply = true;
                    apply_ = false;
                    settings = active_;
                    generation = generation_;
                }
                scan = scanRequested_;
                scanRequested_ = false;
                scanGeneration = scanGeneration_;
                scanTransport = requestedTransport_;
                scanKind = requestedKind_;
                active = scanState_.scanning;
                if (mqttState_.connecting && elapsed(nowMs(), connectAt_, 15000)) {
                    mqttState_.connecting = false;
                    mqttState_.error = "mqtt_timeout";
                }
            }
            if (apply)
                this->apply(std::move(settings), generation);
            if (scan)
                startScan(scanTransport, scanKind, scanGeneration);
            Message *raw = nullptr;
            for (unsigned i = 0; i < 8 && xQueueReceive(messages_, &raw, 0) == pdTRUE; ++i) {
                std::unique_ptr<Message> m(raw);
                message(*m);
            }
            if (socket_ >= 0) {
                sockaddr_in from{};
                socklen_t length = sizeof from;
                int n = recvfrom(socket_, bytes.get(), 8192, 0, reinterpret_cast<sockaddr *>(&from),
                                 &length);
                if (n > 0) {
                    char host[16];
                    inet_ntop(AF_INET, &from.sin_addr, host, sizeof host);
                    consume(std::string(bytes.get(), n), host, ntohs(from.sin_port),
                            SearchTransport::Udp);
                }
            }
            if (active && elapsed(nowMs(), scanAt_, 5000)) {
                Lock lock(stateLock_);
                if (workerScanGeneration_ == scanGeneration_)
                    scanState_.scanning = false;
                ++scanState_.revision;
                ESP_LOGI("usc-setup", "Discovery complete: %u devices",
                         unsigned(scanState_.devices.size()));
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }

  public:
    void configuration(const Configuration &c) {
        if (!stateLock_) return;
        auto snapshot = std::make_shared<const Configuration>(c);
        Lock lock(stateLock_);
        config_ = std::move(snapshot);
    }
    bool start(const Configuration &c, MqttReceiver receiver) {
        config_ = std::make_shared<const Configuration>(c);
        node_ = networkNode(c);
        receiver_ = receiver;
        stateLock_ = xSemaphoreCreateMutex();
        clientLock_ = xSemaphoreCreateMutex();
        messages_ = xQueueCreate(16, sizeof(Message *));
        if (!stateLock_ || !clientLock_ || !messages_)
            return false;
        saved_ = active_ = decodeMqtt(c.network);
        apply_ = !saved_.host.empty();
        mqttState_.connecting = apply_;
        connectAt_ = nowMs();
        return xTaskCreate([](void *self) { static_cast<SetupNetwork *>(self)->loop(); },
                           "usc-setup-net", 8192, this, 3, nullptr) == pdPASS;
    }
    MqttStatus status() const override {
        if (!stateLock_) {
            MqttStatus s;
            s.available = false;
            return s;
        }
        Lock lock(stateLock_);
        return mqttState_;
    }
    DiscoveryStatus discoveryStatus() const {
        if (!stateLock_)
            return {};
        Lock lock(stateLock_);
        return scanState_;
    }
    bool connect(const MqttSettings &s, std::string &error) override {
        error = validateMqtt(s);
        if (!error.empty())
            return false;
        if (!stateLock_) {
            error = "mqtt_unavailable";
            return false;
        }
        Lock lock(stateLock_);
        active_ = s;
        ++generation_;
        apply_ = true;
        connectAt_ = nowMs();
        mqttState_.connected = false;
        mqttState_.connecting = true;
        mqttState_.error.clear();
        return true;
    }
    void cancel() override {
        if (!stateLock_)
            return;
        Lock lock(stateLock_);
        active_ = saved_;
        ++generation_;
        apply_ = true;
        mqttState_.connected = false;
        mqttState_.connecting = !saved_.host.empty();
        mqttState_.error.clear();
        connectAt_ = nowMs();
    }
    void keep() override {
        if (!stateLock_)
            return;
        Lock lock(stateLock_);
        if (mqttState_.connected)
            saved_ = active_;
    }
    bool scan(SearchTransport t, Kind kind, std::string &error) {
        if (!stateLock_) {
            error = "mqtt_unavailable";
            return false;
        }
        Lock lock(stateLock_);
        if (t == SearchTransport::Mqtt && !mqttState_.connected) {
            error = "mqtt_unavailable";
            return false;
        }
        if (scanState_.scanning) {
            error = "discovery_busy";
            return false;
        }
        requestedTransport_ = t;
        requestedKind_ = kind;
        ++scanGeneration_;
        scanState_.devices.clear();
        scanState_.scanning = true;
        scanState_.error.clear();
        scanRequested_ = true;
        ++scanState_.revision;
        return true;
    }
    void cancelDiscovery() {
        if (!stateLock_)
            return;
        Lock lock(stateLock_);
        scanRequested_ = false;
        ++scanGeneration_;
        scanState_.scanning = false;
        ++scanState_.revision;
    }
    bool publishPublic(std::string_view topic, std::string_view data, int qos, bool retain) {
        return publish(topic, data, qos, retain);
    }
    std::string reply(std::string_view request) {
        return advertise(request);
    }
};
// Status return types differ, so the discovery interface is a separate facade.
class Discovery final : public DiscoveryService {
    SetupNetwork &net_;

  public:
    explicit Discovery(SetupNetwork &net) : net_(net) {}
    bool scan(SearchTransport t, Kind k, std::string &e) override {
        return net_.scan(t, k, e);
    }
    DiscoveryStatus status() const override {
        return net_.discoveryStatus();
    }
    void cancel() override {
        net_.cancelDiscovery();
    }
};
SetupNetwork network;
Discovery discovery(network);
} // namespace
bool setupNetworkStart(const Configuration &c, MqttReceiver receiver) {
    return network.start(c, receiver);
}
MqttService &mqttService() {
    return network;
}
DiscoveryService &discoveryService() {
    return discovery;
}
bool mqttPublish(std::string_view t, std::string_view d, int qos, bool retain) {
    return network.publishPublic(t, d, qos, retain);
}
std::string discoveryReply(std::string_view packet) {
    return network.reply(packet);
}
void setupNetworkConfiguration(const Configuration &c) {
    network.configuration(c);
}
} // namespace usc::idf
