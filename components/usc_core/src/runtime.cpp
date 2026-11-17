#include "usc/runtime.hpp"
namespace usc {
bool Runtime::add(std::unique_ptr<Device> d) {
    if (!d || devices_.size() >= 32 || find(d->snapshot(0).id))
        return false;
    devices_.push_back(std::move(d));
    return true;
}
Device *Runtime::find(std::string_view id) const {
    for (const auto &d : devices_)
        if (d->snapshot(0).id == id)
            return d.get();
    return nullptr;
}
std::vector<Snapshot> Runtime::snapshots(Millis now) const {
    std::vector<Snapshot> out;
    for (const auto &d : devices_)
        out.push_back(d->snapshot(now));
    return out;
}
bool Runtime::readyForUpdate(Millis now) const {
    for (const auto &device : devices_)
        if (!device->readyForUpdate(now)) return false;
    return true;
}
Reply Runtime::submit(const Command &c, Millis now) {
    Reply r{c.request, c.device, Result::Invalid, {}};
    if (c.request.empty() || c.request.size() > 64 || !std::isfinite(c.a) || !std::isfinite(c.b))
        return r;
    std::erase_if(recent_, [now](const Entry &e) {
        return elapsed(now, e.finished,
                       (e.command.op == Op::Jog || e.command.op == Op::Release) ? 2000 : 60000);
    });
    for (const auto &old : recent_)
        if (old.command.request == c.request && old.command.device == c.device) {
            if (old.command == c)
                return old.reply;
            r.result = Result::Conflict;
            return r;
        }
    auto *device = find(c.device);
    if (!device) {
        r.result = Result::Unavailable;
        return r;
    }
    const auto state = device->snapshot(now);
    if (c.epoch != state.epoch) {
        r.result = Result::ContextChanged;
        return r;
    }
    if (int32_t(c.expires - now) <= 0 || int32_t(c.expires - now) > 2000) {
        r.result = Result::Expired;
        return r;
    }
    if ((c.op == Op::Jog || c.op == Op::Release) && (!c.serial || c.owner.empty()))
        return r;
    if (c.op == Op::Jog &&
        (uint32_t(c.expires - now) > c.leaseMs || c.leaseMs < 50 || c.leaseMs > 1000)) {
        r.result = Result::Expired;
        return r;
    }
    if (recent_.size() >= 256 && c.op != Op::Stop && c.op != Op::Release) {
        r.result = Result::Busy;
        return r;
    }
    auto effective = c;
    if (c.op == Op::Jog)
        effective.leaseMs = uint16_t(std::min(uint32_t(c.leaseMs), uint32_t(c.expires - now)));
    r = device->command(effective, now);
    if (c.op == Op::Jog &&
        (r.result == Result::Success || r.result == Result::Accepted ||
         r.result == Result::Running) &&
        jogOwners_[c.device] != c.owner) {
        jogOwners_[c.device] = c.owner;
        ++controls_[c.device];
    }
    if (c.op != Op::Jog && c.op != Op::Release &&
        (r.result == Result::Success || r.result == Result::Accepted ||
         r.result == Result::Running))
        ++controls_[c.device];
    if (recent_.size() < 256)
        recent_.push_back({c, r, now});
    return r;
}
Reply Runtime::operation(std::string_view device, std::string_view request) const {
    for (const auto &e : recent_)
        if (e.command.device == device && e.command.request == request)
            return e.reply;
    return {std::string(request), std::string(device), Result::Unknown, "operation_not_retained"};
}
void Runtime::amendOperation(const Command &command,Result result,std::string_view detail) {
    for(auto &entry:recent_)if(entry.command==command){entry.reply.result=result;entry.reply.detail=detail;return;}
}
void Runtime::tick(Millis now) {
    for (auto &d : devices_)
        d->tick(now);
    for (auto &e : recent_)
        if (e.reply.result == Result::Accepted || e.reply.result == Result::Running) {
            auto *d = find(e.command.device);
            if (!d || d->snapshot(now).epoch != e.command.epoch) {
                e.reply.result = Result::ContextChanged;
                continue;
            }
            auto result = d->progress(e.command, now);
            if (result != Result::Unknown)
                e.reply.result = result;
            else if (elapsed(now, e.finished, 30000)) {
                e.reply.result = Result::Unknown;
                e.reply.detail = "completion_not_confirmed";
            }
        }
}
void Runtime::shutdown(Millis now) {
    for (auto &d : devices_)
        d->shutdown(now);
}
} // namespace usc
