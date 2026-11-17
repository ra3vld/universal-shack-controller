#pragma once
#include "config.hpp"
#include <deque>
#include <memory>
namespace usc {
class Runtime {
    std::vector<std::unique_ptr<Device>> devices_;
    struct Entry {
        Command command;
        Reply reply;
        Millis finished;
    };
    std::deque<Entry> recent_;
    std::map<std::string, uint64_t> controls_;
    std::map<std::string, std::string> jogOwners_;

  public:
    bool add(std::unique_ptr<Device>);
    Device *find(std::string_view) const;
    uint64_t controlRevision(std::string_view id) const {
        auto i = controls_.find(std::string(id));
        return i == controls_.end() ? 0 : i->second;
    }
    void invalidateControl(std::string_view id) {
        ++controls_[std::string(id)];
    }
    std::vector<Snapshot> snapshots(Millis) const;
    bool readyForUpdate(Millis) const;
    Reply submit(const Command &, Millis);
    Reply operation(std::string_view device, std::string_view request) const;
    void amendOperation(const Command &, Result, std::string_view);
    void tick(Millis);
    void shutdown(Millis);
    void clear(Millis now) {
        shutdown(now);
        devices_.clear();
        recent_.clear();
        controls_.clear();
        jogOwners_.clear();
    }
};
} // namespace usc
