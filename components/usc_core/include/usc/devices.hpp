#pragma once
#include "runtime.hpp"
#include "control.hpp"
#include "protocol.hpp"
#include "api.hpp"
#include "calibration.hpp"
// LDG's header names are distinct except protocol.hpp; its controller uses a
// relative include resolved within its own component.
#include "controller.hpp"
#include "ldg_tuner_backend.hpp"
namespace usc {
class RotatorIo {
  public:
    virtual ~RotatorIo() = default;
    virtual bool position(unsigned axis, double &degrees) = 0;
    virtual bool raw(unsigned, double &) { return false; }
    virtual bool drive(unsigned axis, double signedOutput) = 0;
    virtual void stop() = 0;
};
class Rotator final : public Device {
    DeviceId id_;
    std::string label_;
    uint64_t epoch_;
    forkrot::Controller core_;
    forkrot::Protocol protocol_{core_};
    forkrot::Settings settings_;
    forkrot::Calibration calibration_{core_};
    RotatorIo *io_ = nullptr;
    uint32_t serial_ = 0;
    Millis at_ = 0;

  public:
    Rotator(DeviceId, std::string, uint64_t, bool simulation, RotatorIo *io = nullptr);
    Rotator *localRotator() override {
        return this;
    }
    forkrot::Controller &core() {
        return core_;
    }
    forkrot::Protocol &protocol() {
        return protocol_;
    }
    forkrot::Calibration &calibration() {
        return calibration_;
    }
    forkrot::Response api(std::string path, const forkrot::Form &, Millis);
    std::string details(Millis) const;
    Snapshot snapshot(Millis) const override;
    Reply command(const Command &, Millis) override;
    void tick(Millis) override;
    void shutdown(Millis) override;
};
class TunerIo {
  public:
    virtual ~TunerIo() = default;
    virtual bool write(uint8_t) = 0;
    virtual size_t read(uint8_t *, size_t) = 0;
};
class LdgTuner final : public Device {
    DeviceId id_;
    std::string label_;
    uint64_t epoch_;
    ldg::Operations operations_;
    ldg::Controller core_;
    ldg::TunerBackend backend_{core_};
    TunerIo &io_;
    bool transmitAllowed_ = false;
    static tuner::Id token(uint64_t);
    static tuner::Id requestId(std::string_view);

  public:
    LdgTuner(DeviceId, std::string, uint64_t, TunerIo &);
    ldg::Controller &core() {
        return core_;
    }
    bool readyForUpdate(Millis now) const override { return core_.canPause(now); }
    Snapshot snapshot(Millis) const override;
    Reply command(const Command &, Millis) override;
    Result progress(const Command &, Millis) const override;
    void tick(Millis) override;
    void shutdown(Millis) override;
    void allow(bool value) {
        transmitAllowed_ = value;
    }
};
class SimulatedTuner final : public Device {
    Snapshot state_;
    std::string operatingMode_ = "manual";
    Millis tuneAt_ = 0, tuneDuration_ = 0, tickAt_ = 0;
    bool tuned_ = false;

  public:
    SimulatedTuner(DeviceId, std::string, uint64_t);
    Snapshot snapshot(Millis now) const override;
    Reply command(const Command &, Millis) override;
    void tick(Millis) override;
    void shutdown(Millis) override {}
};
} // namespace usc
