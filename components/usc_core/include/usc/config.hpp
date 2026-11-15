#pragma once
#include "layout.hpp"
#include "matrix.hpp"
#include <ArduinoJson.h>
namespace usc {
struct Configuration {
    uint32_t version = 1, revision = 0;
    Layout layout;
    JsonDocument hardware;
    JsonDocument devices;
    JsonDocument network;
    JsonDocument automation;
    JsonDocument setup;
    JsonDocument controls;
};
bool decodeLayout(JsonVariantConst, Layout &, std::string &);
void encodeLayout(JsonVariant, const Layout &);
bool decodeConfig(std::string_view, Configuration &, std::string &);
std::string encodeConfig(const Configuration &, bool secrets = true);
std::string validateConfiguration(const Configuration &);
bool removeDevice(Configuration &, std::string_view id, std::string &error);
bool devicesCanApplyLive(const Configuration &active, const Configuration &next);
bool decodeEpoch(JsonVariantConst, uint64_t &);
bool decodeCommand(JsonVariantConst, Command &, std::string &);
void encodeSnapshot(JsonVariant, const Snapshot &);
Channel decodeChannel(JsonVariantConst);
MatrixConfig decodeMatrix(JsonVariantConst);
class ConfigStorage {
  public:
    virtual ~ConfigStorage() = default;
    virtual bool read(std::string_view key, std::string &) = 0;
    virtual bool write(std::string_view key, std::string_view) = 0;
    virtual bool remove(std::string_view key) = 0;
};
class ConfigStore {
    ConfigStorage &storage_;
    Configuration active_;
    bool trial_ = false;

  public:
    explicit ConfigStore(ConfigStorage &s) : storage_(s) {}
    bool load(std::string &error);
    const Configuration &active() const {
        return active_;
    }
    Result stage(Configuration, uint32_t expected, std::string &error);
    Result confirm(uint32_t revision, std::string &error);
    Result rollback(std::string &error);
    bool trial() const {
        return trial_;
    }
};
} // namespace usc
