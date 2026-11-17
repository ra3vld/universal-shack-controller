#include "usc/remote.hpp"
#include "mqtt_protocol.h"
namespace usc {
RemoteDevice::RemoteDevice(DeviceId id, std::string label, Kind kind, std::string peer,
                           std::string remote, SendPacket send)
    : peer_(std::move(peer)), remoteId_(std::move(remote)), send_(std::move(send)) {
    state_.id = std::move(id);
    state_.label = std::move(label);
    state_.kind = kind;
}
bool RemoteDevice::ingest(JsonVariantConst d, Millis remoteTime, Millis received) {
    uint64_t epoch = 0;
    if (std::string_view(d["id"] | "") != remoteId_ ||
        std::string_view(d["kind"] | "") != name(state_.kind) || !decodeEpoch(d["epoch"], epoch) ||
        !d["sequence"].is<uint32_t>())
        return false;
    uint32_t seq = d["sequence"];
    if (valid_ && epoch == state_.epoch &&
        (int32_t(seq - state_.sequence) < 0 || int32_t(remoteTime - remoteTime_) <= 0))
        return false;
    if (epoch != state_.epoch) {
        replies_.clear();
        submitted_.clear();
    }
    state_.epoch = epoch;
    state_.sequence = seq;
    state_.connected = d["connected"] | false;
    state_.busy = d["busy"] | false;
    state_.txKnown=d["txKnown"]|false;state_.txActive=d["txActive"]|false;
    state_.frequencyHz=d["frequencyHz"]|uint64_t(0);state_.band=d["band"]|"";
    state_.simulated = d["simulated"] | false;
    state_.ageMs = d["ageMs"] | UINT32_MAX;
    auto value = [&](const char *key) { return d[key].is<double>() ? d[key].as<double>() : NAN; };
    state_.speedAz = value("speedAz");
    state_.speedEl = value("speedEl");
    state_.az = value("az");
    state_.el = value("el");
    state_.pendingAz = d["pendingAz"] | false;
    state_.pendingEl = d["pendingEl"] | false;
    state_.targetAz = value("targetAz");
    state_.targetEl = value("targetEl");
    state_.forward = value("forward");
    state_.reflected = value("reflected");
    state_.swr = value("swr");
    state_.mode = d["mode"] | "unknown";
    state_.fault = d["fault"] | "";
    state_.antenna = d["antenna"] | -1;
    state_.minimumAz = d["minimumAz"] | 0.;
    state_.maximumAz = d["maximumAz"] | 450.;
    state_.minimumEl = d["minimumEl"] | 0.;
    state_.maximumEl = d["maximumEl"] | 180.;
    auto c = d["capabilities"];
    state_.capabilities = {c["az"] | false,         c["el"] | false,         c["speed"] | false,
                           c["memoryTune"] | false, c["fullTune"] | false,   c["bypass"] | false,
                           c["auto"] | false,       c["controlled"] | false, c["rf"] | false,
                           c["ports"] | 0u,         c["inputs"] | 0u};
    state_.routes.clear();
    for (auto r : d["routes"].as<JsonArrayConst>())
        state_.routes.push_back(r.as<int>());
    state_.evidence = Evidence::Acknowledged;
    received_ = received;
    remoteTime_ = remoteTime;
    valid_ = true;
    return true;
}
Snapshot RemoteDevice::snapshot(Millis now) const {
    auto s = state_;
    uint64_t age = uint64_t(s.ageMs) + (now - received_);
    s.ageMs = age > UINT32_MAX ? UINT32_MAX : age;
    s.sampledAt = received_;
    s.connected = s.connected && valid_ && s.ageMs < 1500;
    if (!s.connected)
        s.fault = "remote_stale";
    return s;
}
Reply RemoteDevice::command(const Command &c, Millis now) {
    Reply r{c.request, state_.id, Result::Unavailable, {}};
    if (!snapshot(now).connected)
        return r;
    if (replies_.size() >= 32) {
        std::erase_if(replies_, [](const auto &p) {
            return p.second != Result::Accepted && p.second != Result::Running;
        });
        if (replies_.size() >= 32 && c.op != Op::Stop && c.op != Op::Release) {
            r.result = Result::Busy;
            return r;
        }
    }
    JsonDocument d;
    d["v"] = 1;
    d["type"] = "command";
    auto command = d["command"].to<JsonObject>();
    command["device"] = remoteId_;
    command["request"] = c.request;
    command["owner"] = c.owner;
    command["label"] = c.label;
    command["epoch"] = std::to_string(state_.epoch);
    command["expires"] = remoteTime_ + uint32_t(now - received_) + uint32_t(c.expires - now);
    command["op"] = name(c.op);
    command["a"] = c.a;
    command["b"] = c.b;
    command["index"] = c.index;
    command["input"] = c.input;
    command["gesture"] = c.gesture;
    command["serial"] = c.serial;
    command["leaseMs"] = c.leaseMs;
    command["absoluteSpeed"] = c.absoluteSpeed;
    command["external"] = c.external;
    std::string bytes;
    serializeJson(d, bytes);
    r.result = send_(peer_, bytes) ? Result::Accepted : Result::Unavailable;
    if (r.result == Result::Accepted && c.op != Op::Jog && c.op != Op::Release) {
        replies_[c.request] = r.result;
        submitted_[c.request] = now;
    }
    return r;
}
bool RemoteDevice::acknowledge(JsonVariantConst d) {
    if (std::string_view(d["device"] | "") != remoteId_)
        return false;
    auto found = replies_.find(d["request"] | "");
    if (found == replies_.end())
        return false;
    for (auto value :
         {Result::Accepted, Result::Running, Result::Success, Result::Invalid, Result::Unavailable,
          Result::Busy, Result::Expired, Result::ContextChanged, Result::Conflict, Result::Unsafe,
          Result::Failed, Result::Unknown, Result::Unsupported, Result::Cancelled})
        if (std::string_view(d["result"] | "") == name(value)) {
            found->second = value;
            return true;
        }
    return false;
}
Result RemoteDevice::progress(const Command &c, Millis) const {
    auto it = replies_.find(c.request);
    return it == replies_.end() ? Result::Unknown : it->second;
}
void RemoteDevice::tick(Millis now) {
    std::erase_if(submitted_, [&](const auto &entry) {
        if (!elapsed(now, entry.second, 30000))
            return false;
        auto it = replies_.find(entry.first);
        if (it != replies_.end() &&
            (it->second == Result::Accepted || it->second == Result::Running))
            it->second = Result::Unknown;
        return true;
    });
    if (!elapsed(now, queried_, 500))
        return;
    queried_ = now;
    send_(peer_, "{\"v\":1,\"type\":\"query\"}");
    for (const auto &[request, result] : replies_)
        if (result == Result::Accepted || result == Result::Running) {
            JsonDocument d;
            d["v"] = 1;
            d["type"] = "operation";
            d["device"] = remoteId_;
            d["request"] = request;
            std::string bytes;
            serializeJson(d, bytes);
            send_(peer_, bytes);
            break;
        }
}
void RemoteDevice::shutdown(Millis now) {
    if (state_.kind != Kind::Rotator)
        return;
    Command c;
    c.device = state_.id;
    c.request = "shutdown-" + std::to_string(now);
    c.epoch = state_.epoch;
    c.expires = now + 500;
    c.op = Op::Stop;
    command(c, now);
}
HudRotator::HudRotator(DeviceId id, std::string label, uint64_t boot, uint64_t local,
                       uint64_t remote, forkrot::HudEndpoint endpoint,
                       std::function<bool(const uint8_t *, size_t)> send)
    : rotor_(std::move(id), label, boot, false), hud_(rotor_.core(), rotor_.protocol()),
      endpoint_(endpoint), send_(std::move(send)) {
    hud_.config.role = forkrot::DeviceRole::Hud;
    hud_.begin(local, boot);
    hud_.setTransport(this);
    hud_.add(remote, endpoint, label.c_str());
    hud_.select(remote);
}
bool HudRotator::sendHud(const forkrot::HudEndpoint &endpoint, const uint8_t *data, size_t size) {
    return endpoint == endpoint_ && send_(data, size);
}
void HudRotator::receive(const uint8_t *data, size_t size, Millis now) {
    hud_.receive(endpoint_, data, size, now);
}
Snapshot HudRotator::snapshot(Millis now) const {
    auto s = rotor_.snapshot(now);
    if (auto *peer = hud_.active())
        s.epoch ^= peer->boot;
    s.connected = hud_.available();
    s.ageMs = hud_.freshnessAge();
    s.evidence = Evidence::Acknowledged;
    return s;
}
Reply HudRotator::command(const Command &c, Millis now) {
    return rotor_.command(c, now);
}
void HudRotator::tick(Millis now) {
    hud_.service(now);
    rotor_.tick(now);
}
void HudRotator::shutdown(Millis now) {
    rotor_.shutdown(now);
}
LegacyLdg::LegacyLdg(DeviceId id, std::string label, uint64_t epoch, std::string peer,
                     SendPacket send)
    : peer_(std::move(peer)), send_(std::move(send)) {
    state_.id = std::move(id);
    state_.label = std::move(label);
    state_.epoch = epoch;
    state_.kind = Kind::Tuner;
    state_.capabilities.memoryTune = state_.capabilities.fullTune = state_.capabilities.bypass =
        state_.capabilities.autoMode = state_.capabilities.controlledMode = state_.capabilities.rf =
            true;
    state_.capabilities.ports = 2;
}
bool LegacyLdg::ingest(JsonVariantConst d, Millis now) {
    if (std::string_view(d["source"] | "") != "local")
        return false;
    auto tuner = ldg::readWebState(d);
    state_.band=ldg::bandName(ldg::lastKnownBand(tuner));
    state_.frequencyHz=tuner.radio.frequencyValid?tuner.radio.txFrequencyHz:0;
    state_.txKnown=tuner.radio.connection==ldg::RadioConnection::Ready && tuner.radio.rxKnown && tuner.radio.tuneKnown && tuner.radio.ageMs<=ldg::RadioState::LivenessMs;
    state_.txActive=tuner.radio.transmitting || tuner.radio.tuning;
    state_.forward = tuner.meter.forward_power_watts;
    state_.reflected = tuner.meter.reflected_power_watts;
    state_.swr = tuner.meter.swr;
    state_.mode = d["mode"].is<const char *>() ? d["mode"].as<std::string>()
                                               : ldg::modeName(ldg::operatingMode(tuner));
    if(tuner.tuningManaged||std::string_view(d["mode"]|"")=="controlled")bypassExitMode_="controlled";
    else if(std::string_view(d["tuning_mode"]|"")=="native"||(tuner.mode!=MODE_BYPASS&&std::string_view(d["mode"]|"")!="bypass"))bypassExitMode_="auto";
    if(tuner.mode==MODE_BYPASS||std::string_view(d["tuner_mode"]|"")=="bypass")state_.mode="bypass";
    if (d["antenna"].is<const char *>()) {
        std::string_view a = d["antenna"] | "";
        state_.antenna = a == "A" ? 0 : a == "B" ? 1 : -1;
    } else
        state_.antenna = tuner.antenna == ANT_UNKNOWN ? -1 : int(tuner.antenna) - 1;
    state_.ageMs = d["meter_age_ms"] | UINT32_MAX;
    state_.connected = (d["connected"] | true) && state_.ageMs < 1500;
    state_.evidence = Evidence::Acknowledged;
    received_ = now;
    valid_ = true;
    ++state_.sequence;
    return true;
}
Snapshot LegacyLdg::snapshot(Millis now) const {
    auto s = state_;
    s.ageMs =
        uint32_t(std::min(uint64_t(UINT32_MAX), uint64_t(s.ageMs) + uint32_t(now - received_)));
    s.connected = s.connected && valid_ && s.ageMs < 1500;
    return s;
}
Reply LegacyLdg::command(const Command &c, Millis now) {
    if (!snapshot(now).connected)
        return {c.request, state_.id, Result::Unavailable, {}};
    std::string operation;
    switch (c.op) {
    case Op::TuneMemory:
        operation = "memory_tune";
        break;
    case Op::TuneFull:
        operation = "full_tune";
        break;
    case Op::Bypass:
        operation = state_.mode=="bypass"?bypassExitMode_:"bypass";
        break;
    case Op::Antenna:
        if (c.index == 0 || c.index == 1)
            operation = c.index == 0 ? "antenna_1" : "antenna_2";
        break;
    case Op::Mode:
        if (c.index >= 0 && c.index <= 2)
            operation = c.index == 0 ? "manual" : c.index == 1 ? "auto" : "controlled";
        break;
    default:
        break;
    }
    if (operation.empty())
        return {c.request, state_.id, Result::Unsupported, {}};
    JsonDocument d;
    d["type"] = "ldg_command";
    d["operation"] = operation;
    d["expires"] = c.expires;
    d["request"] = c.request;
    std::string bytes;
    serializeJson(d, bytes);
    return {c.request, state_.id, send_(peer_, bytes) ? Result::Accepted : Result::Unavailable,
            "legacy_transport_no_completion_ack"};
}
void LegacyLdg::tick(Millis now) {
    if (elapsed(now, queried_, 500)) {
        queried_ = now;
        send_(peer_, "{\"type\":\"ldg_query\"}");
    }
}

} // namespace usc
