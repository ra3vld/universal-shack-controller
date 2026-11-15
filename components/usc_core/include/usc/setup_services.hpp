// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config.hpp"
namespace usc {
struct MqttSettings {
    std::string host, user, password;
    unsigned port = 1883;
    bool tls = false;
    bool operator==(const MqttSettings &) const = default;
};
struct MqttStatus {
    bool available = true, connecting = false, connected = false;
    std::string error;
};
MqttSettings decodeMqtt(JsonVariantConst);
void encodeMqtt(JsonVariant, const MqttSettings &);
std::string validateMqtt(const MqttSettings &);
class MqttService {
  public:
    virtual ~MqttService() = default;
    virtual MqttStatus status() const = 0;
    virtual bool connect(const MqttSettings &, std::string &) = 0;
    virtual void cancel() = 0;
    virtual void keep() = 0;
};
enum class SearchTransport { Udp, Mqtt };
struct DiscoveredDevice {
    std::string identity, label, protocol, host, node, remoteDevice, topic;
    Kind kind = Kind::Rotator;
    unsigned port = 0;
    SearchTransport transport = SearchTransport::Udp;
    bool available = true, authentication = false, https = false;
};
struct DiscoveryStatus {
    bool scanning = false;
    std::string error;
    unsigned revision = 0;
    std::vector<DiscoveredDevice> devices;
};
class DiscoveryService {
  public:
    virtual ~DiscoveryService() = default;
    virtual bool scan(SearchTransport, Kind, std::string &) = 0;
    virtual DiscoveryStatus status() const = 0;
    virtual void cancel() = 0;
};
void mergeDiscovered(std::vector<DiscoveredDevice> &, DiscoveredDevice);
std::string discoveryAdvertisement(const Configuration &, std::string_view node,
                                   std::string_view request);
std::vector<DiscoveredDevice> parseAdvertisement(std::string_view packet, std::string_view nonce,
                                                 std::string_view self, std::string_view host,
                                                 SearchTransport);
std::vector<DiscoveredDevice> parseLdgDiscovery(std::string_view topic, std::string_view payload,
                                                bool retained);
} // namespace usc
