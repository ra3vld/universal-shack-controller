// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "types.hpp"
#include <ArduinoJson.h>
#include <functional>
namespace usc {
struct WifiSettings {
    std::string ssid, password;
    bool dhcp = true;
    std::string ip, netmask = "255.255.255.0", gateway, dns;
    bool operator==(const WifiSettings &) const = default;
};
struct WifiAccessPoint {
    std::string ssid;
    int rssi = -100;
    bool secure = true, supported = true;
};
struct WifiStatus {
    std::vector<WifiAccessPoint> networks;
    std::string apSsid, apPassword, ssid, ip, error;
    bool available = true, scanning = false, connecting = false, connected = false;
    bool trial = false, simulated = false;
    uint32_t scanRevision = 0;
};
class WifiService {
  public:
    virtual ~WifiService() = default;
    virtual WifiStatus status() const = 0;
    virtual bool scan(std::string &error) = 0;
    virtual bool connect(const WifiSettings &, std::string &error) = 0;
    virtual void cancel() = 0;
    // Check live association and persist while excluding concurrent link events.
    virtual bool keep(const std::function<bool(std::string &)> &persist, std::string &error) = 0;
};
WifiSettings decodeWifi(JsonVariantConst);
void encodeWifi(JsonVariant, const WifiSettings &);
std::string validateWifi(const WifiSettings &, bool allowEmpty = false);
bool parseIpv4(std::string_view, uint32_t &);
bool initialPasswordValid(std::string_view);
std::string initialPassword(uint32_t random);
} // namespace usc
