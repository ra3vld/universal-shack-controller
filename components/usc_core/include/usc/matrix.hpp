// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "io.hpp"
namespace usc {
struct RadioEvidence {
    bool pttKnown = false, ptt = false, telemetryKnown = false, transmitting = false,
         tuning = false;
    bool rfKnown = false;
    double watts = 0;
    Millis pttAt = 0, telemetryAt = 0, rfAt = 0;
    bool safe(Millis now, bool checkPtt = true, bool checkTci = true) const {
        return (!checkPtt || (pttKnown && !ptt && !elapsed(now, pttAt, 150))) &&
               (!checkTci ||
                (telemetryKnown && !transmitting && !tuning && !elapsed(now, telemetryAt, 3000))) &&
               (!rfKnown || (!elapsed(now, rfAt, 500) && std::isfinite(watts) && watts == 0));
    }
};
struct MatrixConnection {
    unsigned input = 0, antenna = 0;
    std::vector<bool> bits;
};
struct MatrixConfig {
    unsigned inputs = 1, antennas = 6, outputs = 6;
    bool latching = false;
    bool requirePtt = true, requireTci = true, useInhibit = true;
    Millis breakMs = 100, settleMs = 100, pulseMs = 50, timeoutMs = 5000;
    std::vector<bool> safe;
    std::vector<MatrixConnection> connections;
    // For latching relays each logical bit has two physical coils, SET then RESET.
};
std::string validate(const MatrixConfig &);
class Matrix final : public Device {
    enum class Phase {
        Uninitialized,
        Idle,
        Waiting,
        Break,
        ResetPulse,
        Make,
        SetPulse,
        Settle,
        Fault
    };
    DeviceId id_;
    std::string label_;
    uint64_t epoch_;
    MatrixConfig config_;
    RelayBank &bank_;
    Phase phase_ = Phase::Uninitialized;
    std::vector<int> active_, wanted_;
    std::vector<bool> desired_, applied_;
    std::vector<RadioEvidence> radios_;
    std::vector<std::string> owners_;
    std::vector<uint64_t> bands_;
    std::vector<bool> manual_;
    Millis at_ = 0, started_ = 0;
    uint32_t sequence_ = 0;
    std::string fault_;
    bool inhibit_ = true, simulated_ = false;
    bool safe(Millis) const;
    bool pattern(const std::vector<int> &, std::vector<bool> &) const;
    bool coils(const std::vector<bool> &, bool reset);
    void fail(std::string);

  public:
    Matrix(DeviceId, std::string, uint64_t, MatrixConfig, RelayBank &, bool simulated = false);
    void radio(unsigned input, RadioEvidence e) {
        if (input < radios_.size())
            radios_[input] = e;
    }
    void lock(unsigned input, std::string owner) {
        if (input < owners_.size())
            owners_[input] = std::move(owner);
    }
    Result automatic(unsigned input, int antenna, uint64_t band, Millis now);
    Snapshot snapshot(Millis) const override;
    bool readyForUpdate(Millis now) const override { return !snapshot(now).busy && safe(now); }
    Reply command(const Command &, Millis) override;
    Result progress(const Command &, Millis) const override;
    void tick(Millis) override;
    void shutdown(Millis) override;
};
} // namespace usc
