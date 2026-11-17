// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "application.hpp"
#include "board_profile.hpp"
#include "setup_services.hpp"
namespace usc {
enum class SetupBackend {
    Simulation,
    Yaesu,
    SeparatePwm,
    DirPwm,
    Bts7960,
    Ldg,
    Gpio,
    Pcf8575,
    Pca9685,
    Shift595
};
struct DeviceOptions {
    Kind kind = Kind::Rotator;
    SetupBackend backend = SetupBackend::Simulation;
    std::string label, tciUri, pttIo, inhibitIo;
    unsigned axes = 2, antennas = 4, address = 0;
    bool activeLow = false, ptt = false, inhibit = false, tci = false, pwmExpander = false;
};
struct Wiring {
    std::string label, scope, owner, field;
    int index = -1, gpio = -1;
    PinRole role = PinRole::Digital;
    bool editable = true;
};
struct SetupProposal {
    Configuration config;
    std::string id, error;
    std::vector<Wiring> wiring;
    bool input = false;
    bool setPin(unsigned, int, const BoardProfile &, std::string &);
    bool setChannel(unsigned, unsigned, std::string &);
};
SetupProposal proposeDevice(const Configuration &, const DeviceOptions &, const BoardProfile &);
SetupProposal proposeRemote(const Configuration &, const DiscoveredDevice &, const std::string &key,
                            const std::string &user, const std::string &password);
SetupProposal proposeInputs(const Configuration &, std::string_view target, bool buttons,
                            bool joystick, bool joystickButton, const BoardProfile &,
                            std::string_view buttonIo = {}, bool encoder=false);
bool placeSetupWidget(Configuration &, std::string_view id, Kind);
bool setupCompleted(const Configuration &);
struct DigitalChoice {
    Channel channel;
    std::string label;
    bool used = false;
};
unsigned digitalUsers(const Configuration &, const Channel &);
std::vector<DigitalChoice> digitalChoices(const Configuration &, bool input, const Channel &current,
                                         const BoardProfile &);
std::string addButtonExpander(Configuration &, std::string &error);
bool assignDigital(Configuration &, JsonVariant binding, Channel selection, bool input,
                   bool safeAsserted, const BoardProfile &, std::string &error);
void releaseDigital(Configuration &, const Channel &);
std::string addControlButton(Configuration &, std::string_view target, const BoardProfile &,
                             std::string &error);
std::string moveControlButton(Configuration &, std::string_view profile, unsigned index,
                              std::string_view target, std::string &error);
JsonVariant digitalBinding(Configuration &, JsonVariantConst locator);
class SetupCoordinator {
    Application &app_;
    const BoardProfile &board_;
    Configuration draft_;
    uint32_t revision_ = 0;

  public:
    explicit SetupCoordinator(Application &app, const BoardProfile &board = jc4880p4Profile())
        : app_(app), board_(board) {}
    void begin(Millis now = 0);
    const Configuration &draft() const {
        return draft_;
    }
    Configuration &edit() {
        return draft_;
    }
    bool accept(SetupProposal, std::string &);
    bool finish(Millis, std::string &);
};
} // namespace usc
