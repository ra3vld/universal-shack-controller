#include "usc/io.hpp"
namespace usc {
bool Resources::add(IoDescriptor d, std::string &error) {
    if (d.id.empty() || !d.channels || descriptors_.contains(d.id)) {
        error = "duplicate_or_invalid_io";
        return false;
    }
    if (!d.bus.empty())
        for (const auto &[id, old] : descriptors_)
            if (old.bus == d.bus && old.address == d.address) {
                error = "bus_address_conflict:" + id;
                return false;
            }
    descriptors_.emplace(d.id, std::move(d));
    return true;
}
bool Resources::claim(ResourceClaim c, std::string &error) {
    auto it = descriptors_.find(c.resource);
    if (it == descriptors_.end() || c.channel >= it->second.channels ||
        (it->second.capabilities & c.capability) != c.capability) {
        error = "unsupported_channel:" + c.resource;
        return false;
    }
    for (const auto &old : claims_)
        if (c.resource == old.resource && c.channel == old.channel) {
            error = "channel_in_use:" + old.owner;
            return false;
        }
    claims_.push_back(std::move(c));
    return true;
}
bool IoRegistry::add(std::unique_ptr<IoDriver> d) {
    if (!d || drivers_.contains(d->descriptor().id))
        return false;
    auto id = d->descriptor().id;
    drivers_[id] = std::move(d);
    return true;
}
IoDriver *IoRegistry::get(std::string_view id) const {
    auto it = drivers_.find(std::string(id));
    return it == drivers_.end() ? nullptr : it->second.get();
}
bool IoRegistry::write(const Channel &c, double v) {
    auto *d = get(c.device);
    return d && std::isfinite(v) && v >= 0 && v <= 1 && d->write(c.channel, c.inverted ? 1 - v : v);
}
bool IoRegistry::read(const Channel &c, double &v) {
    auto *d = get(c.device);
    if (!d || !d->read(c.channel, v))
        return false;
    if (c.inverted)
        v = 1 - v;
    return std::isfinite(v);
}
bool IoRegistry::flush() {
    bool ok = true;
    for (auto &[id, d] : drivers_)
        if (!d->flush())
            ok = false;
    return ok;
}
void IoRegistry::safe() {
    for (auto &[id, d] : drivers_)
        d->safe();
}
bool IoRelayBank::inhibit(bool v) {
    bool ok = true;
    for (const auto &c : inhibits_)
        if (!io_.write(c, v))
            ok = false;
    return io_.flush() && ok;
}
bool IoRelayBank::permit(const std::vector<bool> &allowed) {
    if (inhibits_.empty())
        return true;
    if (allowed.size() != inhibits_.size())
        return false;
    bool ok = true;
    for (size_t i = 0; i < allowed.size(); ++i)
        if (!io_.write(inhibits_[i], !allowed[i]))
            ok = false;
    return io_.flush() && ok;
}
bool IoRelayBank::apply(const std::vector<bool> &values) {
    if (values.size() != outputs_.size())
        return false;
    for (size_t i = 0; i < values.size(); ++i)
        if (!io_.write(outputs_[i], values[i]))
            return false;
    return io_.flush();
}
bool IoRelayBank::feedback(const std::vector<bool> &values) {
    if (feedback_.empty())
        return true;
    if (values.size() != feedback_.size())
        return false;
    for (size_t i = 0; i < values.size(); ++i) {
        double v;
        if (!io_.read(feedback_[i], v) || (v >= .5) != values[i])
            return false;
    }
    return true;
}
} // namespace usc
