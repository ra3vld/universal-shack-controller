// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/settings.hpp"
#include "motion.hpp"
#include "api.hpp"
#include <charconv>
#include <cmath>
namespace usc {
namespace {
using Type=SettingType;
SettingRule number(double lo,double hi,bool integer=false){return {Type::Number,lo,hi,{},integer};}
SettingRule boolean(){return {Type::Boolean,0,1,{}};}
SettingRule text(){return {Type::Text,0,128,{}};}
SettingRule choice(std::string_view choices){return {Type::Choice,0,0,choices};}
std::string_view take(std::string_view &path) {
    const auto dot=path.find('.');const auto first=path.substr(0,dot);
    path=dot==path.npos?std::string_view{}:path.substr(dot+1);return first;
}
bool index(std::string_view part,size_t size,unsigned &out) {
    if(part.empty() || (part.size()>1 && part.front()=='0'))return false;
    auto result=std::from_chars(part.data(),part.data()+part.size(),out);
    return result.ec==std::errc{} && result.ptr==part.data()+part.size() && out<size;
}
std::optional<SettingRule> channelRule(std::string_view path) {
    if(path=="device")return text();
    if(path=="channel")return number(0,255,true);
    if(path=="inverted")return boolean();
    return {};
}
} // namespace
std::optional<SettingRule> deviceSettingRule(JsonVariantConst device,std::string_view path,bool includeRemote) {
    if(path=="label")return text();
    const std::string_view kind=device["kind"]|"",driver=device["driver"]|"";
    if(kind=="tuner") {
        if(path=="meterScale")return number(1,10000);
        if(path=="meterLog")return boolean();
        if(path=="meterStyle")return choice("bar|needle");
        if(path=="antennaNames.0" || path=="antennaNames.1")return text();
    }
    if(driver!="local" && driver!="simulation" && (!includeRemote || driver!="g5500_hud"))return {};
    if(kind=="rotator" && path.starts_with("settings.")) {
        path.remove_prefix(9);
        if(path=="model")return choice("G5500|G800DXA|G800SA");
        if(path=="speedEnabled" || path=="n1mmManualFollow" || path=="pstManualFollow" ||
           path=="gs232ManualFollow" || path=="rotctldManualFollow")return boolean();
        if(path=="controlHz")return number(50,200,true);
        if(path=="externalAzMode")return choice("shortest|mechanical");
        if(!path.starts_with("az") && !path.starts_with("el"))return {};
        path.remove_prefix(2);
        if(path=="SpeedPercent" || path=="StartSpeedPercent" || path=="ApproachSpeedPercent")return number(1,100,true);
        if(path=="AccelerationMs" || path=="DecelerationMs")return number(100,10000,true);
        if(path=="SlowdownDegrees")return number(1,90,true);
        if(path=="CoastDegrees")return number(0,90);
        if(path=="DecelerationFactor")return number(.1,10);
        if(path=="RegulatorMode")return choice("simple|cascade");
        if(!path.starts_with("Motion"))return {};
        path.remove_prefix(6);
        if(path=="KickEnabled" || path=="HoldEnabled")return boolean();
        for(auto f:forkrot::motionRealFields)if(path==f.name)return number(f.lo,f.hi);
        for(auto f:forkrot::motionIntFields)if(path==f.name)return number(f.lo,f.hi,true);
        return {};
    }
    if(kind=="rotator" && path.starts_with("axes.")) {
        path.remove_prefix(5);unsigned axis;
        if(!index(take(path),device["axes"].size(),axis))return {};
        if(path=="minimum" || path=="maximum")return number(-10000,10000);
        if(path=="rawMin" || path=="rawMax")return number(0,1);
        if(path=="calibrated")return boolean();
        const auto group=take(path);
        if(group=="points") {
            unsigned point;if(!index(take(path),device["axes"][axis]["points"].size(),point))return {};
            if(path=="raw")return number(0,1);
            if(path=="angle")return number(-10000,10000);
            return {};
        }
        if((group=="positive" || group=="negative" || group=="speed" || group=="feedback") &&
           !device["axes"][axis][std::string(group)].isNull())return channelRule(path);
        return {};
    }
    if(kind=="tuner") {
        if(path=="voltage")return number(1,30);
        if(path=="tuningSettings.auto_fallback" || path=="antennaSettings.enabled")return boolean();
        if(path=="tuningSettings.swr_threshold")return number(1.1,10);
        constexpr std::string_view bands="antennaSettings.bands.";
        if(path.starts_with(bands)) {unsigned band;if(index(path.substr(bands.size()),11,band))return choice("0|1|2");}
    }
    if(kind=="matrix" && path.starts_with("matrix.")) {
        path.remove_prefix(7);
        if(path=="requirePtt" || path=="requireTci" || path=="useInhibit" || path=="latching")return boolean();
        if(path=="breakMs" || path=="settleMs" || path=="pulseMs" || path=="timeoutMs")return number(5,30000,true);
        return {};
    }
    const auto list=take(path);
    if(list=="outputs" || list=="ptt" || list=="inhibit" || list=="feedback") {
        unsigned channel;
        if(index(take(path),device[std::string(list)].size(),channel))return channelRule(path);
    }
    return {};
}
std::string validateSettingValue(const SettingRule &rule,JsonVariantConst value,bool legacy) {
    if(legacy && value.isNull())return {};
    if(rule.type==Type::Number) {
        double n=value.as<double>();
        if(!value.is<double>()) {
            float parsed;
            if(!legacy || !value.is<const char *>() || !forkrot::number(value.as<const char *>(),parsed))return "setting_range";
            n=parsed;
        }
        if(!std::isfinite(n) || n<rule.minimum || n>rule.maximum)return "setting_range";
        if(rule.integer && n!=std::floor(n))return "setting_integer";
    } else if(rule.type==Type::Boolean && !value.is<bool>()) {
        const auto s=value.as<std::string>();
        if(!legacy || (s!="0" && s!="1" && s!="true" && s!="false"))return "setting_boolean";
    } else if(rule.type==Type::Text) {
        if(!value.is<const char *>() || value.as<std::string>().size()>128)return "setting_text";
    } else if(rule.type==Type::Choice) {
        const auto selected=value.as<std::string>();auto choices=rule.choices;bool found=false;
        while(!choices.empty()) {
            const auto end=choices.find('|');found|=selected==choices.substr(0,end);
            if(end==choices.npos)break;
            choices.remove_prefix(end+1);
        }
        if(!found)return "setting_choice";
    }
    return {};
}
namespace {
std::string checkTree(JsonVariantConst device,JsonVariantConst value,const std::string &path,unsigned depth=0) {
    if(depth>6)return "setting_depth";
    if(auto rule=deviceSettingRule(device,path))return validateSettingValue(*rule,value,true);
    if(value.is<JsonObjectConst>())for(auto item:value.as<JsonObjectConst>()) {
        if(auto error=checkTree(device,item.value(),path+"."+item.key().c_str(),depth+1);!error.empty())return error;
    }
    if(value.is<JsonArrayConst>())for(unsigned i=0;i<value.size();++i)
        if(auto error=checkTree(device,value[i],path+"."+std::to_string(i),depth+1);!error.empty())return error;
    return {};
}
}
std::string validateDeviceSettings(JsonVariantConst device) {
    // Validate stored values without constructing fonts, labels or the UI catalogue.
    // Проверка значений не строит подписи и каталог полей интерфейса.
    for(const char *key:{"label","voltage","meterScale","meterLog","meterStyle","antennaNames","settings",
                         "tuningSettings","antennaSettings","axes","outputs","ptt","inhibit","feedback"})
        if(auto error=checkTree(device,device[key],key);!error.empty())return error;
    for(const char *key:{"requirePtt","requireTci","useInhibit","latching","breakMs","settleMs","pulseMs","timeoutMs"})
        if(auto error=checkTree(device,device["matrix"][key],std::string("matrix.")+key);!error.empty())return error;
    if(std::string_view(device["kind"]|"")=="rotator") {
        const auto settings=device["settings"];
        if(!settings["controlHz"].isNull() && !forkrot::validMotionHz(settings["controlHz"]|0u))return "control_frequency";
        for(unsigned axis=0;axis<2;++axis) {
            const std::string prefix=axis?"el":"az";forkrot::MotionSettings motion;
            for(auto field:forkrot::motionRealFields)if(!settings[prefix+"Motion"+field.name].isNull())motion.*field.member=settings[prefix+"Motion"+field.name];
            for(auto field:forkrot::motionIntFields)if(!settings[prefix+"Motion"+field.name].isNull())motion.*field.member=settings[prefix+"Motion"+field.name];
            if(!motion.valid())return "motion_settings";
        }
    }
    return {};
}
} // namespace usc
