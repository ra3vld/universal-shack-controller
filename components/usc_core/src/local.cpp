#include "usc/local.hpp"
#include <algorithm>
namespace usc {
AxisBinding decodeAxis(JsonVariantConst d) {
    AxisBinding b;
    b.positive = decodeChannel(d["positive"]);
    b.negative = decodeChannel(d["negative"]);
    b.speed = decodeChannel(d["speed"]);
    b.feedback = decodeChannel(d["feedback"]);
    b.rawMin = d["rawMin"] | 0.;
    b.rawMax = d["rawMax"] | 1.;
    b.minimum = d["minimum"] | 0.;
    b.maximum = d["maximum"] | 450.;
    b.calibrated = d["calibrated"] | false;
    b.drive = d["drive"] | 0u;
    for (auto p : d["points"].as<JsonArrayConst>())
        b.points.push_back({p["raw"] | NAN, p["angle"] | NAN});
    return b;
}
bool BoundRotatorIo::raw(unsigned axis,double &value) {
    return axis<axes_.size() && io_.read(axes_[axis].feedback,value) && std::isfinite(value);
}
bool BoundRotatorIo::position(unsigned axis, double &degrees) {
    if (axis >= axes_.size())
        return false;
    const auto &b = axes_[axis];
    double raw;
    if (!b.calibrated || b.rawMax == b.rawMin || !io_.read(b.feedback, raw))
        return false;
    if (b.points.size() >= 2) {
        for (size_t i = 1; i < b.points.size(); ++i) {
            auto a = b.points[i - 1], z = b.points[i];
            if (raw >= std::min(a.raw, z.raw) && raw <= std::max(a.raw, z.raw)) {
                degrees = a.angle + (raw - a.raw) * (z.angle - a.angle) / (z.raw - a.raw);
                return true;
            }
        }
        return false;
    }
    double fraction = (raw - b.rawMin) / (b.rawMax - b.rawMin);
    if (fraction < -.02 || fraction > 1.02)
        return false;
    degrees = b.minimum + fraction * (b.maximum - b.minimum);
    return true;
}
bool BoundRotatorIo::drive(unsigned axis, double output) {
    if (axis >= axes_.size() || !std::isfinite(output) || std::abs(output) > 1)
        return false;
    const auto &b = axes_[axis];
    const int direction = output > 0 ? 1 : output < 0 ? -1 : 0;
    if (b.drive == 2) {
        // RPWM/LPWM must both be off before changing direction; speed is ENABLE.
        if (direction != direction_[axis]) {
            if (!io_.write(b.speed, 0) || !io_.write(b.positive, 0) || !io_.write(b.negative, 0) ||
                !io_.flush())
                return false;
            direction_[axis] = 0;
        }
        if (!io_.write(direction < 0 ? b.positive : b.negative, 0) ||
            !io_.write(direction < 0 ? b.negative : b.positive, std::abs(output)) ||
            !io_.write(b.speed, direction != 0) || !io_.flush())
            return false;
        direction_[axis] = direction;
        return true;
    }
    if (b.drive == 3) {
        if (direction != direction_[axis] && (!io_.write(b.speed, 0) || !io_.flush()))
            return false;
        if (!io_.write(b.positive, direction > 0) || !io_.write(b.speed, std::abs(output)) ||
            !io_.flush())
            return false;
        direction_[axis] = direction;
        return true;
    }
    if (direction != direction_[axis]) {
        if (!b.speed.device.empty() && !io_.write(b.speed, 0))
            return false;
        if (!io_.write(b.positive, 0) || !io_.write(b.negative, 0) || !io_.flush())
            return false;
        direction_[axis] = 0;
    }
    // Turn the opposing direction off before enabling the desired one.
    if (!io_.write(direction < 0 ? b.positive : b.negative, 0) ||
        !io_.write(direction < 0 ? b.negative : b.positive, direction != 0))
        return false;
    if (!b.speed.device.empty() && !io_.write(b.speed, std::abs(output)))
        return false;
    if (!io_.flush())
        return false;
    direction_[axis] = direction;
    return true;
}
void BoundRotatorIo::stop() {
    for (const auto &b : axes_) {
        if (!b.speed.device.empty())
            io_.write(b.speed, 0);
        io_.write(b.positive, 0);
        if (!b.negative.device.empty())
            io_.write(b.negative, 0);
    }
    io_.flush();
    direction_ = {};
}
} // namespace usc
