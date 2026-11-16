// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "io.hpp"
#include <span>
namespace usc {
// Bus arbitration is owned by the platform. Every transaction is bounded.
class PeripheralBus {
  public:
    virtual ~PeripheralBus() = default;
    virtual bool transmit(unsigned address, std::span<const uint8_t>) = 0;
    virtual bool receive(unsigned address, std::span<uint8_t>) = 0;
    virtual bool readRegister(unsigned address, uint8_t reg, std::span<uint8_t> out) {
        return transmit(address,{&reg,1}) && receive(address,out);
    }
};
// Same read-only register sequence and validity gates as the donor encoder driver.
class MagneticAngle final : public IoDriver {
    IoDescriptor desc_;
    PeripheralBus &bus_;
    bool mt_;
  public:
    MagneticAngle(std::string id, PeripheralBus &bus, unsigned address, bool mt)
        : desc_{std::move(id),mt?"mt6701":"as5600","",address,1,AnalogRead,0},bus_(bus),mt_(mt) {}
    const IoDescriptor &descriptor() const override { return desc_; }
    bool read(unsigned, double &) override;
    bool write(unsigned,double) override { return false; }
    bool flush() override { return true; }
    void safe() override {}
};
class DigitalPins {
  public:
    virtual ~DigitalPins() = default;
    virtual bool output(unsigned pin, bool initial) = 0;
    virtual bool input(unsigned pin) = 0;
    virtual bool input(unsigned pin, bool pullup) {
        (void)pullup;
        return input(pin);
    }
    virtual bool write(unsigned pin, bool value) = 0;
    virtual bool read(unsigned pin, bool &value) = 0;
};
class Pcf8575 final : public IoDriver {
    IoDescriptor desc_;
    PeripheralBus &bus_;
    uint16_t outputs_, safe_, value_;
    bool dirty_ = true;

  public:
    Pcf8575(std::string id, PeripheralBus &, unsigned address, uint16_t outputs, uint16_t safe);
    const IoDescriptor &descriptor() const override {
        return desc_;
    }
    bool write(unsigned, double) override;
    bool read(unsigned, double &) override;
    bool flush() override;
    void safe() override;
};
class Pca9685 final : public IoDriver {
    IoDescriptor desc_;
    PeripheralBus &bus_;
    std::array<double, 16> values_{}, safe_{};
    bool initialized_ = false, dirty_ = true;

  public:
    Pca9685(std::string id, PeripheralBus &, unsigned address, unsigned frequency,
            std::array<double, 16> safe = {});
    const IoDescriptor &descriptor() const override {
        return desc_;
    }
    // Call after the platform's oscillator startup wait (>= 500 us).
    bool start();
    bool write(unsigned, double) override;
    bool read(unsigned, double &) override {
        return false;
    } // A register echo is not contact feedback.
    bool flush() override;
    void safe() override;
};
class Shift595 final : public IoDriver {
    IoDescriptor desc_;
    DigitalPins &pins_;
    unsigned data_, clock_, latch_, oe_;
    std::vector<bool> values_, safe_;
    bool ready_ = false, dirty_ = true;

  public:
    Shift595(std::string id, DigitalPins &, unsigned data, unsigned clock, unsigned latch,
             unsigned oe, std::vector<bool> safe);
    bool start();
    const IoDescriptor &descriptor() const override {
        return desc_;
    }
    bool write(unsigned, double) override;
    bool read(unsigned, double &) override {
        return false;
    }
    bool flush() override;
    void safe() override;
};
class Gpio final : public IoDriver {
    IoDescriptor desc_;
    DigitalPins &pins_;
    std::vector<unsigned> mapping_;
    std::vector<bool> outputs_, safe_, pullups_;

  public:
    Gpio(std::string id, DigitalPins &, std::vector<unsigned> pins, std::vector<bool> outputs,
         std::vector<bool> safe, std::vector<bool> pullups = {});
    bool start();
    const IoDescriptor &descriptor() const override {
        return desc_;
    }
    bool write(unsigned, double) override;
    bool read(unsigned, double &) override;
    bool flush() override {
        return true;
    }
    void safe() override;
};
} // namespace usc
