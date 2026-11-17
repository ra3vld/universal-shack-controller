#pragma once
#include "usc/ha.hpp"
#include "modbus.hpp"
#include "usc/application.hpp"
#include "usc/drivers.hpp"
#include "usc/local.hpp"
#include "usc/remote.hpp"
#include "usc/inputs.hpp"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "driver/ledc.h"
#include "nvs.h"
#include <map>
namespace usc::idf {
class Storage final : public ConfigStorage {
    nvs_handle_t handle_ = 0;

  public:
    Storage();
    bool read(std::string_view, std::string &) override;
    bool write(std::string_view, std::string_view) override;
    bool remove(std::string_view) override;
};
class Pins final : public DigitalPins {
  public:
    bool output(unsigned, bool) override;
    bool input(unsigned) override;
    bool input(unsigned, bool) override;
    bool write(unsigned, bool) override;
    bool read(unsigned, bool &) override;
};
class I2c final : public PeripheralBus {
    i2c_master_bus_handle_t bus_ = nullptr;
    bool owned_ = false;
    std::map<unsigned, i2c_master_dev_handle_t> devices_;
    i2c_master_dev_handle_t device(unsigned);

  public:
    ~I2c();
    bool open(unsigned port, int sda, int scl);
    bool transmit(unsigned, std::span<const uint8_t>) override;
    bool receive(unsigned, std::span<uint8_t>) override;
    bool readRegister(unsigned, uint8_t, std::span<uint8_t>) override;
};
class SerialTuner final : public TunerIo {
    uart_port_t port_;
    bool ready_ = false;

  public:
    explicit SerialTuner(uart_port_t p) : port_(p) {}
    ~SerialTuner();
    bool open(int tx, int rx, unsigned baud);
    bool write(uint8_t) override;
    size_t read(uint8_t *, size_t) override;
};
class AdcPool {
    std::map<adc_unit_t, adc_oneshot_unit_handle_t> units_;

  public:
    ~AdcPool() {
        reset();
    }
    bool configure(unsigned);
    bool read(unsigned, double &);
    void reset();
};
class NativePwm final : public IoDriver {
    IoDescriptor desc_;
    std::vector<unsigned> pins_, channels_;
    std::vector<double> safe_;
    unsigned timer_ = 0;
    static unsigned usedChannels_;
    static std::map<unsigned, std::pair<unsigned, unsigned>> timers_;

  public:
    NativePwm(std::string id, std::vector<unsigned> pins, unsigned frequency,
              std::vector<double> safe);
    ~NativePwm();
    bool start();
    const IoDescriptor &descriptor() const override {
        return desc_;
    }
    bool read(unsigned, double &) override {
        return false;
    }
    bool write(unsigned, double) override;
    bool flush() override {
        return true;
    }
    void safe() override;
};
class Adc final : public IoDriver {
    IoDescriptor desc_;
    AdcPool &pool_;
    std::vector<unsigned> pins_;

  public:
    explicit Adc(std::string id, unsigned count, AdcPool &pool)
        : desc_{std::move(id), "adc", "", 0, count, AnalogRead, 0}, pool_(pool) {}
    ~Adc();
    bool open(const std::vector<unsigned> &);
    const IoDescriptor &descriptor() const override {
        return desc_;
    }
    bool read(unsigned, double &) override;
    bool write(unsigned, double) override {
        return false;
    }
    bool flush() override {
        return true;
    }
    void safe() override {}
};
class Factory final : public DeviceFactory {
    SimulationFactory simulation_;
    Pins pins_;
    AdcPool adc_;
    InputManager inputs_;
    HomeAssistant ha_;
    ModbusLinks modbus_;
    Millis reportAt_=0;
    bool controlsEnabled_ = true;
    IoRegistry io_;
    std::map<std::string, std::unique_ptr<I2c>> buses_;
    std::vector<std::unique_ptr<BoundRotatorIo>> rotators_;
    std::vector<std::unique_ptr<SerialTuner>> tuners_;
    std::vector<std::unique_ptr<IoRelayBank>> banks_;
    Configuration config_;
    struct RemoteBinding {
        std::string peer;
        RemoteDevice *usc = nullptr;
        HudRotator *hud = nullptr;
        LegacyLdg *ldg = nullptr;
    };
    std::vector<RemoteBinding> remote_;
    std::vector<LdgTuner *> localTuners_;

  public:
    void controlsEnabled(bool enabled) {
        controlsEnabled_ = enabled;
    }
    bool liveReconfigure() const override {
        return false;
    }
    bool liveReconfigure(const Configuration &next) const override {
        return devicesCanApplyLive(config_, next);
    }
    void wifiApplied(const WifiSettings &settings) override {
        encodeWifi(config_.network.as<JsonVariant>(), settings);
    }
    std::string validate(const Configuration &) const override;
    bool prepare(const Configuration &, std::string &) override;
    std::unique_ptr<Device> create(JsonVariantConst, uint64_t, std::string &) override;
    void tick(Runtime &, Millis) override;
    void reset() override;
    bool ingest(std::string_view peer, std::string_view bytes, Runtime &, Millis);
    bool readInput(const Channel &channel,double &value) override { return io_.read(channel,value); }
    void inputState(JsonVariant out) const override { inputs_.state(out); }
};
} // namespace usc::idf
