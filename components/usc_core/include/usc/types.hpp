// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace usc {
using Millis = uint32_t;
using DeviceId = std::string;
inline bool elapsed(Millis now, Millis since, Millis duration) {
    return uint32_t(now - since) >= duration;
}
enum class Kind { Rotator, Tuner, Matrix };
enum class Result {
    Accepted,
    Running,
    Success,
    Invalid,
    Unavailable,
    Busy,
    Expired,
    ContextChanged,
    Conflict,
    Unsafe,
    Failed,
    Unknown,
    Unsupported,
    Cancelled
};
const char *name(Kind);
const char *name(Result);
enum class Evidence { Unknown, Applied, Acknowledged, Physical };
enum class Op {
    Stop,
    Target,
    Jog,
    Release,
    Mode,
    Preset,
    SavePreset,
    Speed,
    TuneMemory,
    TuneFull,
    Bypass,
    Antenna,
    Route,
    Disconnect,
    ResetFault,
    Confirm
};
const char *name(Op);
bool parseOp(std::string_view, Op &);
struct Command {
    DeviceId device;
    std::string request;
    uint64_t epoch = 0;
    Millis expires = 0;
    Op op = Op::Stop;
    double a = 0, b = 0;
    int index = 0, input = 0;
    uint32_t gesture = 0;
    uint16_t leaseMs = 150;
    std::string owner;
    uint32_t serial = 0;
    std::string label;
    bool absoluteSpeed = false, external = false;
    bool operator==(const Command &) const = default;
};
struct Reply {
    std::string request;
    DeviceId device;
    Result result = Result::Invalid;
    std::string detail;
};
struct Capabilities {
    bool az = false, el = false, variableSpeed = false, memoryTune = false, fullTune = false,
         bypass = false;
    bool autoMode = false, controlledMode = false, rf = false;
    unsigned ports = 0, inputs = 0;
};
struct Snapshot {
    DeviceId id;
    std::string label;
    Kind kind = Kind::Rotator;
    Capabilities capabilities;
    uint64_t epoch = 0;
    uint32_t sequence = 0;
    Millis sampledAt = 0, ageMs = UINT32_MAX;
    bool connected = false, busy = false, simulated = false;
    bool pendingAz = false, pendingEl = false;
    bool txKnown = false, txActive = false;
    uint64_t frequencyHz = 0;
    std::string band;
    Evidence evidence = Evidence::Unknown;
    double az = NAN, el = NAN, targetAz = NAN, targetEl = NAN, speedAz = NAN, speedEl = NAN;
    double minimumAz = 0, maximumAz = 450, minimumEl = 0, maximumEl = 180;
    double forward = NAN, reflected = NAN, swr = NAN;
    int antenna = -1;
    std::vector<int> routes;
    std::string mode = "unknown", fault;
};
class Rotator;
class Device {
  public:
    virtual ~Device() = default;
    virtual Rotator *localRotator() {
        return nullptr;
    }
    virtual Rotator *protocolRotator() { return localRotator(); }
    virtual Snapshot snapshot(Millis now) const = 0;
    virtual bool readyForUpdate(Millis now) const {
        const auto state = snapshot(now);
        return !state.busy && (state.simulated || !std::isfinite(state.forward) || state.forward <= 0);
    }
    virtual Reply command(const Command &, Millis) = 0;
    virtual Result progress(const Command &, Millis) const {
        return Result::Unknown;
    }
    virtual void tick(Millis) = 0;
    virtual void shutdown(Millis now) = 0;
};
struct Point {
    double x = 0, y = 0;
};
struct Rect {
    double x = 0, y = 0, w = 0, h = 0;
    bool contains(Point p) const {
        return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h;
    }
};
} // namespace usc
