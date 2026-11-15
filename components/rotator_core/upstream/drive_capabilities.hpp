// SPDX-License-Identifier: GPL-3.0-or-later
// USC adaptation: motion consumes capabilities, never GPIO or board identity.
#pragma once
#include "build_config.hpp"
#include <array>
#include <cstdint>
namespace forkrot {
enum SimulationMode : uint8_t { SimulationOff, SimulationSimple, SimulationMechanics };
struct AxisCapabilities {
    bool present=true,direction=true,variableSpeed=false,feedback=true;
    uint64_t sensorIdentity=0;
};
struct HardwareConfig {
    std::array<AxisCapabilities,2> axes{};
    uint8_t drive=DRIVE_YAESU,simulation=0;
    bool bluetooth=false;
    bool singleAxis()const{return !axes[1].present;}
    bool localAxisConfigured(unsigned i)const{return i<2&&axes[i].present;}
    bool hasDirections(unsigned i)const{return i<2&&axes[i].present&&axes[i].direction;}
    unsigned sensorType(unsigned i)const{return i<2&&axes[i].feedback;}
    bool manualWithoutFeedback()const{return !simulation&&hasDirections(0)&&!axes[0].feedback&&(singleAxis()||!axes[1].feedback);}
    const char* backendName()const{return "NONE";}
};
inline uint64_t positionSensorIdentity(const HardwareConfig& c,unsigned axis){return c.axes[axis].sensorIdentity;}
}
