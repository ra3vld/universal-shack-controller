// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/wifi.hpp"
namespace usc {
class PreviewWifi final : public WifiService {
    WifiStatus state_;
    WifiSettings saved_, candidate_;
    Millis now_ = 0, at_ = 0;

  public:
    explicit PreviewWifi(const WifiSettings &settings) : saved_(settings) {
        state_.apSsid = "USC-PREVIEW";
        state_.apPassword = "04172836";
        state_.simulated = true;
        if (!settings.ssid.empty()) {
            state_.connected = true;
            state_.ssid = settings.ssid;
            state_.ip = settings.dhcp ? "192.168.1.87" : settings.ip;
        }
    }
    WifiStatus status() const override {
        return state_;
    }
    bool scan(std::string &error) override {
        if (state_.trial) {
            error = "wifi_busy";
            return false;
        }
        state_.scanning = true;
        state_.error.clear();
        at_ = now_;
        return true;
    }
    bool connect(const WifiSettings &settings, std::string &error) override {
        error = validateWifi(settings);
        if (!error.empty())
            return false;
        candidate_ = settings;
        state_.connecting = true;
        state_.connected = false;
        state_.trial = true;
        state_.error.clear();
        at_ = now_;
        return true;
    }
    void cancel() override {
        state_.trial = false;
        state_.connecting = false;
        state_.connected = !saved_.ssid.empty();
        state_.ssid = saved_.ssid;
        state_.ip = state_.connected ? (saved_.dhcp ? "192.168.1.87" : saved_.ip) : "";
        state_.error.clear();
    }
    bool keep(const std::function<bool(std::string &)> &persist, std::string &error) override {
        if (!state_.trial || !state_.connected) {
            error = "wifi_not_connected";
            return false;
        }
        if (!persist(error))
            return false;
        saved_ = candidate_;
        state_.trial = false;
        return true;
    }
    void tick(Millis now) {
        now_ = now;
        if (state_.scanning && elapsed(now, at_, 650)) {
            state_.scanning = false;
            state_.networks = {{"RA3VLD Shack", -42, true, true},
                               {"Workshop", -61, true, true},
                               {"Guest Wi-Fi", -78, false, true}};
            ++state_.scanRevision;
        }
        if (state_.connecting && elapsed(now, at_, 1000)) {
            if (candidate_.password == "wrongpass") {
                cancel();
                state_.error = "wifi_auth";
            } else {
                state_.connected = true;
                state_.connecting = false;
                state_.ssid = candidate_.ssid;
                state_.ip = candidate_.dhcp ? "192.168.1.87" : candidate_.ip;
                at_ = now;
            }
        }
        if (state_.trial && state_.connected && elapsed(now, at_, 60000)) {
            cancel();
            state_.error = "wifi_timeout";
        }
    }
};
} // namespace usc
