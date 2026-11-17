// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config.hpp"
#include "brightness_control.h"
#include <functional>
namespace usc {
std::string validateDisplay(const Configuration &, Resources * = nullptr);
ldg::BrightnessSettings displaySettings(const Configuration &);
class DisplayControl {
    ldg::BrightnessControl control_;
    Millis sampled_ = 0;
    int raw_ = -1;
    unsigned percent_ = 100;
    bool started_ = false;
  public:
    void tick(const Configuration &, const std::function<bool(const Channel &,double &)> &, Millis);
    unsigned percent() const { return percent_; }
    void state(JsonVariant, const Configuration &) const;
};
}
