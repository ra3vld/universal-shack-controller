// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "control.hpp"
#include "protocol.hpp"
#include "hud.hpp"
#include <functional>
namespace usc {
// A separate HUD instance issues discovery frames only; it never selects a peer.
class HudScanner final : public forkrot::HudTransport {
    forkrot::Controller controller_;
    forkrot::Protocol protocol_{controller_};
    forkrot::Hud hud_{controller_, protocol_};
    std::function<bool(const forkrot::HudEndpoint &, const uint8_t *, size_t)> send_;

  public:
    HudScanner(uint64_t node, uint64_t boot, decltype(send_) send) : send_(std::move(send)) {
        hud_.config.role = forkrot::DeviceRole::Hud;
        hud_.begin(node, boot);
        hud_.setTransport(this);
    }
    bool sendHud(const forkrot::HudEndpoint &e, const uint8_t *p, size_t n) override {
        return send_(e, p, n);
    }
    bool scan(forkrot::HudEndpoint e, uint32_t now) {
        hud_.now = now;
        return hud_.discover(e);
    }
    void receive(forkrot::HudEndpoint e, const uint8_t *p, size_t n, uint32_t now) {
        hud_.receive(e, p, n, now);
    }
    const forkrot::HudPeer *peers() const {
        return hud_.peers();
    }
};
} // namespace usc
