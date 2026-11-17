#include "usc/devices.hpp"
#include <algorithm>
#include "motion_json.hpp"
#include "mqtt_protocol.h"
namespace usc {
static Result mapped(forkrot::Result r) {
    switch (r) {
    case forkrot::Result::Ok:
        return Result::Success;
    case forkrot::Result::Pending:
    case forkrot::Result::Deferred:
        return Result::Accepted;
    case forkrot::Result::Busy:
        return Result::Busy;
    case forkrot::Result::Unavailable:
        return Result::Unavailable;
    case forkrot::Result::NotCalibrated:
        return Result::Unsafe;
    case forkrot::Result::Timeout:
        return Result::Expired;
    case forkrot::Result::Cancelled:
        return Result::Cancelled;
    default:
        return Result::Invalid;
    }
}
Rotator::Rotator(DeviceId id, std::string label, uint64_t epoch, bool simulation, RotatorIo *io)
    : id_(std::move(id)), label_(std::move(label)), epoch_(epoch), io_(io) {
    forkrot::HardwareConfig h;
    h.simulation = simulation ? forkrot::SimulationMechanics : 0;
    for (auto &axis : h.axes) {
        axis.direction = simulation || io;
        axis.variableSpeed = true;
        axis.feedback = true;
    }
    if (simulation)
        for (auto &settings : core_.motionSettings)
            settings.ready = true;
    h.drive = DRIVE_BTS7960;
    core_.configureHardware(h);
    core_.prepareMotion();
    protocol_.rotorName = label_;
}
Snapshot Rotator::snapshot(Millis now) const {
    Snapshot s;
    s.id = id_;
    s.label = label_;
    s.kind = Kind::Rotator;
    s.epoch = epoch_;
    s.sequence = serial_;
    s.connected = core_.available() && (io_ || core_.hardware.simulation || core_.remote);
    s.busy = core_.controlActive();
    s.simulated = core_.hardware.simulation;
    s.sampledAt = at_;
    s.ageMs = now - at_;
    s.capabilities.az = true;
    s.capabilities.el = core_.model == forkrot::Model::G5500;
    s.capabilities.variableSpeed = core_.variableSpeed(0);
    s.az = core_.axes[0].calibrated ? core_.axes[0].current : NAN;
    s.el = core_.axes[1].calibrated ? core_.axes[1].current : NAN;
    s.pendingAz = core_.pendingValid && core_.pending.hasAz;
    s.pendingEl = core_.pendingValid && core_.pending.hasEl;
    s.targetAz = s.pendingAz ? core_.pending.az : core_.targetKnown ? core_.axes[0].target : NAN;
    s.targetEl = s.pendingEl ? core_.pending.el : core_.targetKnown ? core_.axes[1].target : NAN;
    s.speedAz = core_.runtimeSpeedLimit(0) > 0
                    ? 100 * core_.runtimeSpeed(0) / core_.runtimeSpeedLimit(0)
                    : NAN;
    s.speedEl = core_.runtimeSpeedLimit(1) > 0
                    ? 100 * core_.runtimeSpeed(1) / core_.runtimeSpeedLimit(1)
                    : NAN;
    s.minimumAz = core_.minimum;
    s.maximumAz = core_.maximum;
    s.minimumEl = core_.elRange.start;
    s.maximumEl = core_.elRange.end;
    s.mode = forkrot::Controller::modeName(core_.mode);
    s.fault = core_.fault;
    s.evidence = s.simulated ? Evidence::Unknown : Evidence::Physical;
    return s;
}
Reply Rotator::command(const Command &c, Millis now) {
    forkrot::Result result = forkrot::Result::Invalid;
    switch (c.op) {
    case Op::Stop:
        core_.stopNow(-1, now);
        if (io_)
            io_->stop();
        result = forkrot::Result::Ok;
        break;
    case Op::Confirm:
        result = core_.execute(now);
        break;
    case Op::Target:
        result = core_.target({float(c.a), float(c.b), true, core_.model == forkrot::Model::G5500},
                              c.external, now);
        break;
    case Op::Jog:
    case Op::Release: {
        uint64_t owner = 1469598103934665603ull;
        for (auto ch : c.owner)
            owner = (owner ^ uint8_t(ch)) * 1099511628211ull;
        result = core_.manualDrive(owner, epoch_, c.gesture, c.serial,
                                   core_.model == forkrot::Model::G5500 ? 3 : 1, float(c.a),
                                   float(c.b), c.op == Op::Release, now, c.leaseMs, c.absoluteSpeed);
        break;
    }
    case Op::Mode:
        if (c.index >= 0 && c.index <= 2)
            result = core_.setMode(forkrot::Mode(c.index), now);
        break;
    case Op::Preset:
        if (c.index >= 0 && c.index < 4)
            result = core_.preset(c.index, now);
        break;
    case Op::SavePreset:
        if (c.index >= 0 && c.index < 4)
            result = core_.savePreset(c.index, c.label.empty() ? "P"+std::to_string(c.index+1) : c.label,
                                     {float(c.a), float(c.b), true, core_.model == forkrot::Model::G5500});
        break;
    case Op::Speed: {
        if (c.index >= 0 && c.index < 2 && c.a >= 0 && c.a <= 100)
            result =
                core_.setRuntimeSpeed(c.index, c.a * core_.runtimeSpeedLimit(c.index) / 100., now);
        break;
    }
    case Op::ResetFault:
        result = core_.resetMotion(-1, now);
        break;
    default:
        return {c.request, id_, Result::Unsupported, {}};
    }
    ++serial_;
    return {c.request, id_, mapped(result), forkrot::Controller::resultName(result)};
}
forkrot::Response Rotator::api(std::string path, const forkrot::Form &form, Millis now) {
    if(path=="/api/motion/coast") {
        const auto action=form.find("action");
        auto result=forkrot::Result::Invalid;
        if(action!=form.end()) {
            if(action->second=="cancel"){core_.cancelCoast(now);result=forkrot::Result::Ok;}
            else {
                const auto axis=form.find("axis");
                if(axis!=form.end() && (axis->second=="0" || axis->second=="1")) {
                    const unsigned index=axis->second=="1";
                    if(action->second=="apply")result=core_.applyCoast(index,now);
                    else if(action->second=="start") {
                        const auto direction=form.find("direction"),travel=form.find("travel");
                        float degrees;
                        if(direction!=form.end() && travel!=form.end() &&
                           (direction->second=="0" || direction->second=="1") && forkrot::number(travel->second,degrees))
                            result=core_.startCoast(index,direction->second=="1"?1:-1,degrees,now);
                    }
                }
            }
        }
        return {result==forkrot::Result::Ok?200:400,"{\"result\":\""+std::string(forkrot::Controller::resultName(result))+"\"}"};
    }
    if (form.size()>128) return {400,"{\"error\":\"too_many_fields\"}"};
    std::vector<forkrot::FormArgument> fields;
    fields.reserve(form.size());
    for (const auto &entry:form) fields.emplace_back(entry.first,entry.second);
    return forkrot::apiView(core_,protocol_,settings_,path,{fields.data(),fields.size()},now);
}
std::string Rotator::details(Millis now) const {
    std::vector<char> buffer(forkrot::STATUS_JSON_CAPACITY);
    forkrot::JsonWriter writer(buffer.data(),buffer.size());
    if (!forkrot::writeStateJson(writer,core_,protocol_,settings_,now)) return "{}";
    JsonDocument out;
    deserializeJson(out,buffer.data(),writer.size());
    forkrot::JsonWriter tuneWriter(buffer.data(),buffer.size());
    if(forkrot::writeAutoTune(tuneWriter,core_,true))deserializeJson(out["autotune"],buffer.data(),tuneWriter.size());
    const auto &c=core_.coast;
    out["coast"]["phase"]=unsigned(c.phase);out["coast"]["axis"]=c.axis;
    out["coast"]["id"]=c.id;out["coast"]["reason"]=c.reason;
    for(unsigned axis=0;axis<2;++axis) {
        double raw;
        if(io_ && io_->raw(axis,raw))out["raw"][axis]=raw;
        for(unsigned direction=0;direction<2;++direction) {
            out["coast"]["degrees"][axis][direction]=c.degrees[axis][direction];
            out["coast"]["seconds"][axis][direction]=c.seconds[axis][direction];
        }
    }
    auto settings=out["settings"].to<JsonObject>();
    for (const char *key:{"model","speedEnabled","externalAzMode","n1mmManualFollow","pstManualFollow","gs232ManualFollow","rotctldManualFollow"})
        settings[key].set(out[key]);
    settings["controlHz"]=1000/core_.controlPeriodMs();
    for (unsigned axis=0;axis<2;++axis) {
        const std::string prefix=axis?"el":"az";
        for (const char *key:{"SpeedPercent","StartSpeedPercent","ApproachSpeedPercent","AccelerationMs","DecelerationMs","SlowdownDegrees","CoastDegrees","DecelerationFactor"})
            settings[prefix+key].set(out[prefix+key]);
        const auto &m=core_.motionSettings[axis];
        settings[prefix+"RegulatorMode"]=forkrot::regulatorName(m.mode);
        settings[prefix+"MotionKickEnabled"]=m.kickEnabled;
        settings[prefix+"MotionHoldEnabled"]=m.holdEnabled;
        for(const auto &f:forkrot::motionRealFields)settings[prefix+"Motion"+f.name]=m.*f.member;
        for(const auto &f:forkrot::motionIntFields)settings[prefix+"Motion"+f.name]=m.*f.member;
    }
    std::string bytes;serializeJson(out,bytes);return bytes;
}
void Rotator::tick(Millis now) {
    if (core_.remote) {
        at_ = now;
        return;
    }
    if (io_)
        for (unsigned axis = 0; axis < (core_.model == forkrot::Model::G5500 ? 2u : 1u); ++axis) {
            double degrees;
            if (io_->position(axis, degrees) && std::isfinite(degrees))
                core_.feedbackAt(axis, degrees, true, now);
        }
    core_.tick(now);
    at_ = now;
    if (io_)
        for (unsigned axis = 0; axis < (core_.model == forkrot::Model::G5500 ? 2u : 1u); ++axis) {
            const auto &a = core_.axes[axis];
            if (!io_->drive(axis, a.direction * double(a.speedOutputPercent) / 100.)) {
                core_.stopNow(-1, now);
                io_->stop();
                core_.driveFault = true;
                core_.fault = "drive_io_failed";
            }
        }
}
void Rotator::shutdown(Millis now) {
    core_.stopNow(-1, now);
    if (io_)
        io_->stop();
}
ldg::Id LdgTuner::token(uint64_t n) {
    ldg::Id t{};
    for (unsigned i = 0; i < 8; ++i)
        t[i] = uint8_t(n >> (8 * i));
    return t;
}
LdgTuner::LdgTuner(DeviceId id, std::string label, uint64_t epoch, TunerIo &io)
    : id_(std::move(id)), label_(std::move(label)), epoch_(epoch),
      core_({this, [](void *p, uint8_t b) { return static_cast<LdgTuner *>(p)->io_.write(b); },
             [](void *p, uint8_t b) {
                 auto *s = static_cast<LdgTuner *>(p);
                 return s->transmitAllowed_ || b == TUNER_CMD_SYNC || b == TUNER_CMD_METER_START ||
                        b == TUNER_CMD_METER_STOP || b == TUNER_CMD_WAKE;
             }},
            token(epoch), operations_),
      io_(io) {}
Snapshot LdgTuner::snapshot(Millis now) const {
    auto state = core_.state(now);
    Snapshot s;
    s.id = id_;
    s.label = label_;
    s.kind = Kind::Tuner;
    s.epoch = epoch_;
    s.sequence = core_.sequence();
    s.connected = state.meterAgeMs < 3000;
    s.busy = core_.busy();
    s.ageMs = state.meterAgeMs;
    s.sampledAt = now - s.ageMs;
    s.capabilities.memoryTune = s.capabilities.fullTune = s.capabilities.bypass =
        s.capabilities.autoMode = s.capabilities.controlledMode = s.capabilities.rf = true;
    s.capabilities.ports = 2;
    s.band=ldg::bandName(ldg::lastKnownBand(state));
    s.frequencyHz=state.radio.frequencyValid?state.radio.txFrequencyHz:0;
    s.txKnown=state.radio.connection==ldg::RadioConnection::Ready && state.radio.rxKnown && state.radio.tuneKnown && state.radio.ageMs<=ldg::RadioState::LivenessMs;
    s.txActive=state.radio.transmitting || state.radio.tuning;
    if (state.meterValid) {
        s.forward = state.meter.forward_power_watts;
        s.reflected = state.meter.reflected_power_watts;
        s.swr = state.meter.swr;
    }
    s.antenna = state.antenna == ANT_UNKNOWN ? -1 : int(state.antenna) - 1;
    auto mode = state.mode==MODE_BYPASS?MODE_BYPASS:ldg::operatingMode(state);
    s.mode = mode == MODE_AUTO         ? "auto"
             : mode == MODE_MANUAL     ? "manual"
             : mode == MODE_CONTROLLED ? "controlled"
             : mode == MODE_BYPASS     ? "bypass"
                                       : "unknown";
    s.evidence = Evidence::Acknowledged;
    return s;
}
Reply LdgTuner::command(const Command &c, Millis now) {
    uint8_t cmd = 0;
    switch (c.op) {
    case Op::TuneMemory:
        cmd = TUNER_CMD_MEM_TUNE;
        break;
    case Op::TuneFull:
        cmd = TUNER_CMD_FULL_TUNE;
        break;
    case Op::Bypass:
        {const auto state=core_.state(now);cmd=state.mode==MODE_BYPASS?(state.tuningManaged?TUNER_CMD_CONTROLLED_MODE:TUNER_CMD_AUTO_MODE):TUNER_CMD_BYPASS;}
        break;
    case Op::Antenna:
        if (c.index == 0)
            cmd = TUNER_CMD_SELECT_ANT_A;
        else if (c.index == 1)
            cmd = TUNER_CMD_SELECT_ANT_B;
        break;
    case Op::Mode:
        if (c.index == 0)
            cmd = TUNER_CMD_MANUAL_MODE;
        else if (c.index == 1)
            cmd = TUNER_CMD_AUTO_MODE;
        else if (c.index == 2)
            cmd = TUNER_CMD_CONTROLLED_MODE;
        break;
    default:
        return {c.request, id_, Result::Unsupported, {}};
    }
    if (!cmd)
        return {c.request, id_, Result::Invalid, {}};
    ldg::Request req;
    req.target = token(epoch_);
    uint64_t hash = 1469598103934665603ull;
    for (auto b : c.request)
        hash = (hash ^ uint8_t(b)) * 1099511628211ull;
    req.id = token(hash);
    req.command = cmd;
    req.expires = c.expires;
    unsigned index;
    auto result = core_.submit(req, now, index);
    return {c.request, id_,
            result == ldg::Result::Success  ? Result::Accepted
            : result == ldg::Result::Busy   ? Result::Busy
            : result == ldg::Result::Unsafe ? Result::Unsafe
                                            : Result::Failed,
            ldg::resultName(result)};
}
Result LdgTuner::progress(const Command &c, Millis) const {
    uint64_t hash = 1469598103934665603ull;
    for (auto b : c.request)
        hash = (hash ^ uint8_t(b)) * 1099511628211ull;
    auto *operation = operations_.find(token(hash));
    if (!operation)
        return Result::Unknown;
    if (operation->state == ldg::OperationState::Queued)
        return Result::Accepted;
    if (operation->state == ldg::OperationState::Running)
        return Result::Running;
    switch (operation->result) {
    case ldg::Result::Success:
        return Result::Success;
    case ldg::Result::Expired:
        return Result::Expired;
    case ldg::Result::TargetChanged:
        return Result::ContextChanged;
    case ldg::Result::Unsafe:
        return Result::Unsafe;
    case ldg::Result::Cancelled:
        return Result::Cancelled;
    default:
        return Result::Failed;
    }
}
void LdgTuner::tick(Millis now) {
    uint8_t data[128];
    size_t n = io_.read(data, sizeof data);
    if (n)
        core_.feed(data, n, now);
    core_.tick(now);
}
void LdgTuner::shutdown(Millis) {
    core_.pause(true);
}
SimulatedTuner::SimulatedTuner(DeviceId id, std::string label, uint64_t epoch) {
    state_.id = std::move(id);
    state_.label = std::move(label);
    state_.epoch = epoch;
    state_.kind = Kind::Tuner;
    state_.connected = true;
    state_.simulated = true;
    state_.capabilities.memoryTune = state_.capabilities.fullTune = state_.capabilities.bypass =
        state_.capabilities.autoMode = state_.capabilities.controlledMode = state_.capabilities.rf =
            true;
    state_.capabilities.ports = 2;
    state_.mode = "manual";
    state_.band="20m";state_.frequencyHz=14074000;
    state_.antenna = 0;
    state_.forward = state_.reflected = 0;
}
Snapshot SimulatedTuner::snapshot(Millis now) const {
    auto s = state_;
    s.sampledAt = now;
    s.ageMs = 0;
    return s;
}
Reply SimulatedTuner::command(const Command &c, Millis now) {
    auto result = Result::Success;
    switch (c.op) {
    case Op::Antenna:
        if (c.index < 0 || c.index > 1)
            result = Result::Invalid;
        else {
            state_.antenna = c.index;
            tuned_ = false;
        }
        break;
    case Op::Mode:
        if (c.index < 0 || c.index > 2)
            result = Result::Invalid;
        else
            state_.mode = c.index == 0 ? "manual" : c.index == 1 ? "auto" : "controlled";
        break;
    case Op::Bypass:
        if (state_.mode == "bypass") state_.mode = operatingMode_;
        else { operatingMode_ = state_.mode; state_.mode = "bypass"; }
        break;
    case Op::TuneMemory:
    case Op::TuneFull:
        if (state_.mode == "bypass") state_.mode = operatingMode_;
        tuneAt_ = now;
        tuneDuration_ = c.op == Op::TuneFull ? 2800 : 1400;
        state_.busy = true;
        tuned_ = true;
        state_.swr = 1.1;
        break;
    default:
        result = Result::Unsupported;
    }
    ++state_.sequence;
    return {c.request, state_.id, result, {}};
}
void SimulatedTuner::tick(Millis now) {
    if (!elapsed(now, tickAt_, 80)) return;
    tickAt_ = now;
    if (state_.busy && elapsed(now, tuneAt_, tuneDuration_)) state_.busy = false;
    const double phase = double(now % 18000) / 1000.;
    state_.forward = state_.busy ? 12 + 4 * std::sin(phase * 9)
                                : 25 + 20 * (1 + std::sin(phase)) + 6 * std::sin(phase * 2.7);
    state_.swr = state_.busy ? 1.1 + 2.5 * (1 - double(now - tuneAt_) / tuneDuration_)
                            : tuned_ && state_.mode != "bypass" ? 1.1 + .03 * std::sin(phase)
                                                               : 1.8 + .45 * (1 + std::sin(phase / 2));
    const auto reflection = (state_.swr - 1) / (state_.swr + 1);
    state_.reflected = state_.forward * reflection * reflection;
    ++state_.sequence;
}
} // namespace usc
