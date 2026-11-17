// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/board_profile.hpp"
#include "usc/inputs.hpp"
#include "usc/local.hpp"
#include "usc/wifi.hpp"
#include "usc/display.hpp"
#include "modbus_config.hpp"
#include <set>
namespace usc {
namespace {
bool validHost(std::string_view host) {
    uint32_t ip;
    return parseIpv4(host, ip) && ip != 0xffffffffu && ip != 0;
}
} // namespace
std::string validateBoardConfiguration(const Configuration &c, const BoardProfile &board) {
    // Display/touch, C6 SDIO, USB, SD, audio and non-exposed memory pins.
    std::set<int> pins = board.reserved;
    unsigned pwmCount = 0;
    std::set<unsigned> pwmFrequencies;
    auto claim = [&](int pin) {
        return pin >= 0 && board.available(pin) && pins.insert(pin).second;
    };
    Resources resources;
    std::set<std::string> busIds;
    std::set<unsigned> ports;
    for (auto b : c.hardware["buses"].as<JsonArrayConst>()) {
        std::string id = b["id"] | "";
        unsigned port = b["port"] | 99u;
        int sda = b["sda"] | -1, scl = b["scl"] | -1;
        if (id.empty() || !busIds.insert(id).second || !ports.insert(port).second || port > 1)
            return "bus_identity";
        if (port == 0) {
            if (sda != 7 || scl != 8)
                return "touch_bus_reserved";
        } else if (!claim(sda) || !claim(scl))
            return "bus_pin_conflict";
    }
    std::map<std::string, std::vector<bool>> outputs;
    for (auto d : c.hardware["io"].as<JsonArrayConst>()) {
        std::string driver = d["driver"] | "", id = d["id"] | "", bus = d["bus"] | "";
        unsigned count = d["channels"] | 16u, address = d["address"] | 0u;
        uint8_t capabilities = 0;
        if (driver=="mt6701" || driver=="as5600") {
            count=1;
            if(!busIds.contains(bus) || address<3 || address>0x77 || address==0x5d || address==0x14)
                return "sensor_bus_address";
            capabilities=AnalogRead;
        } else if (driver == "pcf8575" || driver == "pca9685") {
            if (count != 16 || !busIds.contains(bus) || address < 3 || address > 0x77 ||
                address == 0x5d || address == 0x14)
                return "io_bus_address";
            if (driver == "pcf8575" && (address < 0x20 || address > 0x27))
                return "pcf_address";
            if (driver == "pca9685" &&
                (address < 0x40 || address > 0x7f || (d["frequency"] | 50u) < 24 ||
                 (d["frequency"] | 50u) > 1526))
                return "pca_frequency_address";
            capabilities = driver == "pcf8575" ? DigitalRead | DigitalWrite : DigitalWrite | Pwm;
        } else if (driver == "gpio" || driver == "adc" || driver == "ledc") {
            count = d["pins"].size();
            if (!count || count > 16)
                return "io_pins";
            for (auto pin : d["pins"].as<JsonArrayConst>())
                if (!pin.is<int>() || !claim(pin.as<int>()))
                    return "gpio_reserved_or_duplicate";
                else if (driver == "adc" && !board.supports(pin.as<int>(), PinRole::Analog))
                    return "adc_pin";
            if (driver == "ledc") {
                pwmCount += count;
                pwmFrequencies.insert(d["frequency"] | 20000u);
                if (pwmCount > board.pwmChannels || pwmFrequencies.size() > 3 ||
                    (d["frequency"] | 20000u) < 24 || (d["frequency"] | 20000u) > 40000)
                    return "pwm_resources";
            }
            capabilities = driver == "adc"    ? AnalogRead
                           : driver == "ledc" ? Pwm | DigitalWrite | ImmediateStop
                                              : DigitalRead | DigitalWrite | ImmediateStop;
        } else if (driver == "74hc595") {
            if (!count || count > 128 || count % 8)
                return "shift_count";
            for (const char *key : {"data", "clock", "latch", "oe"})
                if (!d[key].is<int>() || !claim(d[key].as<int>()))
                    return "shift_pin_conflict";
            capabilities = DigitalWrite;
        } else
            return "io_driver";
        std::string error;
        if (!resources.add({id, driver, bus, address, count, capabilities, d["frequency"] | 0u},
                           error))
            return error;
        if (driver != "adc" && driver!="mt6701" && driver!="as5600" && d["safe"].size() != count)
            return "safe_levels_required";
        if ((driver == "gpio" || driver == "pcf8575") && d["outputs"].size() != count)
            return "output_mask_required";
        for (auto value : d["safe"].as<JsonArrayConst>())
            if (driver == "pca9685" || driver == "ledc"
                    ? (!value.is<double>() || !std::isfinite(value.as<double>()) ||
                       value.as<double>() < 0 || value.as<double>() > 1)
                    : !value.is<bool>())
                return "safe_level_type";
        for (auto value : d["outputs"].as<JsonArrayConst>())
            if (!value.is<bool>())
                return "output_mask_type";
        if (driver == "gpio" || driver == "pcf8575")
            for (auto value : d["outputs"].as<JsonArrayConst>())
                outputs[id].push_back(value.as<bool>());
    }
    auto safeLevel = [&](JsonVariantConst item, double required) {
        auto channel = decodeChannel(item);
        for (auto io : c.hardware["io"].as<JsonArrayConst>())
            if (channel.device == (io["id"] | "")) {
                if (channel.channel >= io["safe"].size())
                    return false;
                double raw = io["safe"][channel.channel].is<bool>()
                                 ? double(io["safe"][channel.channel].as<bool>())
                                 : io["safe"][channel.channel].as<double>();
                return (channel.inverted ? 1 - raw : raw) == required;
            }
        return false;
    };
    std::set<unsigned> uarts;
    std::set<std::string> peers;
    for (auto p : c.network["peers"].as<JsonArrayConst>()) {
        std::string peer = p["id"] | "", transport = p["transport"] | "udp";
        if (peer.size() > 48 ||
            peer.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != peer.npos)
            return "peer_identity";
        if (peer.empty() || !peers.insert(peer).second)
            return "peer_identity";
        if (transport == "uart" || transport == "rs485" || transport == "modbus") {
            unsigned port = p["uart"] | 99u;
            if (port == 0 || port > 4 || !uarts.insert(port).second || !claim(p["tx"] | -1) ||
                !claim(p["rx"] | -1) || (transport != "uart" && !claim(p["de"] | -1)))
                return "peer_uart_conflict";
            if(!p["aux"].isNull()&&(!p["aux"].is<int>()||!claim(p["aux"].as<int>())))return "peer_aux_pin";
            if(!p["readyHigh"].isNull()&&!p["readyHigh"].is<bool>())return "peer_aux_level";
            for(auto key:{"baud","intervalMs","parity","stopBits"})if(!p[key].isNull()&&!p[key].is<unsigned>())return "peer_serial_settings";
            forkrot::UartConfig line{p["baud"]|115200u,uint8_t(p["parity"]|(transport=="modbus"?1u:0u)),uint8_t(p["stopBits"]|1u)};
            if((p["parity"]|0u)>2||(p["stopBits"]|1u)>2||!line.valid())return "peer_serial_settings";
            if(transport=="modbus") {
                for(auto [key,maximum]:{std::pair{"address",247u},std::pair{"node",247u},std::pair{"first",247u},std::pair{"count",4u}})
                    if(!p[key].isNull()&&(!p[key].is<unsigned>()||!p[key].as<unsigned>()||p[key].as<unsigned>()>maximum))return "modbus_settings";

                forkrot::ModbusConfig m;m.address=p["address"]|1u;m.node=p["node"]|201u;m.first=p["first"]|201u;m.count=p["count"]|1u;
                m.uart1={p["baud"]|115200u,uint8_t(p["parity"]|1u),uint8_t(p["stopBits"]|1u)};
                if(m.validate())return "modbus_settings";
                const std::string role=p["role"]|"hud";
                if(role!="hud"&&role!="controller")return "modbus_role";
                if(role=="controller"){
                    bool found=false;for(auto d:c.devices.as<JsonArrayConst>())if(std::string_view(p["device"]|"")==std::string_view(d["id"]|"")&&std::string_view(d["kind"]|"")=="rotator"&&(std::string_view(d["driver"]|"")=="local"||std::string_view(d["driver"]|"")=="simulation"))found=true;
                    if(!found)return "modbus_device";
                }
            }
            const unsigned interval=p["intervalMs"]|100u;
            if(interval<100||interval>10000)return "peer_interval";
        } else if (transport != "udp" && transport != "mqtt" && transport != "ldg_http" &&
                   transport != "ldg_mqtt")
            return "peer_transport";
        if (transport == "udp" && (!p["port"].is<unsigned>() || p["port"].as<unsigned>() == 0 ||
                                   p["port"].as<unsigned>() > 65535 || !validHost(p["host"] | "")))
            return "udp_endpoint";
        if (transport == "ldg_http" && std::string_view(p["url"] | "").empty())
            return "ldg_url";
        if (transport == "ldg_mqtt" && std::string_view(p["baseTopic"] | "").empty())
            return "ldg_topic";
    }
    auto bluetooth=c.network["bluetooth"];
    const std::string btMode=bluetooth["mode"]|"disabled";
    if(btMode!="disabled") {
        if(btMode!="hc05")return "bluetooth_external_required";
        const unsigned uart=bluetooth["uart"]|99u;
        if(!uart||uart>4||!uarts.insert(uart).second||!claim(bluetooth["tx"]|-1)||!claim(bluetooth["rx"]|-1)||
           (!bluetooth["state"].isNull()&&!claim(bluetooth["state"]|-1)))return "bluetooth_uart_conflict";
        if(!forkrot::UartConfig::baudAllowed(bluetooth["baud"]|9600u))return "bluetooth_baud";
        bool found=false;const std::string target=bluetooth["device"]|(c.network["legacyDevice"]|"");
        for(auto d:c.devices.as<JsonArrayConst>())if(target==(d["id"]|"")&&std::string_view(d["kind"]|"")=="rotator")found=true;
        if(!found)return "bluetooth_device";
    }
    std::set<std::pair<std::string,unsigned>> modbusAddresses;
    for (auto d : c.devices.as<JsonArrayConst>()) {
        std::string driver = d["driver"] | "", kind = d["kind"] | "", id = d["id"] | "";
        if (driver == "simulation")
            continue;
        if (driver == "usc" || driver == "g5500_hud" || driver == "ldg_http" ||
            driver == "ldg_mqtt") {
            bool found = false;
            for (auto p : c.network["peers"].as<JsonArrayConst>())
                if (std::string_view(p["id"] | "") == std::string_view(d["peer"] | ""))
                    found = true;
            if (!found)
                return "remote_peer_missing";
            for (auto p : c.network["peers"].as<JsonArrayConst>())
                if (std::string_view(p["id"] | "") == std::string_view(d["peer"] | "")) {
                    std::string transport = p["transport"] | "udp";
                    if (driver == "usc" && (transport == "uart" || transport == "rs485" || transport == "modbus"))
                        return "usc_requires_udp_or_mqtt";
                    if(transport=="modbus") {
                        const unsigned address=d["address"]|(p["address"]|1u),first=p["first"]|201u,count=p["count"]|1u;
                        if(driver!="g5500_hud"||std::string_view(p["role"]|"hud")!="hud"||!address||address>247||(address>=first&&address<first+count)||!modbusAddresses.insert({d["peer"]|"",address}).second)return "modbus_address";
                    }
                    if (driver == "usc" && transport == "udp" &&
                        std::string(p["key"] | "").size() < 16)
                        return "udp_peer_key_required";
                }
            uint64_t node = 0;
            if (driver == "g5500_hud" &&
                (kind != "rotator" || !decodeEpoch(d["node"], node) || !node))
                return "hud_node_required";
            continue;
        }
        if (driver != "local")
            return "driver_not_installed";
        auto use = [&](JsonVariantConst item, uint8_t capability) {
            auto channel = decodeChannel(item);
            std::string e;
            if (auto it = outputs.find(channel.device);
                it != outputs.end() && channel.channel < it->second.size() &&
                it->second[channel.channel] != (capability != DigitalRead))
                return false;
            return resources.claim({id, channel.device, channel.channel, capability}, e);
        };
        if (kind == "rotator") {
            unsigned drive = d["drive"] | 0u;
            if (drive > 3)
                return "rotator_drive";
            if (d["axes"].size() < 1 || d["axes"].size() > 2)
                return "rotator_axes";
            for (auto axis : d["axes"].as<JsonArrayConst>()) {
                if (!use(axis["positive"], drive == 2 ? Pwm : DigitalWrite) ||
                    (drive != 3 && !use(axis["negative"], drive == 2 ? Pwm : DigitalWrite)) ||
                    !use(axis["feedback"], AnalogRead))
                    return "rotator_channel_conflict";
                if (!safeLevel(axis["positive"], 0) ||
                    (drive != 3 && !safeLevel(axis["negative"], 0)))
                    return "motor_safe_must_be_off";
                if (!axis["speed"].isNull() &&
                    (!use(axis["speed"], drive == 2 ? DigitalWrite : Pwm) ||
                     !safeLevel(axis["speed"], 0)))
                    return "rotator_speed_channel";
                if (drive && axis["speed"].isNull())
                    return "rotator_speed_required";
                auto b = decodeAxis(axis);
                if (!std::isfinite(b.rawMin) || !std::isfinite(b.rawMax) || b.rawMin == b.rawMax ||
                    b.minimum >= b.maximum)
                    return "rotator_calibration";
                if (!b.points.empty()) {
                    if (b.points.size() < 2 || b.points.size() > 32)
                        return "calibration_points";
                    int sign = 0;
                    for (size_t i = 0; i < b.points.size(); ++i) {
                        auto p = b.points[i];
                        if (!std::isfinite(p.raw) || !std::isfinite(p.angle) || p.raw < 0 ||
                            p.raw > 1 || p.angle < b.minimum || p.angle > b.maximum)
                            return "calibration_point";
                        if (i) {
                            auto old = b.points[i - 1];
                            int direction = p.raw > old.raw ? 1 : -1;
                            if (p.angle <= old.angle || p.raw == old.raw ||
                                (sign && sign != direction))
                                return "calibration_order";
                            sign = direction;
                        }
                    }
                }
            }
        } else if (kind == "tuner") {
            unsigned port = d["uart"] | 99u;
            if (port == 0 || port > 4 || !uarts.insert(port).second || !claim(d["tx"] | -1) ||
                !claim(d["rx"] | -1))
                return "tuner_uart_conflict";
        } else if (kind == "matrix") {
            auto matrix = decodeMatrix(d["matrix"]);
            if (d["outputs"].size() != matrix.outputs * (matrix.latching ? 2 : 1) ||
                d["inhibit"].size() != (matrix.useInhibit ? matrix.inputs : 0) ||
                d["ptt"].size() != (matrix.requirePtt ? matrix.inputs : 0))
                return "matrix_bindings";
            for (auto channel : d["inhibit"].as<JsonArrayConst>())
                if (!safeLevel(channel, 1))
                    return "inhibit_safe_must_be_asserted";
            for (unsigned i = 0; i < d["outputs"].size(); ++i)
                if (!safeLevel(d["outputs"][i], matrix.latching ? 0 : matrix.safe[i]))
                    return "relay_startup_pattern";
            if (!d["feedback"].isNull() && d["feedback"].size() != matrix.outputs)
                return "matrix_feedback_size";
            for (const char *key : {"outputs", "inhibit", "ptt", "feedback"})
                for (auto item : d[key].as<JsonArrayConst>())
                    if (!use(item,
                             (std::string_view(key) == "ptt" || std::string_view(key) == "feedback")
                                 ? DigitalRead
                                 : DigitalWrite))
                        return "matrix_channel_conflict";
        }
    }
    auto error=validateDisplay(c,&resources);
    return error.empty()?validateInputs(c, &resources):error;
}
} // namespace usc
