// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/setup.hpp"
namespace usc {
class PreviewMqtt final : public MqttService {
    MqttStatus state_;
    MqttSettings saved_, candidate_;
    Millis now_ = 0, at_ = 0;

  public:
    explicit PreviewMqtt(MqttSettings settings = {}) : saved_(settings), candidate_(settings) {
        state_.connected = !settings.host.empty();
    }
    MqttStatus status() const override {
        return state_;
    }
    bool connect(const MqttSettings &s, std::string &error) override {
        error = validateMqtt(s);
        if (!error.empty())
            return false;
        candidate_ = s;
        state_.connecting = true;
        state_.connected = false;
        state_.error.clear();
        at_ = now_;
        return true;
    }
    void cancel() override {
        candidate_ = saved_;
        state_.connecting = false;
        state_.connected = !saved_.host.empty();
        state_.error.clear();
    }
    void keep() override {
        if (state_.connected)
            saved_ = candidate_;
    }
    void tick(Millis now) {
        now_ = now;
        if (state_.connecting && elapsed(now, at_, 700)) {
            state_.connecting = false;
            state_.error = candidate_.password == "wrongpass" ? "mqtt_auth"
                           : candidate_.host == "tls-error"   ? "mqtt_tls"
                           : candidate_.host == "unreachable" ? "mqtt_timeout"
                                                              : "";
            state_.connected = state_.error.empty();
        }
    }
};
class PreviewDiscovery final : public DiscoveryService {
    DiscoveryStatus state_;
    SearchTransport transport_ = SearchTransport::Udp;
    Kind kind_ = Kind::Rotator;
    Millis now_ = 0, at_ = 0;

  public:
    bool scan(SearchTransport t, Kind k, std::string &error) override {
        error.clear();
        state_.error.clear();
        state_.devices.clear();
        state_.scanning = true;
        ++state_.revision;
        transport_ = t;
        kind_ = k;
        at_ = now_;
        return true;
    }
    DiscoveryStatus status() const override {
        return state_;
    }
    void cancel() override {
        state_.scanning = false;
        ++state_.revision;
    }
    void tick(Millis now) {
        now_ = now;
        if (state_.scanning && elapsed(now, at_, 800)) {
            DiscoveredDevice d;
            d.identity = "preview-remote";
            d.label = kind_ == Kind::Rotator ? "G5500 (SIM)" : "Remote LDG (SIM)";
            d.protocol = kind_ == Kind::Rotator ? "g5500" : "ldg";
            d.kind = kind_;
            d.host = "192.168.1.90";
            d.node = "123456";
            d.port = kind_ == Kind::Rotator ? 4534 : 80;
            d.topic = "ldg/tuner/preview";
            d.transport = transport_;
            state_.devices.push_back(d);
            state_.scanning = false;
            ++state_.revision;
        }
    }
};
// All bindings are validated, but preview devices never access physical I/O or networks.
class SetupPreviewFactory final : public SimulationFactory {
  public:
    std::string validate(const Configuration &c) const override {
        return validateBoardConfiguration(c, jc4880p4Profile());
    }
    std::unique_ptr<Device> create(JsonVariantConst d, uint64_t epoch,
                                   std::string &error) override {
        JsonDocument copy;
        copy.set(d);
        copy["driver"] = "simulation";
        return SimulationFactory::create(copy.as<JsonVariantConst>(), epoch, error);
    }
};
} // namespace usc
