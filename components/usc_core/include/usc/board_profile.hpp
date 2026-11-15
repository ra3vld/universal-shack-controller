// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config.hpp"
#include <map>
#include <set>
namespace usc {
enum class PinRole { Digital, Analog, Pwm, SharedI2c, Reserved, Power, Ground };
struct ConnectorPin {
    unsigned contact;
    int gpio;
    const char *label;
    PinRole role;
};
struct BoardProfile {
    std::string id;
    std::vector<ConnectorPin> connector;
    std::set<int> reserved;
    std::vector<int> preferredDigital, preferredAnalog;
    unsigned pwmChannels = 7;
    bool available(int gpio) const;
    bool supports(int gpio, PinRole) const;
    unsigned contact(int gpio) const;
};
const BoardProfile &jc4880p4Profile();
std::string validateBoardConfiguration(const Configuration &, const BoardProfile &);
std::map<int, std::string> assignedPins(const Configuration &);
std::vector<int> freePins(const BoardProfile &, const Configuration &, PinRole);
} // namespace usc
