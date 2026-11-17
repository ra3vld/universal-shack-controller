#include "usc/application.hpp"
#include "usc/settings.hpp"
#include "usc/pinout.hpp"
#include "usc/firmware.hpp"
#include "usc/setup.hpp"
#include <algorithm>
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
            // Establish the model before replaying its complete motion record.
            bool valid=true;
            if(auto model=form.find("model");model!=form.end()) {
                valid=device->localRotator()->api("/api/settings",{{"model",model->second}},now).status==200;
                form.erase(model);
            }
            if (!valid || device->localRotator()->api("/api/settings", form, now).status != 200) {
                error = "rotator_settings";
                device.reset();
            }
        }
        if (device && device->localRotator())
            for (auto preset:d["presets"].as<JsonArrayConst>()) {
                auto &core=device->localRotator()->core();
                if (core.savePreset(preset["slot"]|999u,preset["label"]|"",
                    {preset["az"]|0.f,preset["el"]|0.f,true,core.model==forkrot::Model::G5500})!=forkrot::Result::Ok) {
                    error="preset_settings";device.reset();break;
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
bool Application::saveBrightness(unsigned percent,uint32_t expectedRevision,std::string &error) {
    if(percent<5 || percent>100){error="brightness_range";return false;}
    JsonDocument settings;
    auto next=displaySettings(config());next.manual=percent;next.automatic=false;
    ldg::writeBrightnessJson(settings,next);
    settings["sensor"].set(config().setup["backlight"]["sensor"]);
    return saveDisplay(settings.as<JsonVariantConst>(),expectedRevision,error);
}
bool Application::saveDisplay(JsonVariantConst settings,uint32_t expectedRevision,std::string &error) {
    if(store_.trial() || config().revision!=expectedRevision){error="config_conflict";return false;}
    auto next=config();next.setup["backlight"].set(settings);next.setup["brightness"]=settings["manual"];
    error=validateDisplay(next);
    if(error.empty())error=factory_.validate(next);
    if(!error.empty())return false;
    if(store_.stage(std::move(next),expectedRevision,error)!=Result::Success)return false;
    if(store_.confirm(config().revision,error)!=Result::Success){std::string why;store_.rollback(why);return false;}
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
    display_.tick(config(),[this](const Channel &channel,double &value){return factory_.readInput(channel,value);},now);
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
    display_.state(d["display"].to<JsonObject>(),config());
    auto devices = d["devices"].to<JsonArray>();
    for (const auto &s : runtime_.snapshots(now))
        encodeSnapshot(devices.add<JsonObject>(), s);
    return json(d);
}
HttpResponse Application::request(std::string_view method, std::string_view path,
                                  std::string_view body, Millis now) {
    if(method=="GET" && path.starts_with("/api/v1/pinout/")) {
        const auto chip=chipPinout(path.substr(15));JsonDocument out;
        if(chip.pins.empty())return error(404,"pinout_unknown");
        out["name"]=chip.name;out["package"]=chip.package;
        for(const auto &pin:chip.pins){auto v=out["pins"].add<JsonObject>();v["number"]=pin.number;v["label"]=pin.label;v["channel"]=pin.channel;}
        return {200,json(out)};
    }
    if(method=="GET" && path=="/api/v1/inputs") {
        JsonDocument out;
        for(auto c:config().controls.as<JsonArrayConst>()) {
            auto p=out["profiles"].add<JsonObject>();p["id"]=c["id"];
            for(auto [kind,key]:{std::pair{"joystick","x"},{"joystick","y"},{"encoder","a"},{"encoder","b"},{"encoder","button"}}) {
                double value;
                if(!c[kind][key].isNull()&&factory_.readInput(decodeChannel(c[kind][key]),value)&&std::isfinite(value))p["raw"][key]=value;
            }
        }
        auto runtime=out["runtime"].to<JsonArray>();factory_.inputState(runtime);
        return {200,json(out)};
    }
    if (method == "GET" && path == "/api/v1/state")
        return {200, state(now)};
    if (method == "GET" && path == "/api/v1/config")
        return {200, encodeConfig(config(), false)};
    if (method == "GET" && path == "/api/v1/display") {
        JsonDocument d;ldg::writeBrightnessJson(d,displaySettings(config()));
        d["sensor"].set(config().setup["backlight"]["sensor"]);
        display_.state(d["state"].to<JsonObject>(),config());d["revision"]=config().revision;
        return {200,json(d)};
    }
    if (method == "GET" && path == "/api/v1/settings-catalog")
        return {200, settingsCatalog(config())};
    constexpr std::string_view rotorPrefix = "/api/v1/rotator/";
    if (method == "GET" && path.starts_with(rotorPrefix) && path.ends_with("/state")) {
        auto id = path.substr(rotorPrefix.size(), path.size() - rotorPrefix.size() - 6);
        auto *device = runtime_.find(id);
        auto *rotor = device ? device->localRotator() : nullptr;
        return rotor ? HttpResponse{200, rotor->details(now)} : error(404, "local_rotator_required");
    }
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
    if(path=="/api/v1/input-read") {
        const auto channel=decodeChannel(d["channel"]);double value;
        if(channel.device.empty()||!factory_.readInput(channel,value)||!std::isfinite(value))return error(503,"control_input_unavailable");
        JsonDocument out;out["value"]=value;out["rawAdc"]=std::lround(std::clamp(value,0.,1.)*4095);return {200,json(out)};
    }
    if(path=="/api/v1/display-settings" || path=="/api/v1/brightness") {
        if(path=="/api/v1/display-settings" && !d["expectedRevision"].is<uint32_t>())return error(400,"display_fields");
        const uint32_t revision=d["expectedRevision"]|config().revision;
        std::string why;
        bool ok;
        if(d["brightness"].is<unsigned>())ok=saveBrightness(d["brightness"],revision,why);
        else if(path=="/api/v1/display-settings")ok=saveDisplay(d.as<JsonVariantConst>(),revision,why);
        else return error(400,"display_fields");
        if(!ok)return error(why=="config_conflict"?409:400,why);
        return {200,state(now)};
    }
    if(path=="/api/v1/firmware-settings") {
        if(!d["expectedRevision"].is<uint32_t>()||d["expectedRevision"].as<uint32_t>()!=config().revision||store_.trial())return error(409,"config_conflict");
        const std::string repository=d["repository"]|"",asset=d["asset"]|"universal_shack_controller-jc4880p4.bin";
        if((!repository.empty()&&!validRepository(repository))||!validFirmwareAsset(asset))return error(400,"release_settings");
        auto next=config();next.setup["firmware"]["repository"]=repository;next.setup["firmware"]["asset"]=asset;
        std::string why;if(store_.stage(std::move(next),config().revision,why)!=Result::Success)return error(400,why);
        if(store_.confirm(config().revision,why)!=Result::Success){std::string ignored;store_.rollback(ignored);return error(400,why);}
        return {200,state(now)};
    }
    return requestPost(path,d.as<JsonVariantConst>(),now);
}
HttpResponse Application::requestPost(std::string_view path,JsonVariantConst d,Millis now) {
    // Keep the dispatcher shallow: configuration replay invokes donor APIs below it.
    if(path=="/api/v1/config/propose-device") return proposeDeviceRequest(d,now);
    if(path=="/api/v1/config/propose-inputs") return proposeInputsRequest(d,now);
    if(path=="/api/v1/config/digital") return digitalRequest(d);
    if(path=="/api/v1/device-settings") return deviceSettingsRequest(d,now);
    if(path=="/api/v1/command") return deviceCommandRequest(d,now);
    if(path.starts_with("/api/v1/rotator/")) return nativeRotatorRequest(path,d,now);
    return configurationRequest(path,d,now);
}
HttpResponse Application::proposeInputsRequest(JsonVariantConst d,Millis) {
    if(!d["expectedRevision"].is<uint32_t>()||d["expectedRevision"].as<uint32_t>()!=config().revision)return error(409,"config_conflict");
    auto proposal=proposeInputs(config(),d["target"]|"",d["buttons"]|false,d["joystick"]|false,
                                d["button"]|false,jc4880p4Profile(),d["buttonIo"]|"",d["encoder"]|false);
    std::string why=proposal.error;
    for(auto assignment:d["pins"].as<JsonArrayConst>())
        if(why.empty()&&!proposal.setPin(assignment["wire"]|999u,assignment["gpio"]|-1,jc4880p4Profile(),why))break;
    if(why.empty())why=validateConfiguration(proposal.config);
    if(why.empty())why=validateBoardConfiguration(proposal.config,jc4880p4Profile());
    if(!why.empty())return error(400,why);
    JsonDocument out;deserializeJson(out["config"],encodeConfig(proposal.config,false));out["id"]=proposal.id;
    for(unsigned i=0;i<proposal.wiring.size();++i) {
        const auto &wire=proposal.wiring[i];auto w=out["wiring"].add<JsonObject>();
        w["wire"]=i;w["label"]=wire.label;w["gpio"]=wire.gpio;w["editable"]=wire.editable;
        auto choices=w["choices"].to<JsonArray>();if(wire.gpio>=0)choices.add(wire.gpio);
        for(auto pin:freePins(jc4880p4Profile(),proposal.config,wire.role))choices.add(pin);
    }
    return {200,json(out)};
}
HttpResponse Application::configurationRequest(std::string_view path,JsonVariantConst d,Millis now) {
    if (path == "/api/v1/legacy") {
        auto *device = runtime_.find(d["device"] | "");
        auto *rotor = device ? device->protocolRotator() : nullptr;
        if (!rotor) return error(404, "rotator_required");
        if (d["reset"] | false) { rotor->protocol().resetSession(); return {200,"{}"}; }
        if (setupEditing_) return error(423, "setup_editing");
        if (!d["input"].is<const char *>() || d["input"].as<std::string>().size() > 4096)
            return error(400,"protocol_size");
        if (!d["expires"].is<uint32_t>() || int32_t(d["expires"].as<uint32_t>()-now)<=0 ||
            int32_t(d["expires"].as<uint32_t>()-now)>2000) return error(400,"protocol_expired");
        const auto input = d["input"].as<std::string>();
        const auto packet = (d["datagram"] | false) ? rotor->protocol().datagram(input,now)
                                                  : rotor->protocol().line(input,now,true);
        JsonDocument out;
        out["matched"] = packet.matched; out["reply"] = packet.reply;
        out["result"] = forkrot::Controller::resultName(packet.result);
        if (packet.matched) runtime_.invalidateControl(d["device"] | "");
        return {200,json(out)};
    }
    if (path == "/api/v1/operation") {
        auto r = runtime_.operation(d["device"] | "", d["request"] | "");
        JsonDocument out;
        out["device"] = r.device;
        out["request"] = r.request;
        out["result"] = name(r.result);
        out["detail"] = r.detail;
        return {200, json(out)};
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
    return error(404, "not_found");
}
HttpResponse Application::proposeDeviceRequest(JsonVariantConst d,Millis) {
        if (!d["expectedRevision"].is<uint32_t>() || d["expectedRevision"].as<uint32_t>() != config().revision)
            return error(409,"config_conflict");
        DeviceOptions options;
        const auto o=d["options"];
        const std::string kind=o["kind"]|"rotator",backend=o["backend"]|"simulation";
        options.kind=kind=="rotator"?Kind::Rotator:kind=="tuner"?Kind::Tuner:Kind::Matrix;
        bool backendFound=false;
        for(auto [name,value]:{std::pair{"simulation",SetupBackend::Simulation},{"yaesu",SetupBackend::Yaesu},
                              {"separate_pwm",SetupBackend::SeparatePwm},{"dir_pwm",SetupBackend::DirPwm},
                              {"bts7960",SetupBackend::Bts7960},{"ldg",SetupBackend::Ldg},{"gpio",SetupBackend::Gpio},
                              {"pcf8575",SetupBackend::Pcf8575},{"pca9685",SetupBackend::Pca9685},{"74hc595",SetupBackend::Shift595}})
            if(backend==name){options.backend=value;backendFound=true;}
        if(!backendFound || (kind!="rotator"&&kind!="tuner"&&kind!="matrix"))return error(400,"device_options");
        if(backend!="simulation" && ((kind=="rotator" && options.backend>=SetupBackend::Ldg) ||
            (kind=="tuner" && options.backend!=SetupBackend::Ldg) ||
            (kind=="matrix" && options.backend<SetupBackend::Gpio)))return error(400,"device_backend");
        options.label=o["label"]|"";options.axes=o["axes"]|2u;options.antennas=o["antennas"]|4u;
        options.address=o["address"]|0u;options.ptt=o["ptt"]|false;options.inhibit=o["inhibit"]|false;
        options.pttIo=o["pttIo"]|"";options.inhibitIo=o["inhibitIo"]|"";
        options.tci=o["tci"]|false;options.tciUri=o["tciUri"]|"";options.activeLow=o["activeLow"]|false;
        auto proposal=proposeDevice(config(),options,jc4880p4Profile());
        std::string why=proposal.error;
        for(auto assignment:d["pins"].as<JsonArrayConst>())
            if(why.empty() && !proposal.setPin(assignment["wire"]|999u,assignment["gpio"]|-1,jc4880p4Profile(),why))break;
        if(!why.empty())return error(400,why);
        if(!placeSetupWidget(proposal.config,proposal.id,options.kind))return error(400,"layout_full");
        why=validateConfiguration(proposal.config);
        if(why.empty())why=validateBoardConfiguration(proposal.config,jc4880p4Profile());
        if(!why.empty())return error(400,why);
        JsonDocument out;
        deserializeJson(out["config"],encodeConfig(proposal.config,false));out["id"]=proposal.id;
        auto wiring=out["wiring"].to<JsonArray>();
        for(unsigned i=0;i<proposal.wiring.size();++i) {
            const auto &wire=proposal.wiring[i];auto w=wiring.add<JsonObject>();
            w["wire"]=i;w["label"]=wire.label;w["gpio"]=wire.gpio;w["editable"]=wire.editable;
            w["scope"]=wire.scope;w["owner"]=wire.owner;w["field"]=wire.field;w["index"]=wire.index;
            auto choices=w["choices"].to<JsonArray>();
            if(wire.gpio>=0)choices.add(wire.gpio);
            for(auto pin:freePins(jc4880p4Profile(),proposal.config,wire.role))choices.add(pin);
        }
        return {200,json(out)};
}

HttpResponse Application::deviceSettingsRequest(JsonVariantConst d,Millis now) {
        if (!d["expectedRevision"].is<uint32_t>()) return error(400, "expected_revision_required");
        if (d["expectedRevision"].as<uint32_t>() != config().revision) return error(409, "config_conflict");
        auto next = config();
        bool found = false;
        for (auto device : next.devices.as<JsonArray>())
            if (std::string_view(device["id"] | "") == std::string_view(d["device"] | "")) {
                found = true;
                if (!d["changes"].is<JsonObjectConst>()) return error(400, "settings_fields");
                for (auto pair : d["changes"].as<JsonObjectConst>()) {
                    const auto rule=deviceSettingRule(device,pair.key().c_str());
                    if(!rule)return error(400,"setting_unknown");
                    if(auto why=validateSettingValue(*rule,pair.value());!why.empty())return error(400,why);
                    settingValue(device,pair.key().c_str()).set(pair.value());
                }
                // Donor tables are complete atomic objects, including their disabled defaults.
                if (std::string_view(device["kind"] | "") == "tuner") {
                    auto tuning = device["tuningSettings"];
                    if (!tuning.isNull()) {
                        if (tuning["auto_fallback"].isNull()) tuning["auto_fallback"] = false;
                        if (tuning["swr_threshold"].isNull()) tuning["swr_threshold"] = 2.;
                    }
                    auto antennas = device["antennaSettings"];
                    if (!antennas.isNull()) {
                        if (antennas["enabled"].isNull()) antennas["enabled"] = false;
                        auto bands = antennas["bands"].as<JsonArray>();
                        if (bands.isNull()) bands = antennas["bands"].to<JsonArray>();
                        while (bands.size() < 11) bands.add(0);
                        for (auto band : bands) if (band.isNull()) band.set(0);
                    }
                }
            }
        if (!found) return error(404, "device_not_found");
        std::string why;
        if (!saveSetup(std::move(next), d["expectedRevision"], now, why)) return error(400, why);
        return {200, state(now)};
}

HttpResponse Application::deviceCommandRequest(JsonVariantConst d,Millis now) {
        Command c;
        std::string why;
        if (!decodeCommand(d.as<JsonVariantConst>(), c, why))
            return error(400, why);
        if(setupEditing_ && c.op!=Op::Stop && c.op!=Op::Release)return error(423,"setup_editing");
        if (c.op==Op::SavePreset && store_.trial()) return error(409,"config_conflict");
        c.owner = "api:" + c.owner;
        auto *device=runtime_.find(c.device);
        auto *rotor=device?device->localRotator():nullptr;
        std::array<forkrot::Preset,4> previousPresets;
        if (rotor) previousPresets=rotor->core().presets;
        auto r = runtime_.submit(c, now);
        if (c.op==Op::SavePreset && r.result==Result::Success && rotor) {
            auto next=config();
            for(auto d:next.devices.as<JsonArray>())if(c.device==(d["id"]|"")) {
                auto list=d["presets"].to<JsonArray>();
                for(unsigned i=0;i<4;++i) {
                    const auto &p=rotor->core().presets[i];
                    if(p.label.empty())continue;
                    auto item=list.add<JsonObject>();item["slot"]=i;item["label"]=p.label;
                    item["az"]=p.target.az;item["el"]=p.target.el;
                }
            }
            const auto revision=config().revision;
            if (store_.stage(std::move(next),revision,why)!=Result::Success ||
                store_.confirm(config().revision,why)!=Result::Success) {
                rotor->core().presets=previousPresets;
                if(store_.trial()){std::string recovery;store_.rollback(recovery);}
                runtime_.amendOperation(c,Result::Unavailable,why.empty()?"preset_storage":why);
                return error(503,why.empty()?"preset_storage":why);
            }
        }
        JsonDocument out;
        out["request"] = r.request;
        out["device"] = r.device;
        out["result"] = name(r.result);
        out["detail"] = r.detail;
        return {status(r.result), json(out)};
}

HttpResponse Application::nativeRotatorRequest(std::string_view path,JsonVariantConst d,Millis now) {
    if(path.ends_with("/settings"))return nativeSettingsRequest(path,d,now);
    return nativeActionRequest(path,d,now);
}
HttpResponse Application::nativeSettingsRequest(std::string_view path, JsonVariantConst d, Millis now) {
    const auto rest = path.substr(std::string_view("/api/v1/rotator/").size());
    const auto slash = rest.find('/');
    if (slash == rest.npos || rest.substr(slash + 1) != "settings")
        return error(404, "not_found");
    auto *device = runtime_.find(rest.substr(0, slash));
    auto *rotor = device ? device->localRotator() : nullptr;
    if (!rotor) return error(400, "remote_configuration_unavailable");
    uint64_t epoch = 0;
    if (!decodeEpoch(d["epoch"], epoch) || epoch != rotor->snapshot(now).epoch)
        return error(409, "context_changed");
    JsonDocument update;
    update["device"] = rest.substr(0, slash);
    update["expectedRevision"].set(d["expectedRevision"]);
    JsonVariantConst configured;
    for (auto item : config().devices.as<JsonArrayConst>())
        if (rest.substr(0, slash) == std::string_view(item["id"] | "")) configured = item;
    for (auto item : d["form"].as<JsonObjectConst>()) {
        const auto setting = "settings." + std::string(item.key().c_str());
        const auto rule = deviceSettingRule(configured, setting);
        if (!rule) return error(400, "setting_unknown");
        if (rule->type == SettingType::Number) {
            float number;
            if (!forkrot::number(item.value().as<std::string>(), number))
                return error(400, "setting_range");
            update["changes"][setting] = number;
        } else if (rule->type == SettingType::Boolean) {
            const auto value = item.value().as<std::string>();
            if (value != "true" && value != "false" && value != "0" && value != "1")
                return error(400, "setting_boolean");
            update["changes"][setting] = (value == "true" || value == "1");
        } else update["changes"][setting].set(item.value());
    }
    return deviceSettingsRequest(update.as<JsonVariantConst>(), now);
}
HttpResponse Application::nativeActionRequest(std::string_view path,JsonVariantConst d,Millis now) {
    constexpr std::string_view prefix="/api/v1/rotator/";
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
        const std::string endpoint(rest.substr(slash+1));
        const bool persist=endpoint=="settings" ||
            ((endpoint=="motion/autotune" || endpoint=="motion/coast") && std::string_view(d["form"]["action"]|"")=="apply");
        if(setupEditing_ && std::string_view(d["form"]["action"]|"")!="cancel")return error(423,"setup_editing");
        if(persist && (store_.trial() || !d["expectedRevision"].is<uint32_t>() ||
            d["expectedRevision"].as<uint32_t>()!=config().revision))return error(409,"config_conflict");
        forkrot::Form form;
        for (JsonPairConst p : d["form"].as<JsonObjectConst>())
            form[p.key().c_str()] = p.value().as<std::string>();
        auto context = [&] {
            auto &core = rotor->core();
            return std::array<uint64_t, 5>{core.stopEpoch, core.rangeRevision, core.motionEpoch[0],
                                           core.motionEpoch[1], uint64_t(core.mode)};
        };
        auto before = context();
        const auto originalMotion=rotor->core().motionSettings;
        const auto originalSpeeds=rotor->core().speeds;
        auto response = rotor->api("/api/" + std::string(rest.substr(slash + 1)), form, now);
        if (context() != before)
            runtime_.invalidateControl(rest.substr(0, slash));
        if(persist && response.status==200) {
            auto next=config();JsonDocument details;deserializeJson(details,rotor->details(now));
            for(auto device:next.devices.as<JsonArray>())if(rest.substr(0,slash)==std::string_view(device["id"]|""))
                device["settings"].set(details["settings"]);
            std::string why;
            if(store_.stage(std::move(next),config().revision,why)!=Result::Success ||
                store_.confirm(config().revision,why)!=Result::Success) {
                rotor->shutdown(now);rotor->core().motionSettings=originalMotion;rotor->core().speeds=originalSpeeds;
                if(store_.trial()){std::string recovery;store_.rollback(recovery);}
                return error(503,why.empty()?"settings_storage":why);
            }
        }
        return {response.status, response.body};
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
