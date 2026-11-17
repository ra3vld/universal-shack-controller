// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/board_profile.hpp"
#include <algorithm>
namespace usc {
const BoardProfile &jc4880p4Profile() {
    static const BoardProfile p{"jc4880p443c-i-w",
                                {{1, -1, "3V3", PinRole::Power},
                                 {2, -1, "5V", PinRole::Power},
                                 {3, -1, "3V3", PinRole::Power},
                                 {4, -1, "5V", PinRole::Power},
                                 {5, -1, "GND", PinRole::Ground},
                                 {6, -1, "GND", PinRole::Ground},
                                 {7, 52, "GPIO52 / ADC2", PinRole::Analog},
                                 {8, 33, "GPIO33", PinRole::Digital},
                                 {9, 51, "GPIO51 / ADC2", PinRole::Analog},
                                 {10, 31, "GPIO31", PinRole::Digital},
                                 {11, 50, "GPIO50 / ADC2", PinRole::Analog},
                                 {12, 30, "GPIO30", PinRole::Digital},
                                 {13, 49, "GPIO49 / ADC2", PinRole::Analog},
                                 {14, 29, "GPIO29", PinRole::Digital},
                                 {15, 35, "BOOT / GPIO35", PinRole::Reserved},
                                 {16, -1, "GND", PinRole::Ground},
                                 {17, 34, "GPIO34", PinRole::Digital},
                                 {18, -1, "3V3", PinRole::Power},
                                 {19, 32, "GPIO32", PinRole::Digital},
                                 {20, -1, "C6 RX", PinRole::Reserved},
                                 {21, 28, "GPIO28", PinRole::Digital},
                                 {22, -1, "C6 TX", PinRole::Reserved},
                                 {23, 7, "SDA / GPIO7", PinRole::SharedI2c},
                                 {24, -1, "C6 BOOT", PinRole::Reserved},
                                 {25, 8, "SCL / GPIO8", PinRole::SharedI2c},
                                 {26, -1, "C6 RESET", PinRole::Reserved}},
                                {3,  5,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16,
                                 17, 18, 19, 23, 24, 25, 35, 36, 37, 38, 39, 40,
                                 41, 42, 43, 44, 45, 46, 47, 48, 53, 54},
                                {28, 29, 30, 31, 32, 33, 34, 49, 50, 51, 52},
                                {49, 50, 51, 52},
                                7};
    return p;
}
bool BoardProfile::available(int gpio) const {
    return gpio >= 0 && gpio <= 54 && !reserved.contains(gpio);
}
bool BoardProfile::supports(int gpio, PinRole role) const {
    if (!available(gpio))
        return false;
    if (role == PinRole::Analog)
        return (gpio >= 16 && gpio <= 23) || (gpio >= 49 && gpio <= 54);
    return role == PinRole::Digital || role == PinRole::Pwm;
}
unsigned BoardProfile::contact(int gpio) const {
    for (auto &p : connector)
        if (p.gpio == gpio && gpio >= 0)
            return p.contact;
    return 0;
}
std::map<int, std::string> assignedPins(const Configuration &c) {
    std::map<int, std::string> used;
    auto add = [&](JsonVariantConst v, const std::string &owner) {
        if (v.is<int>() && v.as<int>() >= 0)
            used[v.as<int>()] = owner;
    };
    for (auto b : c.hardware["buses"].as<JsonArrayConst>())
        for (auto key : {"sda", "scl"})
            add(b[key], b["id"] | "I2C");
    for (auto d : c.hardware["io"].as<JsonArrayConst>()) {
        std::string owner = d["id"] | "I/O";
        for (auto p : d["pins"].as<JsonArrayConst>())
            add(p, owner);
        if (std::string_view(d["driver"] | "") == "74hc595")
            for (auto k : {"data", "clock", "latch", "oe"})
                add(d[k], owner);
    }
    for (auto d : c.devices.as<JsonArrayConst>())
        if (std::string_view(d["driver"] | "") == "local")
            for (auto k : {"tx", "rx"})
                add(d[k], d["label"] | "UART");
    for (auto d : c.network["peers"].as<JsonArrayConst>()) {
        auto t = std::string_view(d["transport"] | "");
        if (t == "uart" || t == "rs485" || t == "modbus")
            for (auto k : {"tx", "rx", "de", "aux"})
                add(d[k], d["id"] | "peer");
    }
    if(std::string_view(c.network["bluetooth"]["mode"]|"disabled")!="disabled")for(auto key:{"tx","rx","state"})add(c.network["bluetooth"][key],"Bluetooth SPP");
    return used;
}
std::vector<int> freePins(const BoardProfile &p, const Configuration &c, PinRole role) {
    auto used = assignedPins(c);
    std::vector<int> out;
    for (auto pin : role == PinRole::Analog ? p.preferredAnalog : p.preferredDigital)
        if (p.supports(pin, role) && !used.contains(pin))
            out.push_back(pin);
    return out;
}
} // namespace usc
