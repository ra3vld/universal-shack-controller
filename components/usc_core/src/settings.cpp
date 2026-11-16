// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/settings.hpp"
#include "motion.hpp"
#include <cctype>
#include <cmath>
#include <tuple>
namespace usc {
JsonVariant settingValue(JsonVariant root, std::string_view path) {
    for (;;) {
        auto dot = path.find('.');
        std::string key(path.substr(0, dot));
        bool number = !key.empty();
        for (auto c : key) number &= c >= '0' && c <= '9';
        if (number) {
            auto child = root[unsigned(std::stoul(key))];
            root = child.isUnbound() ? child.to<JsonVariant>() : child.as<JsonVariant>();
        } else {
            auto child = root[key];
            root = child.isUnbound() ? child.to<JsonVariant>() : child.as<JsonVariant>();
        }
        if (dot == path.npos) return root;
        path.remove_prefix(dot + 1);
    }
}
namespace {
std::string fieldRu(std::string_view name) {
    for(auto [key,text]:{std::pair{"SpeedPercent","Скорость (%)"},{"StartSpeedPercent","Стартовая скорость (%)"},
        {"ApproachSpeedPercent","Скорость подхода (%)"},{"AccelerationMs","Время разгона (мс)"},{"DecelerationMs","Время торможения (мс)"},
        {"KickEnabled","Стартовый импульс"},{"HoldEnabled","Активное удержание"},{"OutputLimitPercent","Ограничение выхода (%)"},
        {"KickPercent","Выход при старте (%)"},{"MovementDegrees","Порог движения (градусы)"},{"Velocity","Скорость (градусы/с)"},
        {"Acceleration","Ускорение"},{"Deceleration","Замедление"},{"Jerk","Рывок"},
        {"PositionKp","Позиция Kp"},{"PositionKi","Позиция Ki"},{"PositionKd","Позиция Kd"},
        {"VelocityKp","Скорость Kp"},{"VelocityKi","Скорость Ki"},{"VelocityKd","Скорость Kd"},
        {"Feedforward","Упреждение"},{"PositionTolerance","Допуск положения (градусы)"},{"HoldResumeDegrees","Возобновление удержания (градусы)"},
        {"StoppedVelocity","Порог скорости покоя"},{"SustainingPercent","Поддерживающий выход (%)"},{"KickMs","Длительность старта (мс)"},
        {"KickReleaseMs","Пауза после старта (мс)"},{"VelocityWindowMs","Окно скорости (мс)"},{"DerivativeFilterMs","Фильтр производной (мс)"},
        {"FeedbackTimeoutMs","Тайм-аут датчика (мс)"},{"SettleMs","Установление (мс)"},{"HoldReverseMs","Пауза реверса удержания (мс)"},
        {"StallMs","Тайм-аут остановки (мс)"}})if(name==key)return text;
    return std::string(name);
}
struct FieldBuilder {
    std::vector<SettingField> &fields;
    [[gnu::noinline]] void operator()(std::string path,std::string en,std::string ru,std::string type="number",
                   double lo=0,double hi=10000,std::string choices="",std::string group="Device") const {
        fields.push_back({std::move(path),std::move(en),std::move(ru),std::move(type),std::move(choices),std::move(group),lo,hi});
    }
};
}
namespace {
[[gnu::noinline]] void calibrationFields(JsonVariantConst d,std::vector<SettingField> &fields) {
    FieldBuilder add{fields};
        unsigned i = 0;
        for (auto axis : d["axes"].as<JsonArrayConst>()) {
            (void)axis;
            auto p = "axes." + std::to_string(i++) + ".";
            const std::string axisName=i==1?"AZ ":"EL ";
            for (auto [f,en,ru] : {std::tuple{"minimum","Minimum angle","Минимальный угол"},{"maximum","Maximum angle","Максимальный угол"},
                                   {"rawMin","Sensor at minimum","Датчик на минимуме"},{"rawMax","Sensor at maximum","Датчик на максимуме"}})
                add(p+f,axisName+en,axisName+ru,"number",std::string_view(f).starts_with("raw")?0:-10000,
                    std::string_view(f).starts_with("raw")?1:10000,"","Calibration / Калибровка");
            add(p + "calibrated", axisName+"Calibration confirmed", axisName+"Калибровка подтверждена", "bool",0,1,"","Calibration / Калибровка");
            for(auto [key,en,ru]:{std::tuple{"positive","Positive output","Выход вперёд"},{"negative","Negative output","Выход назад"},
                                 {"speed","Speed / enable","Скорость / разрешение"},{"feedback","Position sensor","Датчик положения"}})
                if(!axis[key].isNull()) {
                    const auto path=p+key+".";
                    add(path+"device",axisName+en+" I/O",axisName+ru+" I/O","text",0,0,"","I/O");
                    add(path+"channel",axisName+en+" channel",axisName+ru+" канал","number",0,255,"","I/O");
                    add(path+"inverted",axisName+en+" inverted",axisName+ru+" инверсия","bool",0,1,"","I/O");
                }
            unsigned point=0;
            for(auto item:axis["points"].as<JsonArrayConst>()) {
                (void)item;auto path=p+"points."+std::to_string(point)+".";const auto label=axisName+std::to_string(++point)+" ";
                add(path+"raw",label+"Sensor",label+"Датчик","number",0,1,"","Calibration / Калибровка");
                add(path+"angle",label+"Angle",label+"Угол","number",-10000,10000,"","Calibration / Калибровка");
            }
        }
}
[[gnu::noinline]] void rotatorFields(JsonVariantConst,std::vector<SettingField> &fields) {
    FieldBuilder add{fields};
        add("settings.model", "Model", "Модель", "select", 0, 0, "G5500|G800DXA|G800SA");
        add("settings.speedEnabled", "Variable speed", "Регулировка скорости", "bool");
        add("settings.controlHz", "Control frequency (Hz)", "Частота управления (Гц)", "number", 50, 200);
        add("settings.externalAzMode", "External azimuth", "Внешний азимут", "select", 0, 0, "shortest|mechanical");
        for (const char *p : {"n1mm", "pst", "gs232", "rotctld"})
            add(std::string("settings.") + p + "ManualFollow", std::string(p) + " manual follow", std::string(p) + " слежение в ручном режиме", "bool");
        for (unsigned axis = 0; axis < 2; ++axis) {
            const std::string prefix = axis ? "el" : "az", group = axis ? "EL" : "AZ";
            for (const char *f : {"SpeedPercent", "StartSpeedPercent", "ApproachSpeedPercent"})
                add("settings." + prefix + f, group + " " + f, group + " " + fieldRu(f), "number", 1, 100, "", group);
            for (const char *f : {"AccelerationMs", "DecelerationMs"})
                add("settings." + prefix + f, group + " " + f, group + " " + fieldRu(f), "number", 100, 10000, "", group);
            add("settings." + prefix + "SlowdownDegrees", group + " slowdown (degrees)", group + " торможение (градусы)", "number", 1, 90, "", group);
            add("settings." + prefix + "CoastDegrees", group + " coast (degrees)", group + " выбег (градусы)", "number", 0, 90, "", group);
            add("settings." + prefix + "DecelerationFactor", group + " deceleration factor", group + " коэффициент торможения", "number", .1, 10, "", group);
            add("settings." + prefix + "RegulatorMode", group + " regulator", group + " регулятор", "select", 0, 0, "simple|cascade", group);
            for (const char *f : {"KickEnabled", "HoldEnabled"})
                add("settings." + prefix + "Motion" + f, group + " " + f, group + " " + fieldRu(f), "bool", 0, 1, "", group);
            for (const auto &f : forkrot::motionRealFields)
                add("settings." + prefix + "Motion" + f.name, group + " " + f.name, group + " " + fieldRu(f.name), "number", f.lo, f.hi, "", group);
            for (const auto &f : forkrot::motionIntFields)
                add("settings." + prefix + "Motion" + f.name, group + " " + f.name, group + " " + fieldRu(f.name), "number", f.lo, f.hi, "", group);
        }
}
}
namespace {
[[gnu::noinline]] void tunerFields(JsonVariantConst ,std::vector<SettingField> &fields) {
    FieldBuilder add{fields};
        add("voltage", "Supply voltage (V)", "Питание (В)", "number", 1, 30);
        add("tuningSettings.auto_fallback", "Full tune fallback", "Полная настройка при неудаче", "bool");
        add("tuningSettings.swr_threshold", "SWR threshold", "Порог КСВ", "number", 1.1, 10);
        add("antennaSettings.enabled", "Automatic antenna", "Автовыбор антенны", "bool");
        const char *bands[] = {"160m","80m","60m","40m","30m","20m","17m","15m","12m","10m","6m"};
        for (unsigned i = 0; i < 11; ++i)
            add("antennaSettings.bands." + std::to_string(i), bands[i], bands[i], "select", 0, 0, "0|1|2", "Bands / Диапазоны");
}
}
namespace {
[[gnu::noinline]] void matrixFields(JsonVariantConst ,std::vector<SettingField> &fields) {
    FieldBuilder add{fields};
        for (auto f : {"requirePtt", "requireTci", "useInhibit", "latching"})
            add(std::string("matrix.") + f, f, f, "bool");
        for (auto f : {"breakMs", "settleMs", "pulseMs", "timeoutMs"})
            add(std::string("matrix.") + f, std::string(f) + " (ms)", std::string(f) + " (мс)", "number", 5, 30000);
}
}
std::vector<SettingField> deviceSettingFields(JsonVariantConst d,bool includeRemote) {
    std::vector<SettingField> fields; FieldBuilder add{fields};
    add("label", "Name", "Имя", "text");
    std::string kind = d["kind"] | "", driver = d["driver"] | "";
    if(kind=="tuner") {
        add("antennaNames.0","Antenna 1 name","Имя антенны 1","text");
        add("antennaNames.1","Antenna 2 name","Имя антенны 2","text");
        add("meterScale", "Power scale (W)", "Шкала мощности (Вт)", "number", 1, 10000);
        add("meterLog", "Logarithmic scale", "Логарифмическая шкала", "bool");
        add("meterStyle", "Meter style", "Вид шкалы", "select", 0, 0, "bar|needle");
    }
    const bool local = driver == "local" || driver == "simulation";
    if (!local && (!includeRemote || driver != "g5500_hud")) return fields;
    if(kind=="rotator"){rotatorFields(d,fields);calibrationFields(d,fields);}
    if(kind=="tuner")tunerFields(d,fields);
    if(kind=="matrix")matrixFields(d,fields);
    for (const char *list : {"outputs", "ptt", "inhibit", "feedback"}) {
        unsigned i = 0;
        for (auto channel : d[list].as<JsonArrayConst>()) {
            (void)channel;
            auto p = std::string(list) + "." + std::to_string(i++) + ".";
            add(p + "device", p + "I/O", p + "I/O", "text", 0, 0, "", "I/O");
            add(p + "channel", p + "channel", p + "канал", "number", 0, 255, "", "I/O");
            add(p + "inverted", p + "inverted", p + "инверсия", "bool", 0, 1, "", "I/O");
        }
    }
    return fields;
}
void normalizeDeviceSettings(JsonVariant device) {
    if (std::string_view(device["kind"] | "") != "tuner") return;
    auto tuning = device["tuningSettings"];
    if (!tuning.isNull()) {
        if (tuning["auto_fallback"].isNull()) tuning["auto_fallback"] = false;
        if (tuning["swr_threshold"].isNull()) tuning["swr_threshold"] = 2.;
    }
    auto antennas = device["antennaSettings"];
    if (!antennas.isNull()) {
        if (antennas["enabled"].isNull()) antennas["enabled"] = false;
        auto bands = antennas["bands"].as<JsonArray>();
        if (bands.isNull()) bands = antennas["bands"].to<JsonArray>();
        while (bands.size() < 11) bands.add(0);
        for (auto band : bands) if (band.isNull()) band.set(0);
    }
}
std::string settingsCatalog(const Configuration &c) {
    JsonDocument d;
    for (auto device : c.devices.as<JsonArrayConst>()) {
        auto list = d[device["id"].as<std::string>()].to<JsonArray>();
        for (const auto &f : deviceSettingFields(device,true)) {
            auto o = list.add<JsonObject>();
            o["path"] = f.path; o["en"] = f.en; o["ru"] = f.ru; o["type"] = f.type;
            o["choices"] = f.choices; o["group"] = f.group; o["min"] = f.minimum; o["max"] = f.maximum;
        }
    }
    std::string out; serializeJson(d,out); return out;
}
}
