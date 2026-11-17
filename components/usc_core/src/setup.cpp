// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/setup.hpp"
#include "usc/settings.hpp"
#include <algorithm>
namespace usc {
namespace {
std::string uniqueId(const Configuration &c, std::string prefix) {
    for (unsigned i = 1;; ++i) {
        auto id = prefix + std::to_string(i);
        bool used = false;
        for (auto d : c.devices.as<JsonArrayConst>())
            if (id == (d["id"] | ""))
                used = true;
        for (auto d : c.controls.as<JsonArrayConst>())
            if (id == (d["id"] | ""))
                used = true;
        for (auto d : c.hardware["io"].as<JsonArrayConst>())
            if (id == (d["id"] | ""))
                used = true;
        if (!used)
            return id;
    }
}
std::string uniquePeerId(JsonArrayConst peers, const std::string &base) {
    for (unsigned i = 1;; ++i) {
        auto id = i == 1 ? base : base + "_" + std::to_string(i);
        bool used = false;
        for (auto peer : peers)
            if (id == (peer["id"] | ""))
                used = true;
        if (!used)
            return id;
    }
}
JsonObject byId(JsonArray list, const std::string &id) {
    for (auto d : list)
        if (id == (d["id"] | ""))
            return d.as<JsonObject>();
    return {};
}
struct Builder {
    SetupProposal p;
    const BoardProfile &board;
    Builder(const Configuration &c, const BoardProfile &b) : board(b) {
        p.config = c;
    }
    JsonObject io(const std::string &suffix, const std::string &driver) {
        auto list = p.config.hardware["io"].as<JsonArray>();
        if (list.isNull())
            list = p.config.hardware["io"].to<JsonArray>();
        auto id = p.id + "_" + suffix;
        auto d = byId(list, id);
        if (d.isNull()) {
            d = list.add<JsonObject>();
            d["id"] = id;
            d["driver"] = driver;
            d["pins"].to<JsonArray>();
            d["safe"].to<JsonArray>();
            if (driver == "gpio") {
                d["outputs"].to<JsonArray>();
                d["pullups"].to<JsonArray>();
            }
            if (driver == "ledc")
                d["frequency"] = 20000;
        }
        return d;
    }
    void bind(JsonVariant target, const std::string &id, unsigned ch, bool inverted = false) {
        target["device"] = id;
        target["channel"] = ch;
        target["inverted"] = inverted;
    }
    void allocate(JsonVariant target, const std::string &label, PinRole role, bool input = false,
                  bool inverted = false) {
        auto free = freePins(board, p.config, role);
        if (free.empty()) {
            p.error = "no_free_pins";
            return;
        }
        auto driver = role == PinRole::Analog ? "adc" : role == PinRole::Pwm ? "ledc" : "gpio";
        auto d = io(driver, driver);
        unsigned index = d["pins"].size();
        d["pins"].add(free.front());
        if (role != PinRole::Analog) {
            if (role == PinRole::Pwm)
                d["safe"].add(inverted ? 1. : 0.);
            else {
                d["safe"].add(input || inverted);
                d["outputs"].add(!input);
                d["pullups"].add(input);
            }
        }
        std::string id = d["id"];
        bind(target, id, index, inverted);
        p.wiring.push_back({label, "io", id, "pins", int(index), free.front(), role, true});
    }
    void scalar(JsonObject d, const std::string &scope, const std::string &owner,
                const std::string &key, const std::string &label) {
        auto free = freePins(board, p.config, PinRole::Digital);
        if (free.empty()) {
            p.error = "no_free_pins";
            return;
        }
        d[key] = free.front();
        p.wiring.push_back({label, scope, owner, key, -1, free.front(), PinRole::Digital, true});
    }
    std::string bus() {
        for (auto b : p.config.hardware["buses"].as<JsonArrayConst>())
            if ((b["port"] | 99u) == 0 && (b["sda"] | -1) == 7 && (b["scl"] | -1) == 8)
                return b["id"].as<std::string>();
        auto list = p.config.hardware["buses"].as<JsonArray>();
        if (list.isNull())
            list = p.config.hardware["buses"].to<JsonArray>();
        auto d = list.add<JsonObject>();
        d["id"] = "panel_i2c";
        d["port"] = 0;
        d["sda"] = 7;
        d["scl"] = 8;
        return "panel_i2c";
    }
};
} // namespace
bool SetupProposal::setPin(unsigned index, int gpio, const BoardProfile &board, std::string &why) {
    if (index >= wiring.size() || !wiring[index].editable ||
        !board.supports(gpio, wiring[index].role) || !board.contact(gpio)) {
        why = "pin_capability";
        return false;
    }
    auto &w = wiring[index];
    if (w.scope == "signal") {
        JsonDocument locator; locator["device"]=w.owner; locator["signal"]=w.field; locator["index"]=w.index;
        auto binding=digitalBinding(config,locator);auto selected=decodeChannel(binding);
        if(w.gpio==gpio)return true;
        selected.device="@gpio";selected.channel=gpio;
        if(!assignDigital(config,binding,selected,w.field=="ptt",w.field=="inhibit",board,why))return false;
        w.gpio=gpio;return true;
    }
    auto used = assignedPins(config);
    if (gpio != w.gpio && used.contains(gpio)) {
        why = "pin_in_use:" + used[gpio];
        return false;
    }
    JsonObject item;
    if (w.scope == "io")
        item = byId(config.hardware["io"].as<JsonArray>(), w.owner);
    else if (w.scope == "device")
        item = byId(config.devices.as<JsonArray>(), w.owner);
    if (item.isNull()) {
        why = "pin_binding";
        return false;
    }
    if (w.index < 0)
        item[w.field] = gpio;
    else
        item[w.field][w.index] = gpio;
    w.gpio = gpio;
    return true;
}
namespace {
unsigned countChannel(JsonVariantConst v, std::string_view io, unsigned channel) {
    if (v.is<JsonObjectConst>()) {
        unsigned count = (io == (v["device"] | "") && (v["channel"] | 999u) == channel) ? 1 : 0;
        for (JsonPairConst p : v.as<JsonObjectConst>())
            count += countChannel(p.value(), io, channel);
        return count;
    }
    unsigned count = 0;
    for (auto x : v.as<JsonArrayConst>())
        count += countChannel(x, io, channel);
    return count;
}
} // namespace
bool SetupProposal::setChannel(unsigned wire, unsigned channel, std::string &error) {
    if (wire >= wiring.size()) {
        error = "pin_binding";
        return false;
    }
    auto &w = wiring[wire];
    JsonVariant binding;
    bool input = w.scope == "buttonChannel";
    if (input) {
        auto c = byId(config.controls.as<JsonArray>(), w.owner);
        binding = c["buttons"][w.index]["channel"].as<JsonVariant>();
    } else {
        auto d = byId(config.devices.as<JsonArray>(), w.owner);
        binding = w.scope == "axisChannel" ? d["axes"][w.index][w.field].as<JsonVariant>()
                                           : d[w.field][w.index].as<JsonVariant>();
    }
    std::string id = binding["device"] | "";
    unsigned old = binding["channel"] | 999u;
    auto io = byId(config.hardware["io"].as<JsonArray>(), id);
    if (io.isNull() || channel >= (io["channels"] | 16u)) {
        error = "pin_binding";
        return false;
    }
    auto count =
        countChannel(config.devices, id, channel) + countChannel(config.controls, id, channel);
    if (channel != old && count) {
        error = "channel_in_use";
        return false;
    }
    auto driver = std::string_view(io["driver"] | "");
    if (input && (driver != "pcf8575" || (io["outputs"][channel] | true))) {
        error = "control_button";
        return false;
    }
    if (channel == old)
        return true;
    if (!input) {
        if (driver == "pcf8575") {
            io["outputs"][old] = false;
            io["outputs"][channel] = true;
            io["safe"][old] = true;
            io["safe"][channel] = binding["inverted"] | false;
        } else if (driver == "pca9685") {
            io["safe"][old] = 0.;
            io["safe"][channel] = (binding["inverted"] | false) ? 1. : 0.;
        } else {
            io["safe"][old] = false;
            io["safe"][channel] = binding["inverted"] | false;
        }
    }
    binding["channel"] = channel;
    return true;
}
SetupProposal proposeDevice(const Configuration &c, const DeviceOptions &o,
                            const BoardProfile &board) {
    Builder b(c, board);
    b.p.id = uniqueId(c, o.kind == Kind::Rotator ? "rotor"
                         : o.kind == Kind::Tuner ? "tuner"
                                                 : "antennas");
    auto list = b.p.config.devices.as<JsonArray>();
    if (list.isNull())
        list = b.p.config.devices.to<JsonArray>();
    auto d = list.add<JsonObject>();
    d["id"] = b.p.id;
    d["label"] = o.label.empty() ? b.p.id : o.label;
    d["kind"] = name(o.kind);
    d["driver"] = o.backend == SetupBackend::Simulation ? "simulation" : "local";
    if (o.backend == SetupBackend::Simulation && o.kind != Kind::Matrix)
        return std::move(b.p);
    if (o.kind == Kind::Rotator) {
        unsigned style = o.backend == SetupBackend::SeparatePwm ? 1
                         : o.backend == SetupBackend::Bts7960   ? 2
                         : o.backend == SetupBackend::DirPwm    ? 3
                                                                : 0;
        d["drive"] = style;
        if (!o.axes || o.axes > 2)
            b.p.error = "rotator_axes";
        unsigned pwmChannel = 0;
        std::string pwmIo;
        if (style && o.pwmExpander) {
            auto io = b.io("pwm", "pca9685");
            pwmIo = io["id"].as<std::string>();
            auto bus = b.bus();
            io["bus"] = bus;
            io["address"] = o.address ? o.address : 0x40;
            io["frequency"] = 1000;
            for (unsigned i = 0; i < 16; ++i)
                io["safe"].add(0.);
            b.p.wiring.push_back({"PCA9685 / I2C " + std::to_string(o.address ? o.address : 0x40),
                                  "info", pwmIo, "", -1, -1, PinRole::Reserved, false});
            b.p.wiring.push_back({"SDA", "bus", bus, "sda", -1, 7, PinRole::SharedI2c, false});
            b.p.wiring.push_back({"SCL", "bus", bus, "scl", -1, 8, PinRole::SharedI2c, false});
        }
        for (unsigned i = 0; i < std::min(o.axes, 2u); ++i) {
            auto a = d["axes"].as<JsonArray>();
            if (a.isNull())
                a = d["axes"].to<JsonArray>();
            auto axis = a.add<JsonObject>();
            auto prefix = std::string(i ? "EL " : "AZ ");
            axis["minimum"] = 0;
            axis["maximum"] = i ? 180 : 450;
            axis["rawMin"] = 0.;
            axis["rawMax"] = 1.;
            axis["calibrated"] = false;
            axis["drive"] = style;
            auto allocate = [&](const char *field, const std::string &label, PinRole role) {
                if (role == PinRole::Pwm && !pwmIo.empty()) {
                    b.bind(axis[field].to<JsonVariant>(), pwmIo, pwmChannel++);
                    b.p.wiring.push_back(
                        {label, "axisChannel", b.p.id, field, int(i), -1, PinRole::Pwm, true});
                } else
                    b.allocate(axis[field].to<JsonVariant>(), label, role);
            };
            allocate("positive",
                     prefix + (style == 2   ? "RPWM"
                               : style == 3 ? "DIR"
                                            : "+"),
                     style == 2 ? PinRole::Pwm : PinRole::Digital);
            if (style != 3)
                allocate("negative", prefix + (style == 2 ? "LPWM" : "-"),
                         style == 2 ? PinRole::Pwm : PinRole::Digital);
            if (style)
                allocate("speed", prefix + (style == 2 ? "ENABLE" : "PWM"),
                         style == 2 ? PinRole::Digital : PinRole::Pwm);
            b.allocate(axis["feedback"].to<JsonVariant>(), prefix + "POSITION", PinRole::Analog,
                       true);
        }
        if (style) {
            d["settings"]["speedEnabled"] = "1";
            d["settings"]["azRegulatorMode"] = "simple";
            d["settings"]["elRegulatorMode"] = "simple";
        }
    } else if (o.kind == Kind::Tuner) {
        unsigned uart = 1;
        for (; uart <= 4; ++uart) {
            bool used = false;
            for (auto v : c.devices.as<JsonArrayConst>())
                if ((v["uart"] | 99u) == uart)
                    used = true;
            for (auto v : c.network["peers"].as<JsonArrayConst>())
                if ((v["uart"] | 99u) == uart)
                    used = true;
            if (!used)
                break;
        }
        if (uart > 4)
            b.p.error = "no_free_uart";
        d["uart"] = uart;
        d["baud"] = 38400;
        b.scalar(d, "device", b.p.id, "tx", "LDG RX <- TX");
        b.scalar(d, "device", b.p.id, "rx", "LDG TX -> RX");
    } else {
        if (!o.antennas || o.antennas > 32) {
            b.p.error = "matrix_antennas";
            return std::move(b.p);
        }
        auto m = d["matrix"];
        m["inputs"] = 1;
        m["antennas"] = o.antennas;
        m["outputs"] = o.antennas;
        m["requirePtt"] = o.ptt;
        m["requireTci"] = o.tci;
        m["useInhibit"] = o.inhibit;
        m["breakMs"] = 100;
        m["settleMs"] = 100;
        for (unsigned i = 0; i < o.antennas; ++i)
            m["safe"].add(false);
        for (unsigned i = 0; i < o.antennas; ++i) {
            auto r = m["connections"].add<JsonObject>();
            r["input"] = 0;
            r["antenna"] = i;
            for (unsigned j = 0; j < o.antennas; ++j)
                r["bits"].add(i == j);
        }
        if (o.backend == SetupBackend::Simulation)
            return std::move(b.p);
        if (o.backend == SetupBackend::Gpio) {
            for (unsigned i = 0; i < o.antennas; ++i)
                b.allocate(d["outputs"].add<JsonObject>(), "ANT " + std::to_string(i + 1),
                           PinRole::Digital, false, o.activeLow);
        } else {
            auto driver = o.backend == SetupBackend::Pcf8575   ? "pcf8575"
                          : o.backend == SetupBackend::Pca9685 ? "pca9685"
                                                               : "74hc595";
            if (o.antennas > 16 && o.backend != SetupBackend::Shift595)
                b.p.error = "expander_channels";
            auto io = b.io("relays", driver);
            io.remove("pins");
            auto id = io["id"].as<std::string>();
            unsigned count = o.backend == SetupBackend::Shift595 ? (o.antennas + 7) / 8 * 8 : 16;
            io["channels"] = count;
            if (o.backend == SetupBackend::Shift595) {
                for (auto key : {"data", "clock", "latch", "oe"})
                    b.scalar(io, "io", id, key, key);
            } else {
                auto bus = b.bus();
                io["bus"] = bus;
                io["address"] = o.address                            ? o.address
                                : o.backend == SetupBackend::Pcf8575 ? 0x20
                                                                     : 0x40;
                if (o.backend == SetupBackend::Pca9685)
                    io["frequency"] = 1000;
                b.p.wiring.push_back(
                    {std::string(driver) + " / I2C " + std::to_string(io["address"].as<unsigned>()),
                     "info", id, "", -1, -1, PinRole::Reserved, false});
                b.p.wiring.push_back({"SDA", "bus", bus, "sda", -1, 7, PinRole::SharedI2c, false});
                b.p.wiring.push_back({"SCL", "bus", bus, "scl", -1, 8, PinRole::SharedI2c, false});
            }
            for (unsigned i = 0; i < count; ++i) {
                if (o.backend == SetupBackend::Pca9685)
                    io["safe"].add(i < o.antennas && o.activeLow ? 1. : 0.);
                else
                    io["safe"].add(i < o.antennas ? o.activeLow
                                                  : o.backend == SetupBackend::Pcf8575);
                if (o.backend == SetupBackend::Pcf8575)
                    io["outputs"].add(i < o.antennas);
                if (i < o.antennas) {
                    b.bind(d["outputs"].add<JsonObject>(), id, i, o.activeLow);
                    b.p.wiring.push_back({"ANT " + std::to_string(i + 1), "channel", b.p.id,
                                          "outputs", int(i), -1, PinRole::Digital, true});
                }
            }
        }
        std::string newSignals;
        auto signal = [&](const char *field, const char *label, std::string resource, bool input) {
            auto binding=d[field].add<JsonObject>();
            if(resource.empty() || resource=="gpio") {
                b.allocate(binding,label,PinRole::Digital,input,input);
                if(b.p.error.empty()) { auto &w=b.p.wiring.back();w.scope="signal";w.owner=b.p.id;w.field=field;w.index=0; }
                if(!input && b.p.error.empty()) {
                    auto ch=decodeChannel(binding);byId(b.p.config.hardware["io"].as<JsonArray>(),ch.device)["safe"][ch.channel]=true;
                }
                return;
            }
            if(resource=="relay") resource=d["outputs"][0]["device"].as<std::string>();
            if(resource=="newpcf") {
                if(newSignals.empty()) {
                    newSignals=addButtonExpander(b.p.config,b.p.error);
                    auto io=byId(b.p.config.hardware["io"].as<JsonArray>(),newSignals);
                    b.p.wiring.push_back({"PCF8575 / I2C "+std::to_string(io["address"]|32u),"info",newSignals,"",-1,-1,PinRole::Reserved,false});
                    b.p.wiring.push_back({"SDA","bus",io["bus"]|"panel_i2c","sda",-1,7,PinRole::SharedI2c,false});
                    b.p.wiring.push_back({"SCL","bus",io["bus"]|"panel_i2c","scl",-1,8,PinRole::SharedI2c,false});
                }
                resource=newSignals;
            }
            auto choices=digitalChoices(b.p.config,input,{},board);
            auto found=std::find_if(choices.begin(),choices.end(),[&](const auto &v){return v.channel.device==resource && !v.used;});
            if(found==choices.end()){b.p.error="no_free_input_channel";return;}
            auto ch=found->channel;ch.inverted=input;
            if(assignDigital(b.p.config,binding,ch,input,!input,board,b.p.error))
                b.p.wiring.push_back({label,"signal",b.p.id,field,0,-1,PinRole::Digital,true});
        };
        if(o.ptt)signal("ptt","PTT",o.pttIo,true);
        if(o.inhibit)signal("inhibit","TX INHIBIT",o.inhibitIo,false);
        if (o.tci) {
            if ((!o.tciUri.starts_with("ws://") && !o.tciUri.starts_with("wss://")) ||
                o.tciUri.size() > 256)
                b.p.error = "tci_address";
            else
                b.p.config.network["tciUri"] = o.tciUri;
        }
    }
    return std::move(b.p);
}
SetupProposal proposeRemote(const Configuration &c, const DiscoveredDevice &found,
                            const std::string &key, const std::string &user,
                            const std::string &password) {
    SetupProposal p;
    p.config = c;
    p.id = uniqueId(c, found.kind == Kind::Rotator ? "rotor" : "tuner");
    auto list = p.config.devices.as<JsonArray>();
    if (list.isNull())
        list = p.config.devices.to<JsonArray>();
    auto d = list.add<JsonObject>();
    d["id"] = p.id;
    d["label"] = found.label.empty() ? p.id : found.label;
    d["kind"] = name(found.kind);
    auto peers = p.config.network["peers"].as<JsonArray>();
    if (peers.isNull())
        peers = p.config.network["peers"].to<JsonArray>();
    bool mqtt = found.transport == SearchTransport::Mqtt;
    std::string id = found.protocol == "usc" && mqtt ? found.node : p.id + "_peer";
    JsonObject peer;
    for (auto existing : peers) {
        bool same = false;
        if (found.protocol == "usc")
            same = mqtt ? std::string(existing["id"] | "") == found.node
                        : std::string(existing["host"] | "") == found.host &&
                              (existing["port"] | 4535u) == (found.port ? found.port : 4535);
        if (same && std::string_view(existing["transport"] | "") == (mqtt ? "mqtt" : "udp")) {
            peer = existing.as<JsonObject>();
            id = peer["id"].as<std::string>();
            break;
        }
    }
    for (auto old : c.devices.as<JsonArrayConst>()) {
        auto driver = std::string_view(old["driver"] | "");
        if (found.protocol == "g5500" && driver == "g5500_hud" &&
            std::string(old["node"] | "") == found.node) {
            p.error = "device_already_added";
            return p;
        }
        if (found.protocol == "usc" && driver == "usc" && id == (old["peer"] | "") &&
            found.remoteDevice == (old["remoteDevice"] | "")) {
            p.error = "device_already_added";
            return p;
        }
    }
    if (peer.isNull()) {
        // Peer entries can outlive a removed device, or still serve another one.
        // USC MQTT peer IDs identify remote nodes and must remain unchanged.
        if (found.protocol != "usc" || !mqtt)
            id = uniquePeerId(peers, id);
        peer = peers.add<JsonObject>();
    }
    peer["id"] = id;
    peer["protocol"] = found.protocol;
    d["peer"] = id;
    if (found.protocol == "g5500") {
        d["driver"] = "g5500_hud";
        d["node"] = found.node;
        peer["transport"] = mqtt ? "mqtt" : "udp";
        peer["host"] = found.host;
        peer["port"] = found.port ? found.port : 4534;
    } else if (found.protocol == "ldg") {
        d["driver"] = mqtt ? "ldg_mqtt" : "ldg_http";
        peer["transport"] = mqtt ? "ldg_mqtt" : "ldg_http";
        if (mqtt)
            peer["baseTopic"] = found.topic;
        else {
            peer["url"] = std::string(found.https || found.port == 443 ? "https://" : "http://") +
                          found.host + ":" + std::to_string(found.port ? found.port : 80);
            peer["username"] = user;
            peer["password"] = password;
        }
    } else {
        d["driver"] = "usc";
        d["remoteDevice"] = found.remoteDevice;
        peer["transport"] = mqtt ? "mqtt" : "udp";
        peer["host"] = found.host;
        peer["port"] = found.port ? found.port : 4535;
        std::string effectiveKey = key.empty() ? std::string(peer["key"] | "") : key;
        peer["key"] = effectiveKey;
        if (!mqtt && effectiveKey.size() < 16)
            p.error = "udp_peer_key_required";
    }
    return p;
}
SetupProposal proposeInputs(const Configuration &c, std::string_view target, bool buttons,
                            bool joystick, bool joystickButton, const BoardProfile &board,
                            std::string_view buttonIo, bool encoder) {
    Builder b(c, board);
    b.p.input = true;
    b.p.id = uniqueId(c, "input");
    if (!buttons && !joystick && !encoder) {
        b.p.error = "controls_empty";
        return std::move(b.p);
    }
    JsonVariantConst device;
    for (auto d : c.devices.as<JsonArrayConst>())
        if (target == (d["id"] | ""))
            device = d;
    if (device.isNull()) {
        b.p.error = "input_target";
        return std::move(b.p);
    }
    bool rotor = std::string_view(device["kind"] | "") == "rotator";
    if ((joystick || encoder) && !rotor) {
        b.p.error = "joystick_rotator_only";
        return std::move(b.p);
    }
    auto list = b.p.config.controls.as<JsonArray>();
    if (list.isNull())
        list = b.p.config.controls.to<JsonArray>();
    auto input = list.add<JsonObject>();
    input["id"] = b.p.id;
    input["target"] = target;
    input["kind"] = "local";
    if(encoder&&joystick){b.p.error="encoder_or_joystick";return std::move(b.p);}
    std::string selectedButtonIo(buttonIo);
    if (selectedButtonIo == "newpcf") {
        auto io = b.io("buttons", "pcf8575");
        io.remove("pins");
        io["channels"] = 16;
        io["bus"] = b.bus();
        unsigned address = 0x20;
        for (; address <= 0x27; ++address) {
            bool used = false;
            for (auto item : c.hardware["io"].as<JsonArrayConst>())
                if ((item["address"] | 0u) == address)
                    used = true;
            if (!used)
                break;
        }
        if (address > 0x27)
            b.p.error = "pcf_address";
        io["address"] = address;
        for (unsigned i = 0; i < 16; ++i) {
            io["safe"].add(true);
            io["outputs"].add(false);
        }
        selectedButtonIo = io["id"].as<std::string>();
        b.p.wiring.push_back({"PCF8575 / I2C " + std::to_string(address), "info", selectedButtonIo,
                              "", -1, -1, PinRole::Reserved, false});
        b.p.wiring.push_back({"SDA", "bus", "panel_i2c", "sda", -1, 7, PinRole::SharedI2c, false});
        b.p.wiring.push_back({"SCL", "bus", "panel_i2c", "scl", -1, 8, PinRole::SharedI2c, false});
    }
    auto addButton = [&](const char *action) {
        auto key = input["buttons"].add<JsonObject>();
        key["action"] = action;
        if (selectedButtonIo.empty())
            b.allocate(key["channel"].to<JsonVariant>(), action, PinRole::Digital, true, true);
        else {
            JsonObject io;
            for (auto item : b.p.config.hardware["io"].as<JsonArray>())
                if (selectedButtonIo == (item["id"] | ""))
                    io = item.as<JsonObject>();
            unsigned channel = 16;
            if (!io.isNull() && std::string_view(io["driver"] | "") == "pcf8575")
                for (unsigned i = 0; i < 16; ++i)
                    if (!(io["outputs"][i] | true)) {
                        bool used = false;
                        for (auto profile : b.p.config.controls.as<JsonArrayConst>())
                            for (auto old : profile["buttons"].as<JsonArrayConst>())
                                if (selectedButtonIo == (old["channel"]["device"] | "") &&
                                    (old["channel"]["channel"] | 99u) == i)
                                    used = true;
                        if (!used) {
                            channel = i;
                            break;
                        }
                    }
            if (channel == 16)
                b.p.error = "no_free_input_channel";
            else
                b.bind(key["channel"].to<JsonVariant>(), std::string(selectedButtonIo), channel,
                       true);
            if (channel < 16)
                b.p.wiring.push_back({action, "buttonChannel", b.p.id, "buttons",
                                      int(input["buttons"].size() - 1), -1, PinRole::Digital,
                                      true});
        }
    };
    if (buttons) {
        if (rotor) {
            addButton("az-");
            addButton("az+");
            if (device["axes"].size() != 1) {
                addButton("el-");
                addButton("el+");
            }
            addButton("stop");
        } else if (std::string_view(device["kind"] | "") == "tuner") {
            addButton("memory_tune");
            addButton("bypass");
            addButton("antenna");
        } else {
            addButton("route");
            addButton("disconnect");
        }
    }
    if (joystick) {
        auto j = input["joystick"];
        j["center"] = 0.5;
        j["deadzone"] = 0.15;
        j["hysteresis"] = 0.02;
        j["invertX"] = false;
        j["invertY"] = false;
        b.allocate(j["x"].to<JsonVariant>(), "JOYSTICK X", PinRole::Analog, true);
        if (device["axes"].size() != 1)
            b.allocate(j["y"].to<JsonVariant>(), "JOYSTICK Y", PinRole::Analog, true);
        if (joystickButton)
            addButton("stop");
    }
    if(encoder) {
        auto e=input["encoder"];e["axis"]=0;e["step"]=20.;e["inverted"]=false;
        b.allocate(e["a"].to<JsonVariant>(),"ENCODER A",PinRole::Digital,true);
        b.allocate(e["b"].to<JsonVariant>(),"ENCODER B",PinRole::Digital,true);
        if(joystickButton)b.allocate(e["button"].to<JsonVariant>(),"ENCODER STOP / AXIS",PinRole::Digital,true,true);
    }
    return std::move(b.p);
}
bool placeSetupWidget(Configuration &c, std::string_view id, Kind kind) {
    const std::string type = kind == Kind::Rotator ? "rotator.full"
                           : kind == Kind::Tuner ? "tuner.full" : "matrix.compact";
    const auto &spec = *widgetSpec(type);
    for (unsigned page = 0; page < 16; ++page) {
        if (page >= c.layout.pages.size()) {
            Page p;
            p.id = "setup-page-" + std::to_string(page + 1);
            p.cols = p.viewportCols = 5;
            p.rows = p.viewportRows = 3;
            c.layout.pages.push_back(p);
        }
        auto &p = c.layout.pages[page];
        if (p.cols < spec.minCols) continue;
        for (;;) {
            auto placement = defaultWidgetPlacement(p, spec);
            if (placement) {
                Widget w;
                w.id = std::string(id) + "-widget";
                w.type = type;
                w.device = id;
                w.col = placement->col;
                w.row = placement->row;
                w.cols = placement->cols;
                w.rows = placement->rows;
                p.widgets.push_back(std::move(w));
                if(auto web=c.setup["webWidgets"].as<JsonArray>();!web.isNull()) {
                    std::string widgetId="web-"+std::string(id);unsigned suffix=1;
                    auto exists=[&]{for(auto item:web)if(widgetId==(item["id"]|""))return true;return false;};
                    while(exists())widgetId="web-"+std::string(id)+"-"+std::to_string(++suffix);
                    auto widget=web.add<JsonObject>();widget["id"]=widgetId;widget["device"]=id;
                    widget["type"]=kind==Kind::Rotator?"rotator.full":kind==Kind::Tuner?"tuner.full":"matrix.full";
                    widget["size"]="full";
                }
                return true;
            }
            if (p.rows >= 64)
                break;
            p.rows = std::min(p.rows + 3, 64u);
        }
    }
    return false;
}
bool setupCompleted(const Configuration &c) {
    return c.setup["completed"] | (!c.devices.isNull() && c.devices.size() > 0);
}
void SetupCoordinator::begin(Millis now) {
    draft_ = app_.config();
    revision_ = draft_.revision;
    app_.setupEditing(true);
    for (auto &s : app_.runtime().snapshots(now)) {
        Command command;
        command.device = s.id;
        command.epoch = s.epoch;
        command.expires = now + 200;
        command.owner = "setup";
        command.request = "setup-stop-" + std::to_string(now) + "-" + s.id;
        command.op = Op::Stop;
        app_.runtime().submit(command, now);
    }
}
bool SetupCoordinator::accept(SetupProposal p, std::string &error) {
    error = p.error;
    if (!error.empty())
        return false;
    if (!p.input) {
        Kind kind = Kind::Rotator;
        for (auto d : p.config.devices.as<JsonArrayConst>())
            if (p.id == (d["id"] | "")) {
                auto k = std::string_view(d["kind"] | "");
                kind = k == "tuner" ? Kind::Tuner : k == "matrix" ? Kind::Matrix : Kind::Rotator;
            }
        if (!placeSetupWidget(p.config, p.id, kind)) {
            error = "layout_full";
            return false;
        }
    }
    error = validateConfiguration(p.config);
    if (error.empty())
        error = validateBoardConfiguration(p.config, board_);
    if (!error.empty())
        return false;
    draft_ = std::move(p.config);
    return true;
}
bool SetupCoordinator::finish(Millis now, std::string &error) {
    for (auto device : draft_.devices.as<JsonArray>()) normalizeDeviceSettings(device);
    draft_.setup["completed"] = true;
    if (!app_.saveSetup(draft_, revision_, now, error))
        return false;
    app_.setupEditing(false);
    return true;
}
} // namespace usc
