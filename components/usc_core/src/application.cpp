#include "usc/application.hpp"
namespace usc {
namespace {
std::string json(const JsonDocument &d) {
    std::string out;
    serializeJson(d, out);
    return out;
}
HttpResponse error(int status, std::string_view reason) {
    JsonDocument d;
    d["error"] = reason;
    return {status, json(d)};
}
int status(Result r) {
    switch (r) {
    case Result::Success:
        return 200;
    case Result::Accepted:
    case Result::Running:
        return 202;
    case Result::Conflict:
    case Result::ContextChanged:
        return 409;
    case Result::Busy:
        return 429;
    case Result::Unavailable:
        return 503;
    case Result::Unsafe:
        return 423;
    default:
        return 400;
    }
}
} // namespace
bool Application::install(Millis now, std::string &error) {
    if (beforeChange_)
        beforeChange_(now);
    runtime_.clear(now);
    factory_.reset();
    if (!factory_.prepare(config(), error)) {
        factory_.reset();
        return false;
    }
    ++generation_;
    for (auto d : config().devices.as<JsonArrayConst>()) {
        auto device = factory_.create(d, boot_ + generation_, error);
        if (device && device->localRotator() && !d["settings"].isNull()) {
            forkrot::Form form;
            for (JsonPairConst value : d["settings"].as<JsonObjectConst>())
                form[value.key().c_str()] = value.value().as<std::string>();
            if (device->localRotator()->api("/api/settings", form, now).status != 200) {
                error = "rotator_settings";
                device.reset();
            }
        }
        if (!device || !runtime_.add(std::move(device))) {
            runtime_.clear(now);
            factory_.reset();
            return false;
        }
    }
    return true;
}
bool Application::restartRequired() const {
    return !factory_.liveReconfigure(config()) &&
           (config().devices != bootDevices_ || config().hardware != bootHardware_ ||
            config().network != bootNetwork_ || config().controls != bootControls_);
}
bool Application::restore(Millis now, std::string &error) {
    if (factory_.liveReconfigure(config()))
        return install(now, error);
    // Board resources and network-owned UARTs stay bound to the boot configuration.
    if (beforeChange_)
        beforeChange_(now);
    return true;
}
bool Application::begin(Millis now, std::string &error) {
    if (!store_.load(error))
        return false;
    bootDevices_.set(config().devices);
    bootHardware_.set(config().hardware);
    bootNetwork_.set(config().network);
    bootControls_.set(config().controls);
    error = factory_.validate(config());
    if (!error.empty())
        return false;
    return install(now, error);
}
bool Application::saveSetup(Configuration next, uint32_t expectedRevision, Millis now,
                            std::string &error) {
    if (store_.trial() || config().revision != expectedRevision) {
        error = "config_conflict";
        return false;
    }
    error = validateConfiguration(next);
    if (error.empty())
        error = factory_.validate(next);
    if (!error.empty())
        return false;
    if (beforeChange_)
        beforeChange_(now);
    if (store_.stage(std::move(next), expectedRevision, error) != Result::Success)
        return false;
    const bool live = factory_.liveReconfigure(config());
    if (live && !install(now, error)) {
        std::string recovery;
        if (store_.rollback(recovery) != Result::Success || !install(now, recovery)) fault_ = recovery;
        return false;
    }
    if (store_.confirm(config().revision, error) != Result::Success) {
        std::string recovery;
        if (store_.rollback(recovery) != Result::Success || (live && !install(now, recovery)))
            fault_ = recovery;
        return false;
    }
    restartRequested_ = restartRequired();
    return true;
}
bool Application::saveLanguage(std::string_view language, uint32_t expectedRevision,
                               std::string &error) {
    error.clear();
    if (store_.trial() || config().revision != expectedRevision) {
        error = "config_conflict";
        return false;
    }
    if (language != "ru" && language != "en") {
        error = "setup_language";
        return false;
    }
    if (language == (config().setup["language"] | "ru"))
        return true;
    auto next = config();
    next.setup["language"] = language;
    if (store_.stage(std::move(next), expectedRevision, error) != Result::Success)
        return false;
    if (store_.confirm(config().revision, error) != Result::Success) {
        std::string recovery;
        if (store_.rollback(recovery) != Result::Success)
            fault_ = recovery;
        return false;
    }
    // Presentation metadata does not reinitialize devices or change their epochs.
    return true;
}
bool Application::saveWifi(const WifiSettings &settings, uint32_t expectedRevision, Millis now,
                           std::string &error) {
    if (store_.trial() || config().revision != expectedRevision) {
        error = "config_conflict";
        return false;
    }
    error = validateWifi(settings);
    if (!error.empty())
        return false;
    auto next = config();
    encodeWifi(next.network.as<JsonVariant>(), settings);
    error = factory_.validate(next);
    if (!error.empty())
        return false;
    if (beforeChange_)
        beforeChange_(now);
    auto result = store_.stage(std::move(next), expectedRevision, error);
    if (result != Result::Success)
        return false;
    if (store_.confirm(config().revision, error) != Result::Success) {
        std::string ignored;
        store_.rollback(ignored);
        return false;
    }
    // Only station Wi-Fi has already changed live; other boot bindings stay pending.
    encodeWifi(bootNetwork_.as<JsonVariant>(), settings);
    factory_.wifiApplied(settings);
    return true;
}
void Application::tick(Millis now) {
    factory_.tick(runtime_, now);
    runtime_.tick(now);
    if (store_.trial() && elapsed(now, trialAt_, 180000)) {
        std::string error;
        auto result = store_.rollback(error);
        if (result != Result::Success) {
            runtime_.shutdown(now);
            fault_ = error;
        } else if (!restore(now, error))
            fault_ = error;
    }
}
std::string Application::state(Millis now) const {
    JsonDocument d;
    d["v"] = 1;
    d["now"] = now;
    d["boot"] = std::to_string(boot_);
    d["restartRequired"] = restartRequired();
    d["revision"] = config().revision;
    d["trial"] = store_.trial();
    d["fault"] = fault_;
    auto devices = d["devices"].to<JsonArray>();
    for (const auto &s : runtime_.snapshots(now))
        encodeSnapshot(devices.add<JsonObject>(), s);
    return json(d);
}
HttpResponse Application::request(std::string_view method, std::string_view path,
                                  std::string_view body, Millis now) {
    if (method == "GET" && path == "/api/v1/state")
        return {200, state(now)};
    if (method == "GET" && path == "/api/v1/config")
        return {200, encodeConfig(config(), false)};
    if (method == "GET" && path == "/api/v1/catalog") {
        JsonDocument d;
        auto a = d.to<JsonArray>();
        for (const auto &s : widgetCatalog()) {
            auto v = a.add<JsonObject>();
            v["type"] = s.type;
            v["name"] = s.title;
            v["kind"] = name(s.kind);
            v["cols"] = s.minCols;
            v["rows"] = s.minRows;
            v["width"] = s.logicalWidth;
            v["height"] = s.logicalHeight;
            v["swipe"] = s.swipeControl;
        }
        return {200, json(d)};
    }
    if (method != "POST")
        return error(404, "not_found");
    if (body.size() > 128 * 1024)
        return error(413, "body_too_large");
    JsonDocument d;
    if (deserializeJson(d, body.data(), body.size()))
        return error(400, "invalid_json");
    if (path == "/api/v1/operation") {
        auto r = runtime_.operation(d["device"] | "", d["request"] | "");
        JsonDocument out;
        out["device"] = r.device;
        out["request"] = r.request;
        out["result"] = name(r.result);
        out["detail"] = r.detail;
        return {200, json(out)};
    }
    if (path == "/api/v1/command") {
        Command c;
        std::string why;
        if (!decodeCommand(d.as<JsonVariantConst>(), c, why))
            return error(400, why);
        c.owner = "api:" + c.owner;
        auto r = runtime_.submit(c, now);
        JsonDocument out;
        out["request"] = r.request;
        out["device"] = r.device;
        out["result"] = name(r.result);
        out["detail"] = r.detail;
        return {status(r.result), json(out)};
    }
    if (path == "/api/v1/config/preview-remove-device") {
        if (!d["expectedRevision"].is<uint32_t>())
            return error(400, "expected_revision_required");
        if (d["expectedRevision"].as<uint32_t>() != config().revision)
            return error(409, "config_conflict");
        Configuration next = config();
        std::string why, bytes;
        if (!d["config"].isNull()) {
            serializeJson(d["config"], bytes);
            if (!decodeConfig(bytes, next, why)) return error(400, why);
        }
        if (!removeDevice(next, d["device"] | "", why))
            return error(why == "device_not_found" ? 404 : 400, why);
        return {200, encodeConfig(next, false)};
    }
    if (path == "/api/v1/config/stage") {
        if (!d["expectedRevision"].is<uint32_t>())
            return error(400, "expected_revision_required");
        Configuration next;
        std::string why, bytes;
        serializeJson(d["config"], bytes);
        if (!decodeConfig(bytes, next, why))
            return error(400, why);
        // Omitted secrets preserve existing values; an explicit empty string clears one.
        for (const char *key :
             {"wifiPassword", "mqttPassword", "password", "peerKey", "apPassword"})
            if (next.network[key].isNull() && !config().network[key].isNull())
                next.network[key].set(config().network[key]);
        for (auto peer : next.network["peers"].as<JsonArray>())
            for (auto old : config().network["peers"].as<JsonArrayConst>())
                if (std::string_view(peer["id"] | "") == std::string_view(old["id"] | ""))
                    for (const char *key : {"password", "key"})
                        if (peer[key].isNull() && !old[key].isNull())
                            peer[key].set(old[key]);
        why = factory_.validate(next);
        if (!why.empty())
            return error(400, why);
        bool devicesChanged = next.devices != config().devices || next.hardware != config().hardware ||
                              next.controls != config().controls;
        if (beforeChange_)
            beforeChange_(now);
        auto result = store_.stage(std::move(next), d["expectedRevision"], why);
        if (result != Result::Success)
            return error(status(result), why.empty() ? name(result) : why);
        trialAt_ = now;
        if (devicesChanged && factory_.liveReconfigure(config()) && !install(now, why)) {
            fault_ = why;
            std::string recovery;
            store_.rollback(recovery);
            install(now, recovery);
            return error(503, why);
        }
        return {200, state(now)};
    }
    if (path == "/api/v1/config/confirm") {
        if (!d["revision"].is<uint32_t>())
            return error(400, "revision_required");
        std::string why;
        auto r = store_.confirm(d["revision"], why);
        if (r != Result::Success)
            return error(status(r), why.empty() ? name(r) : why);
        return {200, state(now)};
    }
    if (path == "/api/v1/config/rollback") {
        std::string why;
        auto r = store_.rollback(why);
        if (r != Result::Success || !restore(now, why))
            return error(503, why);
        return {200, state(now)};
    }
    // Per-device compatibility API retains motion/PID/preset/calibration settings.
    constexpr std::string_view prefix = "/api/v1/rotator/";
    if (path.starts_with(prefix)) {
        auto rest = path.substr(prefix.size());
        auto slash = rest.find('/');
        if (slash == rest.npos)
            return error(404, "not_found");
        auto *dev = runtime_.find(rest.substr(0, slash));
        if (!dev || dev->snapshot(now).kind != Kind::Rotator)
            return error(404, "device_not_found");
        // Only local rotators expose the native configuration API.
        Rotator *rotor = dev->localRotator();
        if (!rotor)
            return error(400, "remote_configuration_unavailable");
        uint64_t epoch = 0;
        if (!decodeEpoch(d["epoch"], epoch) || epoch != rotor->snapshot(now).epoch)
            return error(409, "context_changed");
        forkrot::Form form;
        for (JsonPairConst p : d["form"].as<JsonObjectConst>())
            form[p.key().c_str()] = p.value().as<std::string>();
        auto context = [&] {
            auto &core = rotor->core();
            return std::array<uint64_t, 5>{core.stopEpoch, core.rangeRevision, core.motionEpoch[0],
                                           core.motionEpoch[1], uint64_t(core.mode)};
        };
        auto before = context();
        auto response = rotor->api("/api/" + std::string(rest.substr(slash + 1)), form, now);
        if (context() != before)
            runtime_.invalidateControl(rest.substr(0, slash));
        return {response.status, response.body};
    }
    return error(404, "not_found");
}
std::string SimulationFactory::validate(const Configuration &c) const {
    for (auto d : c.devices.as<JsonArrayConst>())
        if (std::string_view(d["driver"] | "") != "simulation")
            return "desktop_requires_simulation_driver";
    return {};
}
std::unique_ptr<Device> SimulationFactory::create(JsonVariantConst d, uint64_t epoch,
                                                  std::string &error) {
    std::string id = d["id"] | "", label = d["label"] | id, kind = d["kind"] | "";
    if (kind == "rotator")
        return std::make_unique<Rotator>(id, label, epoch, true);
    if (kind == "tuner")
        return std::make_unique<SimulatedTuner>(id, label, epoch);
    if (kind == "matrix") {
        auto bank = std::make_unique<Bank>();
        auto cfg = decodeMatrix(d["matrix"]);
        bank->permits.assign(cfg.inputs, false);
        auto device = std::make_unique<Matrix>(id, label, epoch, std::move(cfg), *bank, true);
        banks_.push_back(std::move(bank));
        return device;
    }
    error = "device_kind";
    return {};
}
void SimulationFactory::tick(Runtime &runtime, Millis now) {
    for (const auto &s : runtime.snapshots(now))
        if (s.kind == Kind::Matrix) {
            auto *m = static_cast<Matrix *>(runtime.find(s.id));
            for (unsigned i = 0; i < s.capabilities.inputs; ++i)
                m->radio(i, {true, false, true, false, false, true, 0, now, now, now});
        }
}
Configuration demoConfiguration() {
    Configuration c;
    c.hardware.to<JsonObject>();
    c.network.to<JsonObject>();
    auto devices = c.devices.to<JsonArray>();
    for (auto [id, kind, label] :
         {std::tuple{"rotor", "rotator", "G5500"}, {"tuner", "tuner", "LDG"}}) {
        auto d = devices.add<JsonObject>();
        d["id"] = id;
        d["kind"] = kind;
        d["label"] = label;
        d["driver"] = "simulation";
    }
    auto &p = c.layout.pages[0];
    p.cols = 10;
    p.rows = 6;
    p.widgets = {
        {"rotor-main", "rotator.full", "rotor", 0, 0, 3, 3, ScaleMode::Fit, "", Op::Stop, 0},
        {"tuner-small", "tuner.compact", "tuner", 3, 0, 2, 1, ScaleMode::Fit, "", Op::Stop, 0},
        {"power", "value", "tuner", 3, 1, 1, 1, ScaleMode::Fit, "forward", Op::Stop, 0},
        {"swr", "value", "tuner", 4, 1, 1, 1, ScaleMode::Fit, "swr", Op::Stop, 0},
        {"tune", "button", "tuner", 3, 2, 1, 1, ScaleMode::Fit, "Memory tune", Op::TuneMemory, 0},
        {"stop", "button", "rotor", 4, 2, 1, 1, ScaleMode::Fit, "STOP", Op::Stop, 0},
        {"tuner-full", "tuner.full", "tuner", 5, 0, 3, 2, ScaleMode::Stretch, "", Op::Stop, 0}};
    return c;
}
} // namespace usc
