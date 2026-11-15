// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/wifi.hpp"
#include <algorithm>
#include <charconv>
#include <cstdio>
namespace usc {
bool parseIpv4(std::string_view text, uint32_t &result) {
    result = 0;
    for (unsigned i = 0; i < 4; ++i) {
        auto end = text.find('.');
        auto part = text.substr(0, end);
        unsigned value = 0;
        auto parsed = std::from_chars(part.data(), part.data() + part.size(), value);
        if (part.empty() || part.size() > 3 || parsed.ec != std::errc{} ||
            parsed.ptr != part.data() + part.size() || value > 255 ||
            (i < 3 ? end == text.npos : end != text.npos))
            return false;
        result = (result << 8) | value;
        if (i < 3)
            text.remove_prefix(end + 1);
    }
    return true;
}
static bool hostAddress(uint32_t value) {
    return value != 0 && (value >> 24) != 0 && (value >> 24) != 127 && (value >> 24) < 224;
}
std::string validateWifi(const WifiSettings &s, bool allowEmpty) {
    if ((s.ssid.empty() && !allowEmpty) || s.ssid.size() > 32 ||
        s.ssid.find('\0') != std::string::npos)
        return "wifi_ssid";
    if (s.password.size() > 63 || (!s.password.empty() && s.password.size() < 8) ||
        s.password.find('\0') != std::string::npos)
        return "wifi_password";
    if (s.dhcp)
        return {};
    uint32_t ip, mask, gateway, dns;
    if (!parseIpv4(s.ip, ip) || !hostAddress(ip))
        return "wifi_ip";
    if (!parseIpv4(s.netmask, mask) || mask == 0 || mask == UINT32_MAX ||
        ((~mask) & ((~mask) + 1)) != 0 || (~mask) < 3)
        return "wifi_netmask";
    if ((ip & ~mask) == 0 || (ip & ~mask) == ~mask)
        return "wifi_ip_host";
    if (!parseIpv4(s.gateway, gateway) || !hostAddress(gateway) || gateway == ip ||
        (gateway & mask) != (ip & mask) || (gateway & ~mask) == 0 || (gateway & ~mask) == ~mask)
        return "wifi_gateway";
    if (!s.dns.empty() && (!parseIpv4(s.dns, dns) || !hostAddress(dns)))
        return "wifi_dns";
    // The fallback access point remains on this subnet throughout provisioning.
    constexpr uint32_t ap = 0xc0a80401;
    if ((ip & mask) == (ap & mask))
        return "wifi_ap_subnet";
    return {};
}
WifiSettings decodeWifi(JsonVariantConst d) {
    return {d["wifiSsid"] | "",
            d["wifiPassword"] | "",
            d["wifiDhcp"] | true,
            d["wifiIp"] | "",
            d["wifiNetmask"] | "255.255.255.0",
            d["wifiGateway"] | "",
            d["wifiDns"] | ""};
}
void encodeWifi(JsonVariant d, const WifiSettings &s) {
    d["wifiSsid"] = s.ssid;
    d["wifiPassword"] = s.password;
    d["wifiDhcp"] = s.dhcp;
    d["wifiIp"] = s.ip;
    d["wifiNetmask"] = s.netmask;
    d["wifiGateway"] = s.gateway;
    d["wifiDns"] = s.dns;
}
bool initialPasswordValid(std::string_view password) {
    return password.size() == 8 && std::all_of(password.begin(), password.end(),
                                               [](char c) { return c >= '0' && c <= '9'; });
}
std::string initialPassword(uint32_t random) {
    char text[9];
    snprintf(text, sizeof text, "%08u", unsigned(random % 100000000u));
    return text;
}
} // namespace usc
