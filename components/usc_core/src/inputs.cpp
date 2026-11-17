// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/inputs.hpp"
#include <algorithm>
#include <set>
namespace usc {
bool JoystickCalibration::valid() const {
    return std::isfinite(minimum)&&std::isfinite(center)&&std::isfinite(maximum)&&
           minimum>=0&&maximum<=1&&center-minimum>=.05&&maximum-center>=.05;
}
double JoystickCalibration::normalize(double raw) const {
    return std::clamp(raw>=center?(raw-center)/(maximum-center):(raw-center)/(center-minimum),-1.,1.);
}
int Quadrature::sample(bool a,bool b) {
    const int current=(a?2:0)|(b?1:0);
    if(previous_<0){previous_=current;return 0;}
    constexpr int transitions[]={0,1,-1,0,-1,0,0,1,1,0,0,-1,0,-1,1,0};
    if((previous_^current)==3)quarters_=0;
    else quarters_+=transitions[previous_*4+current];
    previous_=current;
    if(std::abs(quarters_)<4)return 0;
    const int step=quarters_>0?1:-1;quarters_=0;return step;
}
std::vector<std::string> buttonActions(const Configuration &c, std::string_view target) {
    for (auto d : c.devices.as<JsonArrayConst>())
        if (target == (d["id"] | "")) {
            std::string kind = d["kind"] | "";
            if (kind == "rotator") {
                std::vector<std::string> actions = {"stop", "az-", "az+", "preset", "mode"};
                if (d["axes"].size() != 1) {
                    actions.push_back("el-");
                    actions.push_back("el+");
                }
                return actions;
            }
            if (kind == "tuner")
                return {"stop", "memory_tune", "full_tune", "bypass", "antenna", "mode"};
            if (kind == "matrix")
                return {"stop", "route", "disconnect", "reset_fault"};
        }
    return {};
}
unsigned buttonValues(const Configuration &c, std::string_view target, std::string_view action,
                      bool input) {
    for (auto d : c.devices.as<JsonArrayConst>())
        if (target == (d["id"] | "")) {
            if (input)
                return std::max(1u, d["matrix"]["inputs"] | 1u);
            if (action == "route")
                return std::max(1u, d["matrix"]["antennas"] | 4u);
            if (action == "antenna")
                return 2;
            if (action == "preset")
                return 4;
            if (action == "mode")
                return 3;
        }
    return 1;
}
std::string validateInputs(const Configuration &c, Resources *resources) {
    if (c.controls.isNull())
        return {};
    if (!c.controls.is<JsonArrayConst>() || c.controls.size() > 16)
        return "controls_schema";
    std::set<std::string> ids;
    for (auto p : c.controls.as<JsonArrayConst>()) {
        std::string id = p["id"] | "", target = p["target"] | "";
        bool found = false, rotator = false;
        if (id.empty() || id.size() > 48 || !ids.insert(id).second)
            return "control_identity";
        for (auto d : c.devices.as<JsonArrayConst>())
            if (target == (d["id"] | "")) {
                found = true;
                rotator = std::string_view(d["kind"] | "") == "rotator";
            }
        if (!found || p["buttons"].size() > 24)
            return "control_target";
        auto claim = [&](JsonVariantConst ch, uint8_t cap) {
            auto binding = decodeChannel(ch);
            if (binding.device.empty())
                return false;
            for (auto io : c.hardware["io"].as<JsonArrayConst>())
                if (binding.device == (io["id"] | "") && cap == DigitalRead &&
                    !io["outputs"].isNull() && (io["outputs"][binding.channel] | true))
                    return false;
            std::string error;
            return !resources ||
                   resources->claim({id, binding.device, binding.channel, cap}, error);
        };
        auto actions = buttonActions(c, target);
        for (auto b : p["buttons"].as<JsonArrayConst>()) {
            std::string action = b["action"] | "";
            Op op;
            if (std::find(actions.begin(), actions.end(), action) == actions.end() ||
                (b["index"] | 0) < 0 ||
                unsigned(b["index"] | 0) >= buttonValues(c, target, action) ||
                (b["input"] | 0) < 0 ||
                unsigned(b["input"] | 0) >= buttonValues(c, target, action, true))
                return "control_action";
            bool direction =
                action == "az-" || action == "az+" || action == "el-" || action == "el+";
            if ((direction && !rotator) || (!direction && !parseOp(action, op)) ||
                !claim(b["channel"], DigitalRead))
                return "control_button";
        }
        if (!p["joystick"].isNull()) {
            auto j = p["joystick"];
            if (!rotator || !claim(j["x"], AnalogRead) ||
                (!j["y"].isNull() && !claim(j["y"], AnalogRead)))
                return "control_joystick";
            double dz = j["deadzone"] | .15, h = j["hysteresis"] | .02;
            if (!std::isfinite(dz) || !std::isfinite(h) || dz < .01 || dz > .5 || h < 0 || h > .1)
                return "joystick_deadzone";
            for(const char *axis:{"x","y"}) {
                auto values=j["calibration"][axis];
                if(!values.isNull()&&(!values["minimum"].is<double>()||!values["center"].is<double>()||!values["maximum"].is<double>()||
                   !JoystickCalibration{values["minimum"],values["center"],values["maximum"]}.valid()))return "joystick_calibration";
            }
        }
        if(!p["encoder"].isNull()) {
            auto e=p["encoder"];
            if(!rotator||!p["joystick"].isNull()||!claim(e["a"],DigitalRead)||!claim(e["b"],DigitalRead)||
               (!e["button"].isNull()&&!claim(e["button"],DigitalRead)))return "control_encoder";
            const double step=e["step"]|20.;
            if(!std::isfinite(step)||step<.1||step>90||(e["axis"]|0u)>1)return "encoder_settings";
        }
    }
    return {};
}
void InputManager::configure(JsonVariantConst cfg) {
    profiles_.clear();
    for (auto c : cfg.as<JsonArrayConst>()) {
        Profile p;
        p.id = c["id"] | "";
        p.target = c["target"] | "";
        for (auto b : c["buttons"].as<JsonArrayConst>())
            p.buttons.push_back(
                {decodeChannel(b["channel"]), b["action"] | "", b["index"] | 0, b["input"] | 0});
        auto j = c["joystick"];
        p.joystick = !j.isNull();
        p.x = decodeChannel(j["x"]);
        p.y = decodeChannel(j["y"]);
        p.invertX = j["invertX"] | false;
        p.invertY = j["invertY"] | false;
        p.swap = j["swap"] | false;
        p.deadzone = j["deadzone"] | .15;
        p.hysteresis = j["hysteresis"] | .02;
        for(unsigned axis=0;axis<2;++axis) {
            auto value=j["calibration"][axis?"y":"x"];
            if(!value.isNull())p.calibration[axis]={value["minimum"],value["center"],value["maximum"]};
        }
        auto e=c["encoder"];p.encoder=!e.isNull();
        p.encoderA=decodeChannel(e["a"]);p.encoderB=decodeChannel(e["b"]);p.encoderButton=decodeChannel(e["button"]);
        p.encoderAxis=e["axis"]|0u;p.encoderStep=e["step"]|20.;p.encoderInverted=e["inverted"]|false;
        profiles_.push_back(std::move(p));
    }
}
Reply InputManager::send(Profile &p, Runtime &r, const Snapshot &s, Op op, Millis now, double a,
                         double b, int index, int input) {
    Command c;
    c.device = p.target;
    c.request = "input-" + std::to_string(++requests_);
    c.epoch = s.epoch;
    c.owner = "input:" + p.id;
    c.op = op;
    c.a = a;
    c.b = b;
    c.index = index;
    c.input = input;
    c.expires = now + 200;
    c.leaseMs = 200;
    c.gesture = p.gesture;
    c.serial = ++p.serial;
    return r.submit(c, now);
}
void InputManager::release(Profile &p, Runtime &r, const Snapshot &s, Millis now) {
    if (p.active)
        send(p, r, s, Op::Release, now);
    p.active = p.armed = p.neutral = false;
    p.axisActive[0] = p.axisActive[1] = false;
}
void InputManager::tick(Runtime &r, const Read &read, Millis now, bool enabled) {
    for (auto &p : profiles_) {
        auto *d = r.find(p.target);
        if (!d) {
            p.active = p.armed = false;
            continue;
        }
        auto s = d->snapshot(now);
        auto context = r.controlRevision(p.target);
        bool changed = p.epoch != s.epoch || p.context != context;
        bool healthy = enabled && s.connected && s.ageMs < 1000 &&
                       (!p.sampled || !elapsed(now, p.sampled, 250));
        p.sampled = now;
        p.epoch = s.epoch;
        p.context = context;
        double az = 0, el = 0;
        bool any = false, opposed = false;
        int encoderSteps=0;
        if(p.encoder) {
            double a=0,b=0,button=0;
            if(!read(p.encoderA,a)||!read(p.encoderB,b))healthy=false;
            else encoderSteps=p.quadrature.sample(a>=.5,b>=.5)*(p.encoderInverted?-1:1);
            if(!p.encoderButton.device.empty()) {
                if(!read(p.encoderButton,button))healthy=false;
                const bool raw=button>=.5;
                if(raw!=p.encoderRaw){p.encoderRaw=raw;p.encoderChanged=now;}
                const bool pressed=raw&&elapsed(now,p.encoderChanged,40);
                if(healthy&&pressed&&!p.encoderDown) {
                    send(p,r,s,Op::Stop,now);
                    if(s.capabilities.el)p.encoderAxis^=1;
                    p.context=r.controlRevision(p.target);p.armed=false;
                }
                p.encoderDown=pressed;any|=raw;
            }
            any|=encoderSteps!=0;
        }
        std::vector<Button *> clicked;
        for (auto &b : p.buttons) {
            double value = 0;
            if (!read(b.channel, value)) {
                healthy = false;
                continue;
            }
            bool down = value >= .5;
            if (down != b.raw) {
                b.raw = down;
                b.changed = now;
            }
            bool stable = down && elapsed(now, b.changed, 40);
            if (stable && !b.pressed)
                clicked.push_back(&b);
            b.pressed = stable;
            any |= down;
            if (stable) {
                if (b.action == "az-") {
                    opposed |= az > 0;
                    az = -1;
                }
                if (b.action == "az+") {
                    opposed |= az < 0;
                    az = 1;
                }
                if (b.action == "el-") {
                    opposed |= el > 0;
                    el = -1;
                }
                if (b.action == "el+") {
                    opposed |= el < 0;
                    el = 1;
                }
            }
        }
        if (p.joystick)
            for (unsigned axis = 0; axis < 2; ++axis) {
                auto channel = axis ? p.y : p.x;
                if (channel.device.empty())
                    continue;
                double raw = 0;
                if (!read(channel, raw) || raw < 0 || raw > 1) {
                    healthy = false;
                    continue;
                }
                double delta = p.calibration[axis].normalize(raw), amount = std::abs(delta);
                any |= amount > p.deadzone;
                if (amount <= p.deadzone)
                    p.axisActive[axis] = false;
                else if (amount >= p.deadzone + p.hysteresis)
                    p.axisActive[axis] = true;
                double value =
                    p.axisActive[axis]
                        ? std::copysign(
                              std::clamp((amount - p.deadzone) / (1 - p.deadzone), 0., 1.), delta)
                        : 0;
                if (axis ? p.invertY : p.invertX)
                    value = -value;
                auto &v = (axis != unsigned(p.swap)) ? el : az;
                opposed |= v * value < 0;
                if (!v)
                    v = value;
            }
        if (!healthy || changed || opposed) {
            release(p, r, s, now);
            continue;
        }
        if (!any) {
            if (p.active)
                release(p, r, s, now);
            if (!p.neutral) {
                p.neutral = true;
                p.neutralAt = now;
            }
            if (elapsed(now, p.neutralAt, 40))
                p.armed = true;
            continue;
        }
        p.neutral = false;
        // STOP is immediate even before neutral; other actions require an armed profile.
        bool stop = false;
        for (auto *b : clicked)
            if (b->action == "stop") {
                send(p, r, s, Op::Stop, now);
                stop = true;
            }
        if (stop) {
            release(p, r, s, now);
            p.context = r.controlRevision(p.target);
            continue;
        }
        if (!p.armed)
            continue;
        if(encoderSteps) {
            const unsigned axis=s.capabilities.el?p.encoderAxis:0;
            double azimuth=std::isfinite(s.targetAz)?s.targetAz:s.az;
            double elevation=std::isfinite(s.targetEl)?s.targetEl:s.el;
            auto &angle=axis?elevation:azimuth;
            angle=std::clamp(angle+encoderSteps*p.encoderStep,axis?s.minimumEl:s.minimumAz,axis?s.maximumEl:s.maximumAz);
            if(std::isfinite(azimuth)&&(!s.capabilities.el||std::isfinite(elevation)))send(p,r,s,Op::Target,now,azimuth,s.capabilities.el?elevation:0);
        }
        for (auto *b : clicked) {
            Op op;
            if (parseOp(b->action, op) && op != Op::Stop)
                send(p, r, s, op, now, 0, 0, b->index, b->input);
        }
        p.context = r.controlRevision(p.target);
        if (!az && !el) {
            if (p.active)
                release(p, r, s, now);
            continue;
        }
        if (!p.active) {
            if (!++p.gesture)
                ++p.gesture;
            p.serial = 0;
        }
        if (!p.active || elapsed(now, p.sent, 50)) {
            auto result = send(p, r, s, Op::Jog, now, az, el);
            p.context = r.controlRevision(p.target);
            p.sent = now;
            if (result.result == Result::Success || result.result == Result::Accepted ||
                result.result == Result::Running)
                p.active = true;
            else
                release(p, r, s, now);
        }
    }
}
void InputManager::state(JsonVariant out) const {
    for(const auto &p:profiles_) {
        auto v=out.add<JsonObject>();v["id"]=p.id;v["armed"]=p.armed;
        if(p.encoder)v["encoderAxis"]=p.encoderAxis;
    }
}
} // namespace usc
