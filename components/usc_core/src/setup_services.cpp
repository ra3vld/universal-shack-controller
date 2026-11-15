// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/setup_services.hpp"
#include <charconv>
#include <algorithm>
namespace usc {
MqttSettings decodeMqtt(JsonVariantConst n) {
    MqttSettings s;
    std::string uri = n["mqttUri"] | "";
    s.tls = uri.starts_with("mqtts://");
    if (uri.starts_with("mqtt://"))
        uri.erase(0, 7);
    else if (s.tls)
        uri.erase(0, 8);
    s.port = s.tls ? 8883 : 1883;
    auto colon = uri.rfind(':');
    if (colon != uri.npos) {
        unsigned port = 0;
        auto value = std::string_view(uri).substr(colon + 1);
        auto p = std::from_chars(value.data(), value.data() + value.size(), port);
        if (p.ec == std::errc{} && p.ptr == value.data() + value.size()) {
            s.port = port;
            uri.resize(colon);
        }
    }
    s.host = uri;
    s.user = n["mqttUser"] | "";
    s.password = n["mqttPassword"] | "";
    return s;
}
void encodeMqtt(JsonVariant n, const MqttSettings &s) {
    n["mqttUri"] = s.host.empty() ? ""
                                  : std::string(s.tls ? "mqtts://" : "mqtt://") + s.host + ":" +
                                        std::to_string(s.port);
    n["mqttUser"] = s.user;
    n["mqttPassword"] = s.password;
}
std::string validateMqtt(const MqttSettings &s) {
    if (s.host.empty() || s.host.size() > 253 ||
        s.host.find_first_of(" /\\@?#\r\n\t") != s.host.npos)
        return "mqtt_host";
    if (!s.port || s.port > 65535)
        return "mqtt_port";
    if (s.user.size() > 128 || s.password.size() > 128)
        return "mqtt_credentials";
    return {};
}
void mergeDiscovered(std::vector<DiscoveredDevice> &list, DiscoveredDevice d) {
    auto found = std::find_if(list.begin(), list.end(), [&](auto &x) {
        return x.identity == d.identity && x.remoteDevice == d.remoteDevice;
    });
    if (found != list.end()) {
        d.available = d.available || found->available;
        if (d.host.empty())
            d.host = found->host;
        *found = std::move(d);
    } else if (list.size() < 64)
        list.push_back(std::move(d));
}
} // namespace usc
namespace usc {
namespace {
bool discoveryId(std::string_view s) {
    return !s.empty() && s.size() <= 48 &&
           s.find_first_not_of(
               "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == s.npos;
}
} // namespace
std::string discoveryAdvertisement(const Configuration &config, std::string_view node,
                                   std::string_view packet) {
    JsonDocument request, reply;
    if (deserializeJson(request, packet))
        return {};
    if (std::string_view(request["type"] | "") != "discover" || (request["v"] | 0) != 1)
        return {};
    std::string nonce = request["nonce"] | "";
    if (nonce.empty() || nonce.size() > 48 || !discoveryId(node))
        return {};
    reply["v"] = 1;
    reply["type"] = "advertise";
    reply["nonce"] = nonce;
    reply["node"] = node;
    reply["port"] = config.network["udpPort"] | 4535u;
    for (auto d : config.devices.as<JsonArrayConst>()) {
        auto driver = std::string_view(d["driver"] | "");
        auto kind = std::string_view(d["kind"] | "");
        if ((driver != "local" && driver != "simulation") || (kind != "rotator" && kind != "tuner"))
            continue;
        auto item = reply["devices"].add<JsonObject>();
        item["id"] = d["id"];
        item["label"] = d["label"];
        item["kind"] = d["kind"];
    }
    std::string bytes;
    serializeJson(reply, bytes);
    return bytes;
}
std::vector<DiscoveredDevice> parseAdvertisement(std::string_view packet, std::string_view nonce,
                                                 std::string_view self, std::string_view host,
                                                 SearchTransport transport) {
    std::vector<DiscoveredDevice> list;
    JsonDocument data;
    if (packet.size() > 8192 || deserializeJson(data, packet) || (data["v"] | 0) != 1 ||
        std::string_view(data["type"] | "") != "advertise" ||
        std::string_view(data["nonce"] | "") != nonce || !discoveryId(data["node"] | "") ||
        std::string_view(data["node"] | "") == self)
        return list;
    for (auto item : data["devices"].as<JsonArrayConst>()) {
        auto kind = std::string_view(item["kind"] | "");
        if (kind != "rotator" && kind != "tuner")
            continue;
        DiscoveredDevice d;
        d.node = data["node"] | "";
        d.remoteDevice = item["id"] | "";
        if (!discoveryId(d.remoteDevice))
            continue;
        d.identity = "usc:" + d.node;
        d.label = item["label"] | d.remoteDevice;
        d.protocol = "usc";
        d.kind = kind == "rotator" ? Kind::Rotator : Kind::Tuner;
        d.host = host;
        d.port = data["port"] | 4535u;
        if (!d.port || d.port > 65535)
            continue;
        d.transport = transport;
        mergeDiscovered(list, std::move(d));
    }
    return list;
}
std::vector<DiscoveredDevice> parseLdgDiscovery(std::string_view topic, std::string_view payload,
                                                bool retained) {
    std::vector<DiscoveredDevice> list;
    JsonDocument data;
    if (payload.size() > 8192 || deserializeJson(data, payload))
        return list;
    DiscoveredDevice d;
    if (topic.starts_with("ldg/tuner/") && topic.ends_with("/state")) {
        if (std::string_view(data["source"] | "") != "local")
            return list;
        d.topic = topic.substr(0, topic.size() - 6);
        d.identity = d.topic;
        d.label = d.topic;
        d.available = !retained;
    } else if (topic.starts_with("homeassistant/")) {
        std::string state = data["state_topic"] | "";
        if (!state.starts_with("ldg/tuner/") || !state.ends_with("/state"))
            return list;
        d.topic = state.substr(0, state.size() - 6);
        d.identity = d.topic;
        d.label = data["device"]["name"] | d.topic;
        d.available = false;
    } else
        return list;
    d.protocol = "ldg";
    d.kind = Kind::Tuner;
    d.transport = SearchTransport::Mqtt;
    list.push_back(std::move(d));
    return list;
}
} // namespace usc
