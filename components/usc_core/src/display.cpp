// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/display.hpp"
#include <algorithm>
namespace usc {
ldg::BrightnessSettings displaySettings(const Configuration &c) {
    ldg::BrightnessSettings s;
    s.manual=c.setup["brightness"]|100u;
    if(!c.setup["backlight"].isNull())ldg::parseBrightnessSettings(c.setup["backlight"],s);
    return s;
}
std::string validateDisplay(const Configuration &c,Resources *resources) {
    const auto settings=c.setup["backlight"];
    if(settings.isNull())return {};
    ldg::BrightnessSettings s;
    if(!ldg::parseBrightnessSettings(settings,s) || s.manual<5 || s.minimum<5)
        return "backlight_settings";
    if(!s.automatic)return {};
    const auto sensor=decodeChannel(settings["sensor"]);
    if(sensor.device.empty())return "backlight_sensor";
    bool found=false;
    for(auto io:c.hardware["io"].as<JsonArrayConst>())
        if(sensor.device==(io["id"]|"") && std::string_view(io["driver"]|"")=="adc" &&
           sensor.channel<io["pins"].size())found=true;
    if(!found)return "backlight_sensor";
    std::string error;
    if(resources&&!resources->claim({"backlight",sensor.device,sensor.channel,AnalogRead},error))
        return error;
    return {};
}
void DisplayControl::tick(const Configuration &c,const std::function<bool(const Channel &,double &)> &read,Millis now) {
    if(started_&&!elapsed(now,sampled_,100))return;
    started_=true;sampled_=now;
    const auto s=displaySettings(c);
    double value=0;raw_=-1;
    if(!std::string_view(c.setup["backlight"]["sensor"]["device"]|"").empty()&&read(decodeChannel(c.setup["backlight"]["sensor"]),value)&&
       std::isfinite(value)&&value>=0&&value<=1)raw_=std::lround(value*4095);
    percent_=control_.update(s,raw_);
}
void DisplayControl::state(JsonVariant out,const Configuration &c) const {
    const auto s=displaySettings(c);
    out["brightness"]=percent_;out["automatic"]=bool(s.automatic);
    if(raw_>=0)out["rawAdc"]=raw_;
    out["fault"]=s.automatic&&raw_<0?"backlight_sensor":"";
}
}
