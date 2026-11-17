// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "devices.hpp"
#include "wifi.hpp"
#include "display.hpp"
#include <functional>
namespace usc {
struct HttpResponse {
    int status = 200;
    std::string body;
};
// Factories own physical resources; callbacks never run from an ISR or network task.
class DeviceFactory {
  public:
    virtual ~DeviceFactory() = default;
    virtual std::string validate(const Configuration &) const = 0;
    virtual bool liveReconfigure() const {
        return true;
    }
    virtual bool liveReconfigure(const Configuration &) const {
        return liveReconfigure();
    }
    virtual void wifiApplied(const WifiSettings &) {}
    virtual bool prepare(const Configuration &, std::string &) = 0;
    virtual std::unique_ptr<Device> create(JsonVariantConst, uint64_t, std::string &) = 0;
    virtual void tick(Runtime &, Millis) {}
    virtual bool readInput(const Channel &, double &) { return false; }
    virtual void inputState(JsonVariant) const {}
    virtual void reset() = 0;
};
class Application {
    ConfigStore store_;
    DeviceFactory &factory_;
    Runtime runtime_;
    DisplayControl display_;
    uint64_t boot_;
    uint32_t generation_ = 0;
    Millis trialAt_ = 0;
    std::string fault_;
    JsonDocument bootDevices_, bootHardware_, bootNetwork_, bootControls_;
    bool restartRequested_ = false, setupEditing_ = false;
    bool restartRequired() const;
    bool restore(Millis, std::string &);
    std::function<void(Millis)> beforeChange_;
    bool install(Millis, std::string &);
    [[gnu::noinline]] HttpResponse requestPost(std::string_view,JsonVariantConst,Millis);
    [[gnu::noinline]] HttpResponse configurationRequest(std::string_view,JsonVariantConst,Millis);
    [[gnu::noinline]] HttpResponse proposeDeviceRequest(JsonVariantConst,Millis);
    [[gnu::noinline]] HttpResponse proposeInputsRequest(JsonVariantConst,Millis);
    [[gnu::noinline]] HttpResponse digitalRequest(JsonVariantConst);
    [[gnu::noinline]] HttpResponse deviceSettingsRequest(JsonVariantConst,Millis);
    [[gnu::noinline]] HttpResponse deviceCommandRequest(JsonVariantConst,Millis);
    [[gnu::noinline]] HttpResponse nativeSettingsRequest(std::string_view,JsonVariantConst,Millis);
    [[gnu::noinline]] HttpResponse nativeActionRequest(std::string_view,JsonVariantConst,Millis);
    [[gnu::noinline]] HttpResponse nativeRotatorRequest(std::string_view,JsonVariantConst,Millis);

  public:
    Application(ConfigStorage &storage, DeviceFactory &factory, uint64_t boot)
        : store_(storage), factory_(factory), boot_(boot) {}
    bool begin(Millis, std::string &);
    bool saveWifi(const WifiSettings &, uint32_t expectedRevision, Millis, std::string &);
    bool saveLanguage(std::string_view, uint32_t expectedRevision, std::string &);
    bool saveBrightness(unsigned, uint32_t expectedRevision, std::string &);
    bool saveDisplay(JsonVariantConst, uint32_t expectedRevision, std::string &);
    unsigned brightness() const { return display_.percent(); }
    bool sampleInput(const Channel &channel,double &value) { return factory_.readInput(channel,value); }
    bool saveSetup(Configuration, uint32_t expectedRevision, Millis, std::string &);
    bool restartRequested() const {
        return restartRequested_;
    }
    bool trial() const { return store_.trial(); }
    bool setupEditing() const {
        return setupEditing_;
    }
    void setupEditing(bool value) {
        setupEditing_ = value;
    }
    void beforeChange(std::function<void(Millis)> callback) {
        beforeChange_ = std::move(callback);
    }
    void tick(Millis);
    Runtime &runtime() {
        return runtime_;
    }
    const Configuration &config() const {
        return store_.active();
    }
    HttpResponse request(std::string_view method, std::string_view path, std::string_view body,
                         Millis now);
    std::string state(Millis) const;
};
// Explicit desktop/demo hardware. Refuses physical and remote drivers.
class SimulationFactory : public DeviceFactory {
    struct Bank : RelayBank {
        std::vector<bool> levels, permits;
        bool inhibit(bool value) override {
            for (size_t i = 0; i < permits.size(); ++i)
                permits[i] = !value;
            return true;
        }
        bool permit(const std::vector<bool> &value) override {
            permits = value;
            return true;
        }
        bool apply(const std::vector<bool> &value) override {
            levels = value;
            return true;
        }
    };
    std::vector<std::unique_ptr<Bank>> banks_;

  public:
    std::string validate(const Configuration &) const override;
    bool prepare(const Configuration &, std::string &) override {
        return true;
    }
    std::unique_ptr<Device> create(JsonVariantConst, uint64_t, std::string &) override;
    void tick(Runtime &, Millis) override;
    void reset() override {
        banks_.clear();
    }
};
Configuration demoConfiguration();
} // namespace usc
