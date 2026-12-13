#include "platform.hpp"
#include "network.hpp"
#include "setup_network.hpp"
#include "usc/board_profile.hpp"
#include "lwip/inet.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include <set>
#include <cstring>
namespace usc::idf {
Storage::Storage() {
    ESP_ERROR_CHECK(nvs_open("usc", NVS_READWRITE, &handle_));
}
bool Storage::read(std::string_view key, std::string &out) {
    size_t size = 0;
    std::string k(key);
    if (nvs_get_blob(handle_, k.c_str(), nullptr, &size) != ESP_OK || size > 131072)
        return false;
    out.resize(size);
    return nvs_get_blob(handle_, k.c_str(), out.data(), &size) == ESP_OK;
}
bool Storage::write(std::string_view key, std::string_view bytes) {
    return nvs_set_blob(handle_, std::string(key).c_str(), bytes.data(), bytes.size()) == ESP_OK &&
           nvs_commit(handle_) == ESP_OK;
}
bool Storage::remove(std::string_view key) {
    auto e = nvs_erase_key(handle_, std::string(key).c_str());
    return e == ESP_ERR_NVS_NOT_FOUND || (e == ESP_OK && nvs_commit(handle_) == ESP_OK);
}
bool Pins::output(unsigned pin, bool level) {
    if (!GPIO_IS_VALID_OUTPUT_GPIO(pin))
        return false;
    gpio_set_level(gpio_num_t(pin), level);
    return gpio_set_direction(gpio_num_t(pin), GPIO_MODE_OUTPUT) == ESP_OK;
}
bool Pins::input(unsigned pin) {
    return GPIO_IS_VALID_GPIO(pin) &&
           gpio_set_direction(gpio_num_t(pin), GPIO_MODE_INPUT) == ESP_OK;
}
bool Pins::input(unsigned pin, bool pullup) {
    return input(pin) &&
           gpio_set_pull_mode(gpio_num_t(pin), pullup ? GPIO_PULLUP_ONLY : GPIO_FLOATING) == ESP_OK;
}
bool Pins::write(unsigned pin, bool level) {
    return gpio_set_level(gpio_num_t(pin), level) == ESP_OK;
}
bool Pins::read(unsigned pin, bool &level) {
    if (!GPIO_IS_VALID_GPIO(pin))
        return false;
    level = gpio_get_level(gpio_num_t(pin));
    return true;
}
bool I2c::open(unsigned port, int sda, int scl) {
    if (port == 0 && sda == 7 && scl == 8)
        return i2c_master_get_bus_handle(0, &bus_) == ESP_OK;
    i2c_master_bus_config_t config{};
    config.i2c_port = port;
    config.sda_io_num = gpio_num_t(sda);
    config.scl_io_num = gpio_num_t(scl);
    config.clk_source = I2C_CLK_SRC_DEFAULT;
    config.glitch_ignore_cnt = 7;
    config.flags.enable_internal_pullup = true;
    owned_ = i2c_new_master_bus(&config, &bus_) == ESP_OK;
    return owned_;
}
I2c::~I2c() {
    for (auto [id, d] : devices_)
        i2c_master_bus_rm_device(d);
    if (owned_ && bus_)
        i2c_del_master_bus(bus_);
}
i2c_master_dev_handle_t I2c::device(unsigned address) {
    auto found = devices_.find(address);
    if (found != devices_.end())
        return found->second;
    i2c_device_config_t c{};
    c.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    c.device_address = address;
    c.scl_speed_hz = 100000;
    i2c_master_dev_handle_t dev = nullptr;
    if (i2c_master_bus_add_device(bus_, &c, &dev) != ESP_OK)
        return nullptr;
    devices_[address] = dev;
    return dev;
}
bool I2c::transmit(unsigned address, std::span<const uint8_t> b) {
    auto d = device(address);
    return d && i2c_master_transmit(d, b.data(), b.size(), 20) == ESP_OK;
}
bool I2c::receive(unsigned address, std::span<uint8_t> b) {
    auto d = device(address);
    return d && i2c_master_receive(d, b.data(), b.size(), 20) == ESP_OK;
}
SerialTuner::~SerialTuner() {
    if (ready_)
        uart_driver_delete(port_);
}
bool SerialTuner::open(int tx, int rx, unsigned baud) {
    uart_config_t c{};
    c.baud_rate = baud;
    c.data_bits = UART_DATA_8_BITS;
    c.parity = UART_PARITY_DISABLE;
    c.stop_bits = UART_STOP_BITS_1;
    c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    c.source_clk = UART_SCLK_DEFAULT;
    if (uart_param_config(port_, &c) != ESP_OK ||
        uart_set_pin(port_, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK)
        return false;
    ready_ = uart_driver_install(port_, 1024, 0, 0, nullptr, 0) == ESP_OK;
    return ready_;
}
bool SerialTuner::write(uint8_t b) {
    return ready_ && uart_write_bytes(port_, &b, 1) == 1;
}
size_t SerialTuner::read(uint8_t *bytes, size_t size) {
    int n = uart_read_bytes(port_, bytes, size, 0);
    return n > 0 ? size_t(n) : 0;
}
void AdcPool::reset() {
    for (auto [unit, handle] : units_) {
        (void)unit;
        adc_oneshot_del_unit(handle);
    }
    units_.clear();
}
bool AdcPool::configure(unsigned pin) {
    adc_unit_t unit;
    adc_channel_t channel;
    if (adc_oneshot_io_to_channel(pin, &unit, &channel) != ESP_OK)
        return false;
    if (!units_.contains(unit)) {
        adc_oneshot_unit_init_cfg_t init{};
        init.unit_id = unit;
        adc_oneshot_unit_handle_t handle = nullptr;
        if (adc_oneshot_new_unit(&init, &handle) != ESP_OK)
            return false;
        units_[unit] = handle;
    }
    adc_oneshot_chan_cfg_t c{};
    c.atten = ADC_ATTEN_DB_12;
    c.bitwidth = ADC_BITWIDTH_12;
    return adc_oneshot_config_channel(units_[unit], channel, &c) == ESP_OK;
}
bool AdcPool::read(unsigned pin, double &value) {
    adc_unit_t unit;
    adc_channel_t channel;
    int raw = 0;
    if (adc_oneshot_io_to_channel(pin, &unit, &channel) != ESP_OK || !units_.contains(unit) ||
        adc_oneshot_read(units_[unit], channel, &raw) != ESP_OK)
        return false;
    value = raw / 4095.;
    return true;
}
Adc::~Adc() = default;
bool Adc::open(const std::vector<unsigned> &pins) {
    for (auto pin : pins)
        if (!pool_.configure(pin))
            return false;
    pins_ = pins;
    return true;
}
bool Adc::read(unsigned ch, double &v) {
    return ch < pins_.size() && pool_.read(pins_[ch], v);
}
unsigned NativePwm::usedChannels_ = 1u << 1; // BSP backlight owns LEDC channel 1 and timer 1.
std::map<unsigned, std::pair<unsigned, unsigned>> NativePwm::timers_;
NativePwm::NativePwm(std::string id, std::vector<unsigned> pins, unsigned frequency,
                     std::vector<double> safe)
    : desc_{std::move(id), "ledc", "", 0, unsigned(pins.size()), Pwm | DigitalWrite | ImmediateStop,
            frequency},
      pins_(std::move(pins)), safe_(std::move(safe)) {}
bool NativePwm::start() {
    unsigned frequency = desc_.frequency;
    if (!timers_.contains(frequency)) {
        unsigned timer = 0;
        for (; timer < 4; ++timer) {
            if (timer == 1)
                continue;
            bool used = false;
            for (auto [f, entry] : timers_) {
                (void)f;
                if (entry.first == timer)
                    used = true;
            }
            if (!used)
                break;
        }
        if (timer == 4)
            return false;
        ledc_timer_config_t cfg{};
        cfg.speed_mode = LEDC_LOW_SPEED_MODE;
        cfg.duty_resolution = LEDC_TIMER_10_BIT;
        cfg.timer_num = ledc_timer_t(timer);
        cfg.freq_hz = frequency;
        cfg.clk_cfg = LEDC_AUTO_CLK;
        if (ledc_timer_config(&cfg) != ESP_OK)
            return false;
        timers_[frequency] = {timer, 0};
    }
    timer_ = timers_[frequency].first;
    ++timers_[frequency].second;
    for (unsigned i = 0; i < pins_.size(); ++i) {
        unsigned channel = 0;
        while (channel < 8 && (usedChannels_ & (1u << channel)))
            ++channel;
        if (channel == 8)
            return false;
        ledc_channel_config_t cfg{};
        cfg.gpio_num = pins_[i];
        cfg.speed_mode = LEDC_LOW_SPEED_MODE;
        cfg.channel = ledc_channel_t(channel);
        cfg.timer_sel = ledc_timer_t(timer_);
        cfg.duty = unsigned(safe_[i] * 1023);
        if (ledc_channel_config(&cfg) != ESP_OK)
            return false;
        channels_.push_back(channel);
        usedChannels_ |= 1u << channel;
    }
    return true;
}
NativePwm::~NativePwm() {
    safe();
    for (unsigned i = 0; i < channels_.size(); ++i) {
        auto ch = channels_[i];
        ledc_stop(LEDC_LOW_SPEED_MODE, ledc_channel_t(ch), safe_[i] >= .5 ? 1 : 0);
        usedChannels_ &= ~(1u << ch);
    }
    auto it = timers_.find(desc_.frequency);
    if (it != timers_.end() && it->second.second && !--it->second.second)
        timers_.erase(it);
}
bool NativePwm::write(unsigned ch, double value) {
    if (ch >= channels_.size() || !std::isfinite(value) || value < 0 || value > 1)
        return false;
    auto channel = ledc_channel_t(channels_[ch]);
    return ledc_set_duty(LEDC_LOW_SPEED_MODE, channel, unsigned(value * 1023)) == ESP_OK &&
           ledc_update_duty(LEDC_LOW_SPEED_MODE, channel) == ESP_OK;
}
void NativePwm::safe() {
    for (unsigned i = 0; i < channels_.size(); ++i)
        write(i, safe_[i]);
}
std::string Factory::validate(const Configuration &c) const {
    return validateBoardConfiguration(c, jc4880p4Profile());
}

namespace {
std::vector<bool> bits(JsonVariantConst v) {
    std::vector<bool> out;
    for (auto x : v.as<JsonArrayConst>())
        out.push_back(x.as<bool>());
    return out;
}
std::vector<unsigned> integers(JsonVariantConst v) {
    std::vector<unsigned> out;
    for (auto x : v.as<JsonArrayConst>())
        out.push_back(x.as<unsigned>());
    return out;
}
std::vector<Channel> channels(JsonVariantConst v) {
    std::vector<Channel> out;
    for (auto x : v.as<JsonArrayConst>())
        out.push_back(decodeChannel(x));
    return out;
}
} // namespace
bool I2c::readRegister(unsigned address,uint8_t reg,std::span<uint8_t> out) {
    auto handle=device(address);
    return handle && i2c_master_transmit_receive(handle,&reg,1,out.data(),out.size(),100)==ESP_OK;
}
bool Factory::prepare(const Configuration &c, std::string &error) {
    config_ = c;
    ha_.configure(c,networkNode(c),[](std::string_view topic,std::string_view data,bool){return networkSend("ha:"+std::string(topic),data);});
    inputs_.configure(c.controls);
    // Assert direct inhibit pins before initializing any relay or motor bus.
    for (auto d : c.devices.as<JsonArrayConst>())
        if (std::string_view(d["driver"] | "") == "local")
            for (auto binding : d["inhibit"].as<JsonArrayConst>()) {
                auto channel = decodeChannel(binding);
                for (auto io : c.hardware["io"].as<JsonArrayConst>())
                    if (channel.device == (io["id"] | "") &&
                        std::string_view(io["driver"] | "") == "gpio")
                        if (!pins_.output(io["pins"][channel.channel], !channel.inverted)) {
                            error = "inhibit_init";
                            return false;
                        }
            }
    for (auto b : c.hardware["buses"].as<JsonArrayConst>()) {
        auto bus = std::make_unique<I2c>();
        if (!bus->open(b["port"] | 0u, b["sda"] | -1, b["scl"] | -1)) {
            error = "i2c_init";
            return false;
        }
        buses_[b["id"] | ""] = std::move(bus);
    }
    for (auto d : c.hardware["io"].as<JsonArrayConst>()) {
        std::string driver = d["driver"] | "", id = d["id"] | "";
        std::unique_ptr<IoDriver> device;
        if (driver == "gpio") {
            auto p = std::make_unique<Gpio>(id, pins_, integers(d["pins"]), bits(d["outputs"]),
                                            bits(d["safe"]), bits(d["pullups"]));
            if (!p->start()) {
                error = "gpio_init";
                return false;
            }
            device = std::move(p);
        }
        if (driver == "ledc") {
            std::vector<double> safe;
            for (auto value : d["safe"].as<JsonArrayConst>())
                safe.push_back(value.as<double>());
            auto p = std::make_unique<NativePwm>(id, integers(d["pins"]), d["frequency"] | 20000u,
                                                 std::move(safe));
            if (!p->start()) {
                error = "pwm_init";
                return false;
            }
            device = std::move(p);
        }
        if (driver == "adc") {
            auto p = std::make_unique<Adc>(id, d["pins"].size(), adc_);
            if (!p->open(integers(d["pins"]))) {
                error = "adc_init";
                return false;
            }
            device = std::move(p);
        }
        if (driver=="mt6701" || driver=="as5600")
            device=std::make_unique<MagneticAngle>(id,*buses_.at(d["bus"]|""),d["address"],driver=="mt6701");
        if (driver == "74hc595") {
            auto p = std::make_unique<Shift595>(id, pins_, d["data"], d["clock"], d["latch"],
                                                d["oe"], bits(d["safe"]));
            if (!p->start()) {
                error = "shift_init";
                return false;
            }
            device = std::move(p);
        }
        if (driver == "pcf8575") {
            auto outputs = bits(d["outputs"]), safe = bits(d["safe"]);
            uint16_t o = 0, s = 0;
            for (unsigned i = 0; i < 16; ++i) {
                o |= unsigned(outputs[i]) << i;
                s |= unsigned(safe[i]) << i;
            }
            auto p = std::make_unique<Pcf8575>(id, *buses_.at(d["bus"] | ""), d["address"], o, s);
            if (!p->flush()) {
                error = "pcf_init";
                return false;
            }
            device = std::move(p);
        }
        if (driver == "pca9685") {
            std::array<double, 16> safe{};
            for (unsigned i = 0; i < 16; ++i)
                safe[i] = d["safe"][i].as<double>();
            auto p = std::make_unique<Pca9685>(id, *buses_.at(d["bus"] | ""), d["address"],
                                               d["frequency"] | 50u, safe);
            if (!p->start()) {
                error = "pca_init";
                return false;
            }
            esp_rom_delay_us(500);
            device = std::move(p);
        }
        if (!io_.add(std::move(device))) {
            error = "io_init";
            return false;
        }
    }
    setupNetworkConfiguration(c);
    return true;
}
std::unique_ptr<Device> Factory::create(JsonVariantConst d, uint64_t epoch, std::string &error) {
    if (std::string_view(d["driver"] | "") == "simulation") {
        auto device=simulation_.create(d,epoch,error);
        if(device&&device->protocolRotator())for(auto p:config_.network["peers"].as<JsonArrayConst>())
            if(std::string_view(p["transport"]|"")=="modbus"&&std::string_view(p["role"]|"hud")=="controller"&&std::string_view(d["id"]|"")==std::string_view(p["device"]|""))
                if(!modbus_.attach(p["id"]|"",*device->protocolRotator(),nullptr,p,p["address"]|1u,epoch,error))return {};
        return device;
    }
    std::string id = d["id"] | "", label = d["label"] | id, kind = d["kind"] | "";
    std::string driver = d["driver"] | "", peer = d["peer"] | "";
    if (driver == "usc") {
        auto device = std::make_unique<RemoteDevice>(id, label,
                                                     kind == "rotator" ? Kind::Rotator
                                                     : kind == "tuner" ? Kind::Tuner
                                                                       : Kind::Matrix,
                                                     peer, d["remoteDevice"] | id, networkSend);
        remote_.push_back({peer, device.get(), nullptr});
        return device;
    }
    if (driver == "ldg_http" || driver == "ldg_mqtt") {
        auto device = std::make_unique<LegacyLdg>(id, label, epoch, peer, networkSend);
        remote_.push_back({peer, nullptr, nullptr, device.get()});
        return device;
    }
    if (driver == "g5500_hud") {
        forkrot::HudEndpoint endpoint{};JsonVariantConst modbusPeer;unsigned busAddress=d["address"]|1u;
        for (auto p : config_.network["peers"].as<JsonArrayConst>())
            if (peer == (p["id"] | "")) {
                if(std::string_view(p["transport"]|"")=="modbus") {modbusPeer=p;busAddress=d["address"]|(p["address"]|1u);}
                endpoint.address = modbusPeer.isNull()?inet_addr(p["host"] | ""):busAddress;
                endpoint.port = p["port"] | 4534u;
                endpoint.mqtt = std::string_view(p["transport"] | "") == "mqtt";
                endpoint.uart = std::string_view(p["transport"] | "") == "uart" ||
                                std::string_view(p["transport"] | "") == "rs485" || !modbusPeer.isNull();
            }
        if(endpoint.uart&&modbusPeer.isNull())endpoint.address=0;
        uint64_t remoteNode = 0;
        decodeEpoch(d["node"], remoteNode);
        if (endpoint.mqtt)
            endpoint = forkrot::HudEndpoint::mqttNode(remoteNode);
        auto device = std::make_unique<HudRotator>(
            id, label, epoch, hudLocalNode(), remoteNode, endpoint,
            [this,peer,busAddress,isModbus=!modbusPeer.isNull()](const uint8_t *data, size_t size) {
                if(isModbus)return modbus_.send(peer,busAddress,data,size,esp_timer_get_time()/1000);
                return networkSend(peer, {reinterpret_cast<const char *>(data), size});
            });
        if(modbusPeer.isNull())for(auto p:config_.network["peers"].as<JsonArrayConst>())if(peer==(p["id"]|"")&&endpoint.uart){device->hud().config.link.baud=p["baud"]|115200u;device->hud().config.link.intervalMs=p["intervalMs"]|100u;}
        if(!modbusPeer.isNull()&&!modbus_.attach(peer,*device->protocolRotator(),&device->hud(),modbusPeer,busAddress,epoch,error))return {};
        remote_.push_back({peer, nullptr, device.get()});
        return device;
    }
    if (kind == "rotator") {
        std::vector<AxisBinding> axes;
        for (auto a : d["axes"].as<JsonArrayConst>()) {
            auto binding = decodeAxis(a);
            binding.drive = d["drive"] | 0u;
            axes.push_back(std::move(binding));
        }
        auto io = std::make_unique<BoundRotatorIo>(io_, axes);
        auto device = std::make_unique<Rotator>(id, label, epoch, false, io.get());
        auto h = device->core().hardware;
        h.axes[1].present = axes.size() == 2;
        for (unsigned i = 0; i < axes.size(); ++i)
            h.axes[i].variableSpeed = !axes[i].speed.device.empty();
        h.drive = d["drive"] | DRIVE_YAESU;
        device->core().configureHardware(h);
        if (axes.size() == 1)
            device->core().setModel(forkrot::Model::G800DXA);
        if (!device->core().setRange({float(axes[0].minimum), float(axes[0].maximum)},
                                     forkrot::AZ_CUSTOM)) {
            error = "az_range";
            return {};
        }
        if (axes.size() > 1 &&
            !device->core().setElRange({float(axes[1].minimum), float(axes[1].maximum)},
                                       forkrot::EL_CUSTOM)) {
            error = "el_range";
            return {};
        }
        for(auto peer:config_.network["peers"].as<JsonArrayConst>())
            if(std::string_view(peer["transport"]|"")=="modbus"&&std::string_view(peer["role"]|"hud")=="controller"&&id==(peer["device"]|""))
                if(!modbus_.attach(peer["id"]|"",*device,nullptr,peer,peer["address"]|1u,epoch,error))return {};
        rotators_.push_back(std::move(io));
        return device;
    }
    if (kind == "tuner") {
        auto io = std::make_unique<SerialTuner>(uart_port_t(d["uart"].as<unsigned>()));
        if (!io->open(d["tx"], d["rx"], d["baud"] | 38400u)) {
            error = "tuner_uart_init";
            return {};
        }
        auto device = std::make_unique<LdgTuner>(id, label, epoch, *io);
        ldg::AntennaSettings antennas;
        ldg::TuningSettings tuning;
        ldg::RouteSettings routes;
        if (!d["antennaSettings"].isNull() &&
            !ldg::parseAntennaSettings(d["antennaSettings"], antennas)) {
            error = "antenna_settings";
            return {};
        }
        if (!d["tuningSettings"].isNull() &&
            !ldg::parseTuningSettings(d["tuningSettings"], tuning)) {
            error = "tuning_settings";
            return {};
        }
        device->core().configure(antennas, tuning, routes, d["voltage"] | 12.);
        device->allow(true);
        localTuners_.push_back(device.get());
        tuners_.push_back(std::move(io));
        return device;
    }
    if (kind == "matrix") {
        auto bank = std::make_unique<IoRelayBank>(io_, channels(d["outputs"]),
                                                  channels(d["inhibit"]), channels(d["feedback"]));
        auto device = std::make_unique<Matrix>(id, label, epoch, decodeMatrix(d["matrix"]), *bank);
        banks_.push_back(std::move(bank));
        return device;
    }
    error = "unknown_device";
    return {};
}
void Factory::tick(Runtime &runtime, Millis now) {
    modbus_.tick(runtime,now,controlsEnabled_);
    ha_.tick(runtime,now,mqttService().status().connected);
    if(!std::string_view(config_.network["reportHost"]|"").empty()&&elapsed(now,reportAt_,config_.network["reportIntervalMs"]|1000u)) {
        reportAt_=now;auto *device=runtime.find(config_.network["reportDevice"]|config_.network["legacyDevice"]|"");
        if(device){const auto state=device->snapshot(now);auto *rotor=device->protocolRotator();
            if(rotor&&state.connected&&state.ageMs<1000&&std::isfinite(state.az))networkSend("n1mm:report",rotor->protocol().positionReport(state.az));}
    }
    inputs_.tick(
        runtime, [this](const Channel &c, double &v) { return io_.read(c, v); }, now,
        controlsEnabled_);
    auto radio = radioState(now);
    for (auto *tuner : localTuners_)
        tuner->core().radio(radio);
    // Simulation evidence never flows into physical devices.
    for (auto d : config_.devices.as<JsonArrayConst>())
        if (std::string_view(d["kind"] | "") == "matrix" &&
            (std::string_view(d["driver"] | "") == "local" ||
             std::string_view(d["driver"] | "") == "simulation")) {
            auto *device = runtime.find(d["id"] | "");
            if (!device)
                continue;
            auto *matrix = static_cast<Matrix *>(device);
            bool simulation = std::string_view(d["driver"] | "") == "simulation";
            auto cfg = decodeMatrix(d["matrix"]);
            for (unsigned i = 0; i < cfg.inputs; ++i) {
                RadioEvidence e;
                if (simulation)
                    e = {true, false, true, false, false, true, 0, now, now, now};
                else {
                    double value = 0;
                    e.pttKnown = io_.read(decodeChannel(d["ptt"][i]), value);
                    e.ptt = value >= .5;
                    e.pttAt = now;
                    e.telemetryKnown = radio.connection == ldg::RadioConnection::Ready &&
                                       radio.rxKnown && radio.tuneKnown;
                    e.transmitting = radio.transmitting;
                    e.tuning = radio.tuning;
                    e.telemetryAt = now - radio.ageMs;
                    std::string rfDevice = d["rfDevice"] | "";
                    if (!rfDevice.empty()) {
                        e.rfKnown = true;
                        e.watts = NAN;
                        auto *rf = runtime.find(rfDevice);
                        if (rf) {
                            auto sample = rf->snapshot(now);
                            if (sample.connected && !sample.simulated) {
                                e.watts = sample.forward;
                                e.rfAt = now - sample.ageMs;
                            }
                        }
                    }
                }
                matrix->radio(i, e);
            }
            if (!simulation && radio.safeRx() && radio.stableMs >= 300) {
                for (unsigned input = 0; input < cfg.inputs; ++input) {
                    bool configured = false;
                    unsigned ruleIndex = 0, selected = 0;
                    int antenna = -1;
                    for (auto rule : config_.automation.as<JsonArrayConst>()) {
                        ++ruleIndex;
                        if (std::string_view(rule["device"] | "") !=
                                std::string_view(d["id"] | "") ||
                            (rule["input"] | 0u) != input)
                            continue;
                        configured = true;
                        uint64_t low = rule["fromHz"] | 0ull, high = rule["toHz"] | 0ull;
                        if (radio.txFrequencyHz >= low && radio.txFrequencyHz <= high) {
                            selected = ruleIndex;
                            antenna = rule["antenna"] | -1;
                        }
                    }
                    if (configured)
                        matrix->automatic(input, antenna, selected, now);
                }
            }
        }
}
void Factory::reset() {
    modbus_.clear();
    remote_.clear();
    localTuners_.clear();
    io_.safe();
    rotators_.clear();
    tuners_.clear();
    banks_.clear();
    io_.clear();
    adc_.reset();
    buses_.clear();
    simulation_.reset();
}
bool Factory::ingest(std::string_view peer, std::string_view bytes, Runtime &runtime, Millis now) {
    if(peer.starts_with("ha:")){JsonDocument d;if(deserializeJson(d,bytes))return true;return ha_.receive(peer.substr(3),d["payload"]|"",d["retained"]|false,d["received"]|0u,runtime,now,controlsEnabled_);}
    bool handled = false;
    for (auto &binding : remote_)
        if (binding.peer == peer) {
            if (binding.ldg) {
                JsonDocument d;
                if (!deserializeJson(d, bytes.data(), bytes.size()))
                    handled = binding.ldg->ingest(d, now);
            }
            if (binding.hud) {
                binding.hud->receive(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size(),
                                     now);
                handled = true;
            }
            if (binding.usc) {
                JsonDocument reply;
                if (!deserializeJson(reply, bytes.data(), bytes.size()) &&
                    std::string_view(reply["type"] | "") == "reply") {
                    binding.usc->acknowledge(reply["reply"]);
                    handled = true;
                }
                JsonDocument d;
                if (!deserializeJson(d, bytes.data(), bytes.size()) &&
                    std::string_view(d["type"] | "") == "state") {
                    const auto devices = d["state"]["devices"].as<JsonArrayConst>();
                    for (auto value : devices)
                        binding.usc->ingest(value, d["state"]["now"] | 0u, now);
                    handled = true;
                }
            }
        }
    return handled;
}

} // namespace usc::idf
