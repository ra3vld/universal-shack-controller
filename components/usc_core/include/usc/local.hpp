// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "devices.hpp"
namespace usc {
struct CalibrationPoint {
    double raw, angle;
};
struct AxisBinding {
    Channel positive, negative, speed, feedback;
    double rawMin = 0, rawMax = 1, minimum = 0, maximum = 450;
    bool calibrated = false;
    unsigned drive = 0;
    std::vector<CalibrationPoint> points;
};
class BoundRotatorIo : public RotatorIo {
    IoRegistry &io_;
    std::vector<AxisBinding> axes_;
    std::array<int, 2> direction_{};

  public:
    BoundRotatorIo(IoRegistry &io, std::vector<AxisBinding> axes)
        : io_(io), axes_(std::move(axes)) {}
    bool position(unsigned, double &) override;
    bool raw(unsigned, double &) override;
    bool drive(unsigned, double) override;
    void stop() override;
};
AxisBinding decodeAxis(JsonVariantConst);
} // namespace usc
