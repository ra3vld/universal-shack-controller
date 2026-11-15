#include "usc/matrix.hpp"
#include <algorithm>
#include <set>
namespace usc {
std::string validate(const MatrixConfig &c) {
    if (!c.inputs || c.inputs > 16 || !c.antennas || c.antennas > 32 || !c.outputs ||
        c.outputs > 128 || c.safe.size() != c.outputs || c.breakMs < 10 || c.breakMs > 5000 ||
        c.settleMs < 10 || c.settleMs > 5000 || c.pulseMs < 5 || c.pulseMs > 1000 ||
        c.timeoutMs < c.breakMs + c.settleMs + 2 * c.pulseMs)
        return "matrix_limits";
    std::set<std::pair<unsigned, unsigned>> seen;
    for (const auto &r : c.connections)
        if (r.input >= c.inputs || r.antenna >= c.antennas || r.bits.size() != c.outputs ||
            !seen.emplace(r.input, r.antenna).second)
            return "matrix_connection";
    return {};
}
Matrix::Matrix(DeviceId id, std::string label, uint64_t epoch, MatrixConfig cfg, RelayBank &bank,
               bool simulated)
    : id_(std::move(id)), label_(std::move(label)), epoch_(epoch), config_(std::move(cfg)),
      bank_(bank), active_(config_.inputs, -1), wanted_(active_), desired_(config_.safe),
      applied_(config_.safe), radios_(config_.inputs), owners_(config_.inputs),
      bands_(config_.inputs), manual_(config_.inputs) {
    simulated_ = simulated;
    fault_ = validate(config_);
    if (!bank_.inhibit(true))
        fault_ = "inhibit_failed";
    if (!fault_.empty())
        phase_ = Phase::Fault;
}
bool Matrix::safe(Millis now) const {
    for (const auto &r : radios_)
        if (!r.safe(now, config_.requirePtt, config_.requireTci))
            return false;
    return true;
}
bool Matrix::pattern(const std::vector<int> &routes, std::vector<bool> &out) const {
    out = config_.safe;
    std::vector<int> claimed(config_.antennas, -1);
    for (unsigned i = 0; i < routes.size(); ++i) {
        if (routes[i] < 0)
            continue;
        if (unsigned(routes[i]) >= config_.antennas || claimed[routes[i]] >= 0)
            return false;
        claimed[routes[i]] = int(i);
        bool found = false;
        for (const auto &c : config_.connections)
            if (c.input == i && c.antenna == unsigned(routes[i])) {
                for (unsigned b = 0; b < out.size(); ++b)
                    if (c.bits[b] != config_.safe[b]) {
                        // Shared physical coil ownership is disallowed even for equal levels.
                        for (unsigned j = 0; j < i; ++j)
                            for (const auto &old : config_.connections)
                                if (routes[j] >= 0 && old.input == j &&
                                    old.antenna == unsigned(routes[j]) &&
                                    old.bits[b] != config_.safe[b])
                                    return false;
                        out[b] = c.bits[b];
                    }
                found = true;
                break;
            }
        if (!found)
            return false;
    }
    return true;
}
bool Matrix::coils(const std::vector<bool> &bits, bool reset) {
    std::vector<bool> physical(config_.outputs * 2, false);
    for (unsigned i = 0; i < bits.size(); ++i)
        physical[i * 2 + (reset || !bits[i] ? 1 : 0)] = true;
    return bank_.apply(physical);
}
void Matrix::fail(std::string why) {
    bank_.inhibit(true);
    inhibit_ = true;
    if (config_.latching)
        bank_.apply(std::vector<bool>(config_.outputs * 2, false));
    fault_ = std::move(why);
    phase_ = Phase::Fault;
    ++sequence_;
}
Snapshot Matrix::snapshot(Millis now) const {
    Snapshot s;
    s.id = id_;
    s.label = label_;
    s.kind = Kind::Matrix;
    s.epoch = epoch_;
    s.sequence = sequence_;
    s.connected = phase_ != Phase::Fault;
    s.busy = phase_ != Phase::Idle && phase_ != Phase::Fault;
    s.sampledAt = now;
    s.ageMs = 0;
    s.capabilities.ports = config_.antennas;
    s.capabilities.inputs = config_.inputs;
    s.simulated = simulated_;
    s.routes = active_;
    s.fault = fault_;
    s.mode = inhibit_ ? "inhibited" : "ready";
    s.evidence = phase_ == Phase::Idle
                     ? (bank_.physicalFeedback() ? Evidence::Physical : Evidence::Applied)
                     : Evidence::Unknown;
    return s;
}
Reply Matrix::command(const Command &c, Millis now) {
    Reply r{c.request, id_, Result::Invalid, {}};
    if (c.op == Op::ResetFault) {
        if (!safe(now)) {
            r.result = Result::Unsafe;
            return r;
        }
        fault_.clear();
        phase_ = Phase::Uninitialized;
        r.result = Result::Accepted;
        return r;
    }
    if (c.op != Op::Route && c.op != Op::Disconnect) {
        r.result = Result::Unsupported;
        return r;
    }
    if (phase_ != Phase::Idle) {
        r.result = Result::Busy;
        return r;
    }
    if (c.input < 0 || unsigned(c.input) >= config_.inputs ||
        (c.op != Op::Disconnect && (c.index < 0 || unsigned(c.index) >= config_.antennas)))
        return r;
    if (!owners_[c.input].empty() && owners_[c.input] != c.owner) {
        r.result = Result::Busy;
        return r;
    }
    auto routes = active_;
    routes[c.input] = c.op == Op::Disconnect ? -1 : c.index;
    for (unsigned i = 0; i < active_.size(); ++i)
        if (i != unsigned(c.input) && !owners_[i].empty()) {
            // This sequencer breaks the entire matrix. Never interrupt another locked tract.
            r.result = Result::Busy;
            return r;
        }
    if (!pattern(routes, desired_)) {
        r.result = Result::Conflict;
        return r;
    }
    if (routes == active_) {
        if (c.owner != "auto")
            manual_[c.input] = true;
        r.result = Result::Success;
        return r;
    }
    if (!safe(now)) {
        r.result = Result::Unsafe;
        return r;
    }
    if (!bank_.inhibit(true)) {
        fail("inhibit_failed");
        r.result = Result::Failed;
        return r;
    }
    if (c.owner != "auto")
        manual_[c.input] = true;
    inhibit_ = true;
    wanted_ = std::move(routes);
    started_ = at_ = now;
    phase_ = Phase::Waiting;
    ++sequence_;
    r.result = Result::Accepted;
    return r;
}
Result Matrix::progress(const Command &c, Millis) const {
    if (phase_ == Phase::Fault)
        return Result::Failed;
    if (phase_ != Phase::Idle)
        return Result::Running;
    if (c.op == Op::ResetFault)
        return Result::Success;
    return c.input >= 0 && unsigned(c.input) < active_.size() &&
                   active_[c.input] == (c.op == Op::Disconnect ? -1 : c.index)
               ? Result::Success
               : Result::Cancelled;
}
void Matrix::tick(Millis now) {
    if (phase_ == Phase::Fault || phase_ == Phase::Idle)
        return;
    if (phase_ == Phase::Uninitialized) {
        if (!safe(now))
            return;
        wanted_.assign(config_.inputs, -1);
        desired_ = config_.safe;
        started_ = at_ = now;
        phase_ = Phase::Waiting;
    }
    if (elapsed(now, started_, config_.timeoutMs)) {
        fail("switch_timeout");
        return;
    }
    if (!safe(now)) {
        if (phase_ != Phase::Waiting)
            fail("tx_or_stale_during_switch");
        return;
    }
    switch (phase_) {
    case Phase::Waiting:
        if (config_.latching) {
            if (!coils(config_.safe, false)) {
                fail("reset_write_failed");
                return;
            }
            phase_ = Phase::ResetPulse;
        } else {
            if (!bank_.apply(config_.safe)) {
                fail("break_failed");
                return;
            }
            phase_ = Phase::Break;
        }
        at_ = now;
        break;
    case Phase::ResetPulse:
        if (elapsed(now, at_, config_.pulseMs)) {
            if (!bank_.apply(std::vector<bool>(config_.outputs * 2, false))) {
                fail("pulse_off_failed");
                return;
            }
            at_ = now;
            phase_ = Phase::Break;
        }
        break;
    case Phase::Break:
        if (elapsed(now, at_, config_.breakMs)) {
            if (config_.latching) {
                if (!coils(desired_, false)) {
                    fail("set_write_failed");
                    return;
                }
                phase_ = Phase::SetPulse;
            } else {
                if (!bank_.apply(desired_)) {
                    fail("make_failed");
                    return;
                }
                phase_ = Phase::Settle;
            }
            at_ = now;
        }
        break;
    case Phase::SetPulse:
        if (elapsed(now, at_, config_.pulseMs)) {
            if (!bank_.apply(std::vector<bool>(config_.outputs * 2, false))) {
                fail("pulse_off_failed");
                return;
            }
            at_ = now;
            phase_ = Phase::Settle;
        }
        break;
    case Phase::Settle:
        if (elapsed(now, at_, config_.settleMs)) {
            if (!bank_.feedback(desired_)) {
                fail("feedback_mismatch");
                return;
            }
            active_ = wanted_;
            applied_ = desired_;
            bool any = std::any_of(active_.begin(), active_.end(), [](int r) { return r >= 0; });
            std::vector<bool> allowed;
            for (int route : active_)
                allowed.push_back(route >= 0);
            if (!bank_.permit(allowed)) {
                fail("inhibit_failed");
                return;
            }
            inhibit_ = !any;
            phase_ = Phase::Idle;
            ++sequence_;
        }
        break;
    default:
        break;
    }
}
void Matrix::shutdown(Millis) {
    bank_.inhibit(true);
    inhibit_ = true;
    if (config_.latching)
        bank_.apply(std::vector<bool>(config_.outputs * 2, false));
    phase_ = Phase::Uninitialized;
}
Result Matrix::automatic(unsigned input, int antenna, uint64_t band, Millis now) {
    if (input >= config_.inputs)
        return Result::Invalid;
    if (bands_[input] != band) {
        bands_[input] = band;
        manual_[input] = false;
    }
    if (manual_[input])
        return Result::Cancelled;
    Command c;
    c.device = id_;
    c.owner = "auto";
    c.request = "band";
    c.input = input;
    c.index = antenna;
    c.op = antenna < 0 ? Op::Disconnect : Op::Route;
    return command(c, now).result;
}

} // namespace usc
