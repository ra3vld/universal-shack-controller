// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "types.hpp"
#include <map>
#include <memory>
namespace usc {
enum IoCapability : uint8_t {
    DigitalRead = 1,
    DigitalWrite = 2,
    Pwm = 4,
    AnalogRead = 8,
    AnalogWrite = 16,
    ImmediateStop = 32
};
struct Channel {
    std::string device;
    unsigned channel = 0;
    bool inverted = false;
    bool operator==(const Channel &) const = default;
};
struct IoDescriptor {
    std::string id, driver, bus;
    unsigned address = 0, channels = 0;
    uint8_t capabilities = 0;
    unsigned frequency = 0;
};
class IoDriver {
  public:
    virtual ~IoDriver() = default;
    virtual const IoDescriptor &descriptor() const = 0;
    virtual bool write(unsigned channel, double value) = 0;
    virtual bool read(unsigned channel, double &value) = 0;
    virtual bool flush() = 0;
    virtual void safe() = 0;
};
struct ResourceClaim {
    std::string owner, resource;
    unsigned channel = 0;
    uint8_t capability = 0;
};
class Resources {
    std::map<std::string, IoDescriptor> descriptors_;
    std::vector<ResourceClaim> claims_;

  public:
    bool add(IoDescriptor, std::string &error);
    bool claim(ResourceClaim, std::string &error);
    const auto &descriptors() const {
        return descriptors_;
    }
    void clear() {
        descriptors_.clear();
        claims_.clear();
    }
};
class IoRegistry {
    std::map<std::string, std::unique_ptr<IoDriver>> drivers_;

  public:
    bool add(std::unique_ptr<IoDriver> driver);
    IoDriver *get(std::string_view id) const;
    bool write(const Channel &, double);
    bool read(const Channel &, double &);
    bool flush();
    void safe();
    void clear() {
        drivers_.clear();
    }
};
class RelayBank {
  public:
    virtual ~RelayBank() = default;
    virtual bool inhibit(bool asserted) = 0;
    virtual bool permit(const std::vector<bool> &permitted) = 0;
    virtual bool apply(const std::vector<bool> &) = 0;
    virtual bool feedback(const std::vector<bool> &) {
        return true;
    }
    virtual bool physicalFeedback() const {
        return false;
    }
};
class IoRelayBank final : public RelayBank {
    IoRegistry &io_;
    std::vector<Channel> outputs_, inhibits_, feedback_;

  public:
    IoRelayBank(IoRegistry &io, std::vector<Channel> out, std::vector<Channel> inh,
                std::vector<Channel> feedback = {})
        : io_(io), outputs_(std::move(out)), inhibits_(std::move(inh)),
          feedback_(std::move(feedback)) {}
    bool inhibit(bool) override;
    bool permit(const std::vector<bool> &) override;
    bool apply(const std::vector<bool> &) override;
    bool feedback(const std::vector<bool> &) override;
    bool physicalFeedback() const override {
        return !feedback_.empty();
    }
};
} // namespace usc
