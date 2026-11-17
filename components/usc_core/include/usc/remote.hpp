// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "devices.hpp"
#include "hud.hpp"
#include <functional>
namespace usc {
using SendPacket = std::function<bool(std::string_view destination, std::string_view payload)>;
class RemoteDevice final : public Device {
    Snapshot state_;
    std::string peer_, remoteId_;
    SendPacket send_;
    std::map<std::string, Result> replies_;
    std::map<std::string, Millis> submitted_;
    Millis received_ = 0, remoteTime_ = 0, queried_ = 0;
    bool valid_ = false;

  public:
    RemoteDevice(DeviceId, std::string, Kind, std::string peer, std::string remote, SendPacket);
    bool ingest(JsonVariantConst, Millis remoteTime, Millis received);
    bool acknowledge(JsonVariantConst);
    Result progress(const Command &, Millis) const override;
    Snapshot snapshot(Millis) const override;
    Reply command(const Command &, Millis) override;
    void tick(Millis) override;
    void shutdown(Millis) override;
    const std::string &peer() const {
        return peer_;
    }
};
class LegacyLdg final : public Device {
    Snapshot state_;
    std::string bypassExitMode_="auto";
    std::string peer_;
    SendPacket send_;
    Millis received_ = 0, queried_ = 0;
    bool valid_ = false;

  public:
    LegacyLdg(DeviceId, std::string, uint64_t, std::string, SendPacket);
    bool ingest(JsonVariantConst, Millis);
    Snapshot snapshot(Millis) const override;
    Reply command(const Command &, Millis) override;
    void tick(Millis) override;
    void shutdown(Millis) override {}
};
class HudRotator final : public Device, public forkrot::HudTransport {
    Rotator rotor_;
    forkrot::Hud hud_;
    std::string peer_;
    forkrot::HudEndpoint endpoint_;
    std::function<bool(const uint8_t *, size_t)> send_;

  public:
    Rotator *protocolRotator() override { return &rotor_; }
    forkrot::Hud &hud() { return hud_; }
    HudRotator(DeviceId, std::string, uint64_t boot, uint64_t localNode, uint64_t remoteNode,
               forkrot::HudEndpoint, std::function<bool(const uint8_t *, size_t)>);
    bool sendHud(const forkrot::HudEndpoint &, const uint8_t *, size_t) override;
    void receive(const uint8_t *, size_t, Millis);
    Snapshot snapshot(Millis) const override;
    Reply command(const Command &, Millis) override;
    void tick(Millis) override;
    void shutdown(Millis) override;
};
} // namespace usc
