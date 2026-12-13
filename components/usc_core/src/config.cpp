#include "usc/config.hpp"
#include "usc/inputs.hpp"
#include "usc/wifi.hpp"
#include <algorithm>
#include <set>
#include <charconv>
#include <tuple>
#include "antenna_settings.h"
#include "tuning_settings.h"
#include "usc/settings.hpp"
#include "usc/display.hpp"
#include "usc/firmware.hpp"
namespace usc {
static bool uintField(JsonVariantConst obj, const char *key, unsigned &out) {
    auto v = obj[key];
    if (!v.is<unsigned>())
        return false;
    out = v.as<unsigned>();
    return true;
}
bool decodeLayout(JsonVariantConst obj, Layout &out, std::string &error) {
    Layout l;
    l.pages.clear();
    if (!obj.is<JsonObjectConst>() || !obj["version"].is<unsigned>() ||
        !obj["pages"].is<JsonArrayConst>()) {
        error = "layout_schema";
        return false;
    }
    l.version = obj["version"];
    l.revision = obj["revision"] | 0u;
    for (auto p : obj["pages"].as<JsonArrayConst>()) {
        Page page;
        page.id = p["id"] | "";
        page.name = p["name"] | "";
        if (!uintField(p, "viewportCols", page.viewportCols) ||
            !uintField(p, "viewportRows", page.viewportRows) || !uintField(p, "cols", page.cols) ||
            !uintField(p, "rows", page.rows) || !p["widgets"].is<JsonArrayConst>()) {
            error = "page_schema";
            return false;
        }
        for (auto v : p["widgets"].as<JsonArrayConst>()) {
            Widget w;
            w.id = v["id"] | "";
            w.type = v["type"] | "";
            w.device = v["device"] | "";
            if (!uintField(v, "col", w.col) || !uintField(v, "row", w.row) ||
                !uintField(v, "cols", w.cols) || !uintField(v, "rows", w.rows)) {
                error = "widget_schema";
                return false;
            }
            std::string scale = v["scale"] | "fit";
            if (scale != "fit" && scale != "stretch" && scale != "adaptive") {
                error = "widget_scale";
                return false;
            }
            w.scale = scale == "stretch"    ? ScaleMode::Stretch
                      : scale == "adaptive" ? ScaleMode::Adaptive
                                            : ScaleMode::Fit;
            w.parameter = v["parameter"] | "";
            w.index = v["index"] | 0;
            if (v["action"].is<const char *>() &&
                !parseOp(v["action"].as<const char *>(), w.action)) {
                error = "widget_action";
                return false;
            }
            page.widgets.push_back(std::move(w));
        }
        l.pages.push_back(std::move(page));
    }
    error = validate(l);
    if (!error.empty())
        return false;
    out = std::move(l);
    return true;
}
void encodeLayout(JsonVariant obj, const Layout &l) {
    obj["version"] = l.version;
    obj["revision"] = l.revision;
    auto pages = obj["pages"].to<JsonArray>();
    for (const auto &p : l.pages) {
        auto page = pages.add<JsonObject>();
        page["id"] = p.id;
        page["name"] = p.name;
        page["viewportCols"] = p.viewportCols;
        page["viewportRows"] = p.viewportRows;
        page["cols"] = p.cols;
        page["rows"] = p.rows;
        auto widgets = page["widgets"].to<JsonArray>();
        for (const auto &w : p.widgets) {
            auto v = widgets.add<JsonObject>();
            v["id"] = w.id;
            v["type"] = w.type;
            v["device"] = w.device;
            v["col"] = w.col;
            v["row"] = w.row;
            v["cols"] = w.cols;
            v["rows"] = w.rows;
            v["scale"] = w.scale == ScaleMode::Stretch    ? "stretch"
                         : w.scale == ScaleMode::Adaptive ? "adaptive"
                                                          : "fit";
            v["parameter"] = w.parameter;
            v["action"] = name(w.action);
            v["index"] = w.index;
        }
    }
}
bool decodeConfig(std::string_view bytes, Configuration &out, std::string &error) {
    if (bytes.size() > 128 * 1024) {
        error = "config_too_large";
        return false;
    }
    JsonDocument d;
    if (deserializeJson(d, bytes.data(), bytes.size()) || !d["version"].is<unsigned>() ||
        d["version"].as<unsigned>() != 1) {
        error = "config_version";
        return false;
    }
    Configuration c;
    c.revision = d["revision"] | 0u;
    if (!decodeLayout(d["layout"], c.layout, error))
        return false;
    c.hardware.set(d["hardware"]);
    c.devices.set(d["devices"]);
    c.network.set(d["network"]);
    c.automation.set(d["automation"]);
    c.setup.set(d["setup"]);
    c.controls.set(d["controls"]);
    error = validateConfiguration(c);
    if (!error.empty())
        return false;
    out = std::move(c);
    return true;
}
std::string encodeConfig(const Configuration &c, bool secrets) {
    JsonDocument d;
    d["version"] = c.version;
    d["revision"] = c.revision;
    encodeLayout(d["layout"].to<JsonObject>(), c.layout);
    d["hardware"].set(c.hardware);
    d["devices"].set(c.devices);
    d["network"].set(c.network);
    d["automation"].set(c.automation);
    d["setup"].set(c.setup);
    d["controls"].set(c.controls);
    if (!secrets) {
        for (const char *key :
             {"wifiPassword", "mqttPassword", "password", "peerKey", "apPassword"})
            d["network"].remove(key);
        const auto peers = d["network"]["peers"].as<JsonArray>();
        for (auto peer : peers)
            for (const char *key : {"password", "key"})
                peer.remove(key);
    }
    std::string s;
    serializeJson(d, s);
    return s;
}
namespace {
void references(JsonVariantConst value, const char *key, std::set<std::string> &ids) {
    if (value.is<JsonObjectConst>()) {
        if (value[key].is<const char *>()) ids.insert(value[key].as<std::string>());
        for (auto pair : value.as<JsonObjectConst>()) references(pair.value(), key, ids);
    } else
        for (auto item : value.as<JsonArrayConst>()) references(item, key, ids);
}
bool referenced(const Configuration &c, const char *key, const std::string &id) {
    std::set<std::string> ids;
    for (const auto *doc : {&c.devices, &c.controls, &c.hardware, &c.network, &c.automation, &c.setup})
        references(doc->as<JsonVariantConst>(), key, ids);
    return ids.contains(id);
}
} // namespace
bool devicesCanApplyLive(const Configuration &active, const Configuration &next) {
    if (active.network != next.network) return false;
    // Network tasks retain peer bindings and MQTT device routing until restart.
    // Local resources have explicit safe teardown/reinitialization lifecycles.
    auto remote = [](const JsonDocument &devices) {
        JsonDocument result;
        auto list = result.to<JsonArray>();
        for (auto device : devices.as<JsonArrayConst>()) {
            std::string_view driver = device["driver"] | "";
            if (driver != "local" && driver != "simulation") list.add(device);
        }
        return result;
    };
    return remote(active.devices) == remote(next.devices);
}
bool removeDevice(Configuration &c, std::string_view id, std::string &error) {
    error.clear();
    Configuration next = c;
    auto devices = next.devices.as<JsonArray>();
    bool found = false;
    std::set<std::string> io, peers, buses;
    for (size_t i = devices.size(); i-- > 0;)
        if (id == (devices[i]["id"] | "")) {
            references(devices[i], "device", io);
            references(devices[i], "peer", peers);
            devices.remove(i);
            found = true;
        }
    if (!found) { error = "device_not_found"; return false; }
    const bool reportTarget=id==std::string_view(next.network["reportDevice"]|(next.network["legacyDevice"]|""));
    const bool bluetoothTarget=id==std::string_view(next.network["bluetooth"]["device"]|(next.network["legacyDevice"]|""));
    if(id==(next.network["legacyDevice"]|""))next.network.remove("legacyDevice");
    if(reportTarget){next.network.remove("reportDevice");next.network.remove("reportHost");}
    if(bluetoothTarget)next.network["bluetooth"]["mode"]="disabled";

    for (auto &page : next.layout.pages)
        std::erase_if(page.widgets, [&](const auto &widget) { return widget.device == id; });
    auto webWidgets=next.setup["webWidgets"].as<JsonArray>();
    for(size_t i=webWidgets.size();i-- >0;)
        if(id==(webWidgets[i]["device"]|""))webWidgets.remove(i);
    auto controls = next.controls.as<JsonArray>();
    for (size_t i = controls.size(); i-- > 0;)
        if (id == (controls[i]["target"] | "")) {
            references(controls[i], "device", io);
            controls.remove(i);
        }
    auto rules = next.automation.as<JsonArray>();
    for (size_t i = rules.size(); i-- > 0;)
        if (id == (rules[i]["device"] | "")) rules.remove(i);
    auto resources = next.hardware["io"].as<JsonArray>();
    for (size_t i = resources.size(); i-- > 0;) {
        std::string resource = resources[i]["id"] | "";
        if (io.contains(resource) && !referenced(next, "device", resource)) {
            references(resources[i], "bus", buses);
            resources.remove(i);
        }
    }
    auto connections = next.network["peers"].as<JsonArray>();
    for (size_t i = connections.size(); i-- > 0;) {
        std::string peer = connections[i]["id"] | "";
        if ((peers.contains(peer) && !referenced(next, "peer", peer)) || id==(connections[i]["device"]|"")) connections.remove(i);
    }
    auto busList = next.hardware["buses"].as<JsonArray>();
    for (size_t i = busList.size(); i-- > 0;) {
        std::string bus = busList[i]["id"] | "";
        if (buses.contains(bus) && !referenced(next, "bus", bus)) busList.remove(i);
    }
    error = validateConfiguration(next);
    if (!error.empty()) return false;
    c = std::move(next);
    return true;
}
std::string validateConfiguration(const Configuration &c) {
    const auto fw=c.setup["firmware"];
    if(!fw.isNull()) {
        const std::string repository=fw["repository"]|"",asset=fw["asset"]|"universal_shack_controller-jc4880p4.bin";
        if((!repository.empty()&&!validRepository(repository))||!validFirmwareAsset(asset))return "release_settings";
    }
    if(!c.network["haDiscovery"].isNull()&&!c.network["haDiscovery"].is<bool>())return "ha_discovery";
    if(!std::string_view(c.network["reportHost"]|"").empty()) {
        uint32_t address;if(!parseIpv4(c.network["reportHost"]|"",address)||!address||address==0xffffffff)return "report_host";
        const unsigned port=c.network["reportPort"]|12040u,interval=c.network["reportIntervalMs"]|1000u;
        if(!port||port>65535||interval<200||interval>60000)return "report_settings";
        const std::string target=c.network["reportDevice"]|c.network["legacyDevice"]|"";
        bool found=false;for(auto device:c.devices.as<JsonArrayConst>())if(target==(device["id"]|"")&&std::string_view(device["kind"]|"")=="rotator")found=true;
        if(!found)return "report_device";
    }
    if (c.version != 1)
        return "config_version";
    if(!c.setup["brightness"].isNull() && (!c.setup["brightness"].is<unsigned>() ||
        c.setup["brightness"].as<unsigned>()<5 || c.setup["brightness"].as<unsigned>()>100))return "brightness_range";
    if (!c.setup.isNull() && (!c.setup.is<JsonObjectConst>() ||
                              (!c.setup["completed"].isNull() && !c.setup["completed"].is<bool>())))
        return "setup_schema";
    if (auto error = validateInputs(c); !error.empty())
        return error;
    if (auto error = validateDisplay(c); !error.empty())
        return error;
    if (auto e = validate(c.layout); !e.empty())
        return e;
    if (!c.devices.is<JsonArrayConst>() || c.devices.size() > 32)
        return "devices_schema";
    std::set<std::string> ids;
    for (auto d : c.devices.as<JsonArrayConst>()) {
        std::string id = d["id"] | "", type = d["kind"] | "", driver = d["driver"] | "";
        if (id.empty() || id.size() > 48 ||
            id.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") !=
                std::string::npos ||
            !ids.insert(id).second)
            return "device_id";
        if (type != "rotator" && type != "tuner" && type != "matrix")
            return "device_kind";
        if (driver != "local" && driver != "simulation" && driver != "usc" &&
            driver != "g5500_hud" && driver != "ldg_http" && driver != "ldg_mqtt")
            return "device_driver";
        if(auto e=validateDeviceSettings(d);!e.empty())return e;
        if (type == "tuner") {
            ldg::AntennaSettings antennas;ldg::TuningSettings tuning;
            if (!d["antennaSettings"].isNull() && !ldg::parseAntennaSettings(d["antennaSettings"],antennas)) return "antenna_settings";
            if (!d["tuningSettings"].isNull() && !ldg::parseTuningSettings(d["tuningSettings"],tuning)) return "tuning_settings";
            if (!d["meterScale"].isNull() && (!d["meterScale"].is<double>() || d["meterScale"].as<double>() < 1 || d["meterScale"].as<double>() > 10000)) return "meter_scale";
        }
        if (type == "matrix" && (driver == "local" || driver == "simulation"))
            if (auto e = validate(decodeMatrix(d["matrix"])); !e.empty())
                return e;
    }
    if (!c.setup["webWidgets"].isNull()) {
        if (!c.setup["webWidgets"].is<JsonArrayConst>() || c.setup["webWidgets"].size()>256) return "web_widgets";
        std::set<std::string> widgetIds;
        for (auto w:c.setup["webWidgets"].as<JsonArrayConst>()) {
            const std::string id=w["id"]|"",device=w["device"]|"",type=w["type"]|"",size=w["size"]|"full";
            if(id.empty() || !widgetIds.insert(id).second || !ids.contains(device) ||
               (size!="full"&&size!="medium"&&size!="small") || !widgetSpec(type)) return "web_widget_identity";
            if(type!="value"&&type!="status"&&type!="button")
                for(auto d:c.devices.as<JsonArrayConst>())if(device==(d["id"]|"") && std::string_view(name(widgetSpec(type)->kind))!=(d["kind"]|""))return "web_widget_kind";
            if(type=="button"){Op op;if(!parseOp(w["action"]|"",op))return "web_widget_action";}
        }
    }
    if (!c.network["legacyDevice"].isNull() && std::string_view(c.network["legacyDevice"]|"")!="") {
        bool found=false;
        for(auto d:c.devices.as<JsonArrayConst>())if(std::string_view(c.network["legacyDevice"]|"")==std::string_view(d["id"]|""))
            found=std::string_view(d["kind"]|"")=="rotator" && (std::string_view(d["driver"]|"")=="local"||std::string_view(d["driver"]|"")=="simulation"||std::string_view(d["driver"]|"")=="g5500_hud");
        if(!found)return "legacy_device";
        std::set<unsigned> udp{c.network["udpPort"]|4535u},tcp;
        for(auto [key,port,isTcp]:{std::tuple{"n1mmPort",12040,false},{"pstPort",1234,false},{"gs232Port",4533,true},{"rotctldPort",4534,true}}) {
            auto value=c.network[key];if(!value.isNull()&&!value.is<unsigned>())return "legacy_port";
            const unsigned v=value|unsigned(port);if(!v)continue;
            if(v>65535||v==80||v==5353||!(isTcp?tcp:udp).insert(v).second)return "legacy_port_conflict";
        }
    }
    for (const auto &p : c.layout.pages)
        for (const auto &w : p.widgets) {
            if (!ids.contains(w.device))
                return "widget_device_missing";
            if (w.type == "value" || w.type == "button" || w.type == "status")
                continue;
            for (auto d : c.devices.as<JsonArrayConst>())
                if (w.device == (d["id"] | ""))
                    if (std::string_view(name(widgetSpec(w.type)->kind)) != (d["kind"] | ""))
                        return "widget_device_kind";
        }
    if (!c.automation.isNull() && (!c.automation.is<JsonArrayConst>() || c.automation.size() > 256))
        return "automation_schema";
    struct Rule {
        std::string device;
        unsigned input;
        uint64_t low, high;
    };
    std::vector<Rule> rules;
    for (auto value : c.automation.as<JsonArrayConst>()) {
        if (!value["input"].is<unsigned>() || !value["antenna"].is<int>() ||
            !value["fromHz"].is<uint64_t>() || !value["toHz"].is<uint64_t>())
            return "automation_fields";
        Rule rule{value["device"] | "", value["input"], value["fromHz"], value["toHz"]};
        bool found = false;
        for (auto device : c.devices.as<JsonArrayConst>())
            if (rule.device == (device["id"] | "")) {
                auto matrix = decodeMatrix(device["matrix"]);
                std::string_view driver = device["driver"] | "";
                found = std::string_view(device["kind"] | "") == "matrix" &&
                        (driver == "local" || driver == "simulation") &&
                        rule.input < matrix.inputs && value["antenna"].as<int>() >= -1 &&
                        value["antenna"].as<int>() < int(matrix.antennas);
            }
        if (!found || rule.low > rule.high)
            return "automation_target_or_range";
        for (const auto &old : rules)
            if (old.device == rule.device && old.input == rule.input && old.low <= rule.high &&
                rule.low <= old.high)
                return "automation_overlap";
        rules.push_back(rule);
    }
    if (!c.network["apPassword"].isNull()) {
        std::string password = c.network["apPassword"] | "";
        if (password.size() < 8 || password.size() > 63)
            return "ap_password_length";
    }
    if (auto error = validateWifi(decodeWifi(c.network), true); !error.empty())
        return error;
    if (!c.network["nodeId"].isNull()) {
        std::string id = c.network["nodeId"] | "";
        if (id.empty() || id.size() > 48 ||
            id.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != id.npos)
            return "network_node_id";
    }
    if ((c.network["mqttTls"] | true) == false && (c.network["mqttPort"] | 0) == 8883)
        return "mqtt_tls_required";
    return {};
}
bool decodeEpoch(JsonVariantConst v, uint64_t &epoch) {
    if (v.is<uint64_t>()) {
        epoch = v.as<uint64_t>();
        return true;
    }
    if (!v.is<const char *>())
        return false;
    std::string_view text = v.as<const char *>();
    if (text.empty() || text.size() > 20)
        return false;
    auto result = std::from_chars(text.data(), text.data() + text.size(), epoch);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}
bool decodeCommand(JsonVariantConst d, Command &c, std::string &error) {
    c.device = d["device"] | "";
    c.request = d["request"] | "";
    c.owner = d["owner"] | "";
    if (c.device.empty() || c.device.size() > 48 || c.request.empty() || c.request.size() > 64 ||
        !decodeEpoch(d["epoch"], c.epoch) || !d["expires"].is<uint32_t>() ||
        !parseOp(d["op"] | "", c.op)) {
        error = "command_schema";
        return false;
    }
    for (const char *key : {"a", "b"})
        if (!d[key].isNull() && !d[key].is<double>()) {
            error = "command_number";
            return false;
        }
    for (const char *key : {"index", "input"})
        if (!d[key].isNull() && !d[key].is<int>()) {
            error = "command_integer";
            return false;
        }
    if (c.owner.size() > 64 ||
        ((c.op == Op::Jog || c.op == Op::Release) &&
         (c.owner.empty() || (!d["gesture"].is<uint32_t>() || !d["serial"].is<uint32_t>() ||
                              d["serial"].as<uint32_t>() == 0)))) {
        error = "manual_owner_required";
        return false;
    }
    c.serial = d["serial"] | 0u;
    c.expires = d["expires"];
    c.a = d["a"] | 0.;
    c.b = d["b"] | 0.;
    c.index = d["index"] | 0;
    c.input = d["input"] | 0;
    c.gesture = d["gesture"] | 0u;
    c.leaseMs = d["leaseMs"] | 150u;
    if (!d["absoluteSpeed"].isNull() && !d["absoluteSpeed"].is<bool>()) {error="command_boolean";return false;}
    c.absoluteSpeed = d["absoluteSpeed"] | false;
    if(!d["external"].isNull()&&!d["external"].is<bool>()){error="command_boolean";return false;}
    c.external=d["external"]|false;
    c.label = d["label"] | "";
    if (c.label.size() > 48) { error="command_label"; return false; }
    if (!std::isfinite(c.a) || !std::isfinite(c.b) || c.leaseMs < 50 || c.leaseMs > 1000) {
        error = "command_value";
        return false;
    }
    return true;
}
void encodeSnapshot(JsonVariant d, const Snapshot &s) {
    d["pendingAz"] = s.pendingAz;
    d["pendingEl"] = s.pendingEl;
    d["id"] = s.id;
    d["label"] = s.label;
    d["kind"] = name(s.kind);
    d["epoch"] = std::to_string(s.epoch);
    d["sequence"] = s.sequence;
    d["ageMs"] = s.ageMs;
    d["connected"] = s.connected;
    d["busy"] = s.busy;
    d["txKnown"]=s.txKnown;d["txActive"]=s.txActive;d["frequencyHz"]=s.frequencyHz;d["band"]=s.band;
    d["simulated"] = s.simulated;
    d["evidence"] = unsigned(s.evidence);
    for (auto [key, v] : {std::pair{"az", s.az},
                          {"el", s.el},
                          {"targetAz", s.targetAz},
                          {"targetEl", s.targetEl},
                          {"speedAz", s.speedAz},
                          {"speedEl", s.speedEl},
                          {"forward", s.forward},
                          {"reflected", s.reflected},
                          {"swr", s.swr}}) {
        if (std::isfinite(v))
            d[key] = v;
        else
            d[key] = nullptr;
    }
    d["minimumAz"] = s.minimumAz;
    d["maximumAz"] = s.maximumAz;
    d["minimumEl"] = s.minimumEl;
    d["maximumEl"] = s.maximumEl;
    d["antenna"] = s.antenna;
    d["mode"] = s.mode;
    d["fault"] = s.fault;
    auto routes = d["routes"].to<JsonArray>();
    for (int r : s.routes)
        routes.add(r);
    auto cap = d["capabilities"].to<JsonObject>();
    cap["az"] = s.capabilities.az;
    cap["el"] = s.capabilities.el;
    cap["speed"] = s.capabilities.variableSpeed;
    cap["memoryTune"] = s.capabilities.memoryTune;
    cap["fullTune"] = s.capabilities.fullTune;
    cap["bypass"] = s.capabilities.bypass;
    cap["auto"] = s.capabilities.autoMode;
    cap["controlled"] = s.capabilities.controlledMode;
    cap["rf"] = s.capabilities.rf;
    cap["ports"] = s.capabilities.ports;
    cap["inputs"] = s.capabilities.inputs;
}
Channel decodeChannel(JsonVariantConst v) {
    return {v["device"] | "", v["channel"] | 0u, v["inverted"] | false};
}
MatrixConfig decodeMatrix(JsonVariantConst d) {
    MatrixConfig c;
    c.inputs = d["inputs"] | 1u;
    c.antennas = d["antennas"] | 6u;
    c.outputs = d["outputs"] | 6u;
    c.latching = d["latching"] | false;
    c.requirePtt = d["requirePtt"] | true;
    c.requireTci = d["requireTci"] | true;
    c.useInhibit = d["useInhibit"] | true;
    c.breakMs = d["breakMs"] | 100u;
    c.settleMs = d["settleMs"] | 100u;
    c.pulseMs = d["pulseMs"] | 50u;
    c.timeoutMs = d["timeoutMs"] | 5000u;
    if (c.outputs > 128)
        return c;
    for (auto v : d["safe"].as<JsonArrayConst>())
        c.safe.push_back(v.as<bool>());
    for (auto r : d["connections"].as<JsonArrayConst>()) {
        MatrixConnection v;
        v.input = r["input"] | 0u;
        v.antenna = r["antenna"] | 0u;
        for (auto b : r["bits"].as<JsonArrayConst>())
            v.bits.push_back(b.as<bool>());
        c.connections.push_back(std::move(v));
    }
    return c;
}
bool ConfigStore::load(std::string &error) {
    active_ = Configuration();
    trial_ = false;
    storage_.remove("candidate");
    std::string bytes;
    if (!storage_.read("good", bytes)) {
        active_.devices.to<JsonArray>();
        active_.hardware.to<JsonObject>();
        active_.network.to<JsonObject>();
        return true;
    }
    if (!decodeConfig(bytes, active_, error))
        return false;
    // A trial never survives an unconfirmed restart. The good record is authoritative.
    trial_ = false;
    return storage_.remove("candidate");
}
Result ConfigStore::stage(Configuration c, uint32_t expected, std::string &error) {
    if (expected != active_.revision)
        return Result::Conflict;
    error = validateConfiguration(c);
    if (!error.empty())
        return Result::Invalid;
    c.revision = active_.revision + 1;
    c.layout.revision = c.revision;
    auto bytes = encodeConfig(c);
    std::string read;
    if (!storage_.write("candidate", bytes) || !storage_.read("candidate", read) || read != bytes) {
        error = "storage_verify";
        return Result::Failed;
    }
    active_ = std::move(c);
    trial_ = true;
    return Result::Success;
}
Result ConfigStore::confirm(uint32_t revision, std::string &error) {
    if (!trial_ || revision != active_.revision)
        return Result::Conflict;
    auto bytes = encodeConfig(active_);
    std::string read;
    if (!storage_.write("good", bytes) || !storage_.read("good", read) || read != bytes) {
        error = "storage_verify";
        return Result::Failed;
    }
    trial_ = false;
    storage_.remove("candidate");
    return Result::Success;
}
Result ConfigStore::rollback(std::string &error) {
    return load(error) ? Result::Success : Result::Failed;
}
} // namespace usc
