// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "runtime.hpp"
#include <functional>
namespace usc {
std::string validateInputs(const Configuration &, Resources *resources = nullptr);
std::vector<std::string> buttonActions(const Configuration &, std::string_view target);
unsigned buttonValues(const Configuration &, std::string_view target, std::string_view action,
                      bool input = false);
struct JoystickCalibration {
    double minimum=0, center=.5, maximum=1;
    bool valid() const;
    double normalize(double) const;
};
class Quadrature {
    int previous_=-1, quarters_=0;
  public:
    int sample(bool a,bool b);
    void reset() { previous_=-1;quarters_=0; }
};
class InputManager {
    struct Button {
        Channel channel;
        std::string action;
        int index = 0, input = 0;
        bool raw = false, pressed = false;
        Millis changed = 0;
    };
    struct Profile {
        std::string id, target;
        std::vector<Button> buttons;
        Channel x, y;
        Channel encoderA,encoderB,encoderButton;
        Quadrature quadrature;
        JoystickCalibration calibration[2];
        bool encoder=false,encoderInverted=false,encoderDown=false,encoderRaw=false;
        Millis encoderChanged=0;
        unsigned encoderAxis=0;
        double encoderStep=20;
        bool joystick = false, invertX = false, invertY = false, swap = false;
        double deadzone = .15, hysteresis = .02;
        bool axisActive[2]{}, armed = false, active = false, neutral = false;
        uint64_t epoch = 0, context = 0;
        uint32_t gesture = 0, serial = 0;
        Millis neutralAt = 0, sampled = 0, sent = 0;
    };
    std::vector<Profile> profiles_;
    uint32_t requests_ = 0;
    Reply send(Profile &, Runtime &, const Snapshot &, Op, Millis, double = 0, double = 0, int = 0,
               int = 0);
    void release(Profile &, Runtime &, const Snapshot &, Millis);

  public:
    using Read = std::function<bool(const Channel &, double &)>;
    void configure(JsonVariantConst);
    void tick(Runtime &, const Read &, Millis, bool enabled = true);
    void state(JsonVariant) const;
};
} // namespace usc
