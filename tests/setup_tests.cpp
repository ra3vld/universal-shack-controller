// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/setup.hpp"
#include "usc/local.hpp"
#include "usc/setup_view.hpp"
#include "usc/screen.hpp"
#include "usc/wifi_view.hpp"
#include "usc/inputs.hpp"
#include "usc/hud_scanner.hpp"
#include "setup.hpp"
#include "wifi.hpp"
#include "src/widgets/buttonmatrix/lv_buttonmatrix_private.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <cstdlib>
using namespace usc;
struct Store : ConfigStorage {
    std::map<std::string, std::string> values;
    bool fail = false, failGood = false;
    bool read(std::string_view k, std::string &v) override {
        auto i = values.find(std::string(k));
        if (i == values.end())
            return false;
        v = i->second;
        return true;
    }
    bool write(std::string_view k, std::string_view v) override {
        if (fail || (failGood && k == "good"))
            return false;
        values[std::string(k)] = v;
        return true;
    }
    bool remove(std::string_view k) override {
        values.erase(std::string(k));
        return true;
    }
};
Configuration emptyConfig() {
    auto c = demoConfiguration();
    c.devices.to<JsonArray>();
    c.layout.pages[0].widgets.clear();
    return c;
}
void valid(const Configuration &c) {
    auto error = validateConfiguration(c);
    if (error.empty())
        error = validateBoardConfiguration(c, jc4880p4Profile());
    if (!error.empty())
        std::cerr << error << "\n";
    assert(error.empty());
}
void templates() {
    const auto &board = jc4880p4Profile();
    assert(board.connector.size() == 26);
    assert(board.contact(28) == 21 && board.contact(29) == 14 && board.contact(30) == 12 &&
           board.contact(31) == 10);
    assert(board.contact(52) == 7 && board.contact(49) == 13 && board.contact(7) == 23 &&
           board.contact(8) == 25);
    for (auto pin : {49, 50, 51, 52})
        assert(board.supports(pin, PinRole::Analog));
    for (auto pin : {7, 8, 14, 19, 23, 35, 54})
        assert(!board.supports(pin, PinRole::Digital));
    for (auto backend : {SetupBackend::Yaesu, SetupBackend::SeparatePwm, SetupBackend::DirPwm,
                         SetupBackend::Bts7960, SetupBackend::Ldg, SetupBackend::Gpio,
                         SetupBackend::Pcf8575, SetupBackend::Pca9685, SetupBackend::Shift595}) {
        DeviceOptions o;
        o.backend = backend;
        o.kind = backend == SetupBackend::Ldg    ? Kind::Tuner
                 : backend >= SetupBackend::Gpio ? Kind::Matrix
                                                 : Kind::Rotator;
        auto p = proposeDevice(emptyConfig(), o, board);
        if (!p.error.empty())
            std::cerr << p.error << "\n";
        assert(p.error.empty());
        valid(p.config);
        if (o.kind == Kind::Rotator)
            assert(!(p.config.devices[0]["axes"][0]["calibrated"] | true));
        if (backend == SetupBackend::Gpio) {
            assert(p.wiring[0].gpio == 28 && p.wiring[3].gpio == 31);
            std::string error;
            assert(!p.setPin(0, 7, board, error));
            assert(!p.setPin(0, 29, board, error));
            assert(p.setPin(0, 32, board, error));
            valid(p.config);
        }
    }
    for (unsigned mask = 0; mask < 8; ++mask) {
        DeviceOptions o;
        o.kind = Kind::Matrix;
        o.backend = SetupBackend::Gpio;
        o.ptt = mask & 1;
        o.inhibit = mask & 2;
        o.tci = mask & 4;
        o.tciUri = "ws://192.168.1.5:50001";
        auto p = proposeDevice(emptyConfig(), o, board);
        assert(p.error.empty());
        valid(p.config);
        auto m = decodeMatrix(p.config.devices[0]["matrix"]);
        assert(m.requirePtt == o.ptt && m.requireTci == o.tci && m.useInhibit == o.inhibit);
    }
    auto strict = decodeMatrix(JsonVariantConst{});
    assert(strict.requirePtt && strict.requireTci && strict.useInhibit);
    RadioEvidence evidence;
    assert(!evidence.safe(100));
    assert(evidence.safe(100, false, false));
    evidence.pttKnown = true;
    evidence.pttAt = 100;
    assert(evidence.safe(100, true, false));
    assert(!evidence.safe(251, true, false));
    for (auto backend : {SetupBackend::SeparatePwm, SetupBackend::DirPwm, SetupBackend::Bts7960}) {
        DeviceOptions o;
        o.backend = backend;
        o.pwmExpander = true;
        auto p = proposeDevice(emptyConfig(), o, board);
        assert(p.error.empty());
        valid(p.config);
        unsigned wire = 0;
        while (wire < p.wiring.size() && p.wiring[wire].scope != "axisChannel")
            ++wire;
        assert(wire < p.wiring.size());
        std::string error;
        assert(p.setChannel(wire, 12, error));
        valid(p.config);
    }
    for (auto backend : {SetupBackend::Gpio, SetupBackend::Pcf8575, SetupBackend::Pca9685,
                         SetupBackend::Shift595}) {
        DeviceOptions o;
        o.kind = Kind::Matrix;
        o.backend = backend;
        o.activeLow = true;
        auto p = proposeDevice(emptyConfig(), o, board);
        assert(p.error.empty());
        valid(p.config);
    }
    DeviceOptions rotor;
    rotor.backend = SetupBackend::Yaesu;
    auto p = proposeDevice(emptyConfig(), rotor, board);
    auto inputs = proposeInputs(p.config, p.id, true, false, false, board, "newpcf");
    if (!inputs.error.empty())
        std::cerr << inputs.error << "\n";
    assert(inputs.error.empty());
    valid(inputs.config);
    auto joystick = proposeInputs(p.config, p.id, false, true, true, board);
    assert(joystick.error.empty());
    valid(joystick.config);
    assert(joystick.config.controls[0]["joystick"]["x"]["device"].is<const char *>());
    auto overlap = joystick.config;
    overlap.controls[0]["joystick"]["x"].set(overlap.devices[0]["axes"][0]["feedback"]);
    assert(!validateBoardConfiguration(overlap, board).empty());
    auto tooMany = proposeDevice(p.config, rotor, board);
    assert(!tooMany.error.empty());
}
void layoutAndPersistence() {
    Store store;
    SetupPreviewFactory factory;
    Application app(store, factory, 1);
    auto c = emptyConfig();
    store.values["good"] = encodeConfig(c);
    std::string error;
    assert(app.begin(0, error));
    SetupCoordinator setup(app);
    setup.begin();
    for (unsigned i = 0; i < 10; ++i) {
        DeviceOptions o;
        o.backend = SetupBackend::Simulation;
        o.kind = i ? Kind::Tuner : Kind::Rotator;
        assert(setup.accept(proposeDevice(setup.draft(), o, jc4880p4Profile()), error));
    }
    assert(setup.draft().layout.pages[0].widgets[0].type == "rotator.full");
    assert(setup.draft().layout.pages[0].rows > 3);
    assert(setup.draft().layout.pages[0].viewportRows == 3);
    assert(setup.finish(1, error));
    assert(setupCompleted(app.config()));
    assert(app.config().devices.size() == 10);
    SetupPreviewFactory factory2;
    Application reboot(store, factory2, 2);
    assert(reboot.begin(2, error));
    assert(setupCompleted(reboot.config()));
    SetupCoordinator stale(app);
    stale.begin();
    WifiSettings wifi{"Home", "password"};
    assert(app.saveWifi(wifi, app.config().revision, 3, error));
    assert(!stale.finish(4, error) && error == "config_conflict");
    MqttSettings mqtt{"broker.example", "user", "secret", 8883, true};
    assert(validateMqtt(mqtt).empty());
    JsonDocument network;
    encodeMqtt(network.to<JsonVariant>(), mqtt);
    assert(decodeMqtt(network) == mqtt);
    std::string redacted = encodeConfig(app.config(), false);
    assert(redacted.find("password\"") == std::string::npos);
}
struct Driver : IoDriver {
    IoDescriptor info;
    std::vector<double> values;
    std::vector<std::pair<unsigned, double>> writes;
    Driver(std::string id, unsigned count)
        : info{std::move(id),
               "test",
               "",
               0,
               count,
               DigitalRead | DigitalWrite | Pwm | AnalogRead,
               0},
          values(count) {}
    const IoDescriptor &descriptor() const override {
        return info;
    }
    bool read(unsigned c, double &v) override {
        if (c >= values.size())
            return false;
        v = .5;
        return true;
    }
    bool write(unsigned c, double v) override {
        if (c >= values.size())
            return false;
        values[c] = v;
        writes.push_back({c, v});
        return true;
    }
    bool flush() override {
        return true;
    }
    void safe() override {}
};
void pwm() {
    for (auto backend : {SetupBackend::SeparatePwm, SetupBackend::DirPwm, SetupBackend::Bts7960}) {
        DeviceOptions o;
        o.axes = 1;
        o.backend = backend;
        auto p = proposeDevice(emptyConfig(), o, jc4880p4Profile());
        assert(p.error.empty());
        IoRegistry io;
        std::vector<Driver *> drivers;
        for (auto d : p.config.hardware["io"].as<JsonArrayConst>()) {
            auto ptr = std::make_unique<Driver>(d["id"] | "", d["pins"].size());
            drivers.push_back(ptr.get());
            assert(io.add(std::move(ptr)));
        }
        auto axis = decodeAxis(p.config.devices[0]["axes"][0]);
        BoundRotatorIo motor(io, {axis});
        assert(motor.drive(0, .7));
        assert(motor.drive(0, -.4));
        auto read = [&](const Channel &c) {
            for (auto *d : drivers)
                if (d->info.id == c.device)
                    return d->values[c.channel];
            return -1.;
        };
        if (backend == SetupBackend::Bts7960) {
            assert(read(axis.positive) == 0 && read(axis.negative) == .4 && read(axis.speed) == 1);
        } else
            assert(read(axis.speed) == .4);
        motor.stop();
        for (auto *d : drivers)
            for (auto v : d->values)
                assert(v == 0);
    }
}
struct InputDevice : Device {
    std::vector<Command> commands;
    Snapshot snapshot(Millis now) const override {
        Snapshot s;
        s.id = "rotor";
        s.epoch = 1;
        s.connected = true;
        s.ageMs = 0;
        s.sampledAt = now;
        return s;
    }
    Reply command(const Command &c, Millis) override {
        commands.push_back(c);
        return {c.request, c.device, Result::Success, {}};
    }
    void tick(Millis) override {}
    void shutdown(Millis) override {}
};
void inputs() {
    Runtime runtime;
    auto object = std::make_unique<InputDevice>();
    auto *d = object.get();
    runtime.add(std::move(object));
    JsonDocument config;
    deserializeJson(
        config,
        R"([{"id":"keys","target":"rotor","buttons":[{"action":"az+","channel":{"device":"keys","channel":0}},{"action":"az-","channel":{"device":"keys","channel":1}},{"action":"stop","channel":{"device":"keys","channel":2}}]}])");
    InputManager manager;
    manager.configure(config);
    double values[3]{};
    bool healthy = true;
    auto read = [&](const Channel &c, double &v) {
        v = values[c.channel];
        return healthy;
    };
    manager.tick(runtime, read, 1);
    manager.tick(runtime, read, 50);
    manager.tick(runtime, read, 100);
    values[0] = 1;
    manager.tick(runtime, read, 120);
    manager.tick(runtime, read, 170);
    assert(!d->commands.empty() && d->commands.back().op == Op::Jog);
    Command stop;
    stop.device = "rotor";
    stop.request = "external-stop";
    stop.epoch = 1;
    stop.expires = 400;
    stop.op = Op::Stop;
    runtime.submit(stop, 200);
    manager.tick(runtime, read, 210);
    auto count = d->commands.size();
    manager.tick(runtime, read, 270);
    assert(d->commands.size() == count);
    values[0] = 0;
    manager.tick(runtime, read, 300);
    manager.tick(runtime, read, 350);
    values[0] = 1;
    manager.tick(runtime, read, 360);
    manager.tick(runtime, read, 410);
    assert(d->commands.back().op == Op::Jog);
    healthy = false;
    manager.tick(runtime, read, 430);
    assert(d->commands.back().op == Op::Release);
    healthy = true;
    manager.tick(runtime, read, 470);
    assert(d->commands.back().op == Op::Release);
}
static lv_obj_t *find(lv_obj_t *o, const std::function<bool(lv_obj_t *)> &test) {
    if (test(o))
        return o;
    for (unsigned i = 0; i < lv_obj_get_child_count(o); ++i)
        if (auto *p = find(lv_obj_get_child(o, i), test))
            return p;
    return nullptr;
}
struct Ui {
    Store store;
    SetupPreviewFactory factory;
    Application app{store, factory, 1};
    PreviewWifi wifi{WifiSettings{"Home", "password"}};
    PreviewMqtt mqtt;
    PreviewDiscovery discovery;
    std::unique_ptr<Screen> screen;
    Millis now = 1;
    Ui() {
        store.values["good"] = encodeConfig(emptyConfig());
        std::string error;
        assert(app.begin(0, error));
        screen = std::make_unique<Screen>(app);
        screen->attachWifi(wifi);
        screen->attachSetup(mqtt, discovery);
        render();
    }
    SetupView &view() {
        return *screen->setupView();
    }
    void render() {
        wifi.tick(now);
        mqtt.tick(now);
        discovery.tick(now);
        app.tick(now);
        screen->render(now);
    }
    void advance(unsigned ms) {
        now += ms;
        render();
    }
    void point(double x, double y) {
        now += 30;
        screen->touch({true, true, {x, y}, now, 0});
        now += 30;
        screen->touch({true, false, {x, y}, now, 0});
        render();
    }
    void click(const char *text) {
        auto *o = find(view().root(), [&](auto *v) {
            return lv_obj_check_type(v, &lv_label_class) &&
                   std::string_view(lv_label_get_text(v)) == text;
        });
        if (!o) {
            std::cerr << "Missing: " << text << "\n";
            assert(o);
        }
        lv_area_t a;
        lv_obj_get_coords(o, &a);
        point((a.x1 + a.x2) / 2., (a.y1 + a.y2) / 2.);
    }
    void key(const char *text) {
        auto *o =
            find(view().root(), [](auto *v) { return lv_obj_check_type(v, &lv_keyboard_class); });
        assert(o);
        auto *m = reinterpret_cast<lv_buttonmatrix_t *>(o);
        lv_area_t box;
        lv_obj_get_coords(o, &box);
        for (unsigned i = 0; i < m->btn_cnt; ++i)
            if (std::string_view(lv_buttonmatrix_get_button_text(o, i)) == text) {
                auto a = m->button_areas[i];
                point(box.x1 + (a.x1 + a.x2) / 2., box.y1 + (a.y1 + a.y2) / 2.);
                return;
            }
        assert(false);
    }
    void capture(const char *name) {
        auto *dir = std::getenv("USC_SETUP_SCREENSHOTS");
        if (!dir)
            return;
        std::filesystem::create_directories(dir);
        std::ofstream f(std::filesystem::path(dir) / (std::string(name) + ".ppm"),
                        std::ios::binary);
        f << "P6\n800 480\n255\n";
        for (uint16_t p : screen->pixels())
            for (unsigned char b : {static_cast<unsigned char>((p >> 11) * 255 / 31),
                                    static_cast<unsigned char>((p >> 5 & 63) * 255 / 63),
                                    static_cast<unsigned char>((p & 31) * 255 / 31)})
                f.put(char(b));
    }
};
void ui() {
    Ui u;
    assert(u.view().currentPage() == SetupView::Page::Mqtt);
    u.capture("01-mqtt");
    u.click("Пропустить");
    u.capture("02-devices");
    u.click("Поворотка");
    u.capture("03-rotator");
    u.click("Имитация");
    u.click("Подключение");
    u.click("Добавить");
    u.capture("04-added");
    u.click("Добавить ещё");
    u.click("Тюнер");
    u.click("Имитация");
    u.click("Подключение");
    u.click("Добавить");
    u.click("Продолжить");
    u.capture("05-controls");
    u.click("Завершить");
    assert(setupCompleted(u.app.config()));
    assert(u.app.config().devices.size() == 2);
    assert(u.view().currentPage() == SetupView::Page::Hidden);
    u.capture("06-dashboard");
    Ui skip;
    skip.click("Пропустить");
    skip.click("Завершить");
    assert(skip.view().currentPage() == SetupView::Page::Dashboard);
    skip.capture("07-empty");
    assert(setupCompleted(skip.app.config()));
    Ui broker;
    broker.click("Брокер: ...");
    for (auto k : {"m", "q", "t", "t"})
        broker.key(k);
    broker.click("Готово");
    broker.click("Проверить соединение");
    broker.advance(800);
    broker.capture("08-broker-connected");
    broker.click("Продолжить");
    broker.click("Завершить");
    assert(std::string_view(broker.app.config().network["mqttUri"] | "") == "mqtt://mqtt:1883");
    Ui matrix;
    matrix.click("Пропустить");
    matrix.click("Переключатель антенн");
    matrix.click("Реле на GPIO");
    matrix.capture("09-matrix-options");
    matrix.click("Подключение");
    matrix.capture("10-jp1");
    matrix.click("Изменить назначение");
    matrix.capture("11-free-pins");
    matrix.click("JP1 19 / GPIO32");
    matrix.capture("12-jp1-remapped");
    matrix.click("Добавить");
    matrix.click("Продолжить");
    matrix.click("Завершить");
    valid(matrix.app.config());
    assert((matrix.app.config().hardware["io"][0]["pins"][0] | 0) == 32);
}
void optionalMatrixSafety() {
    for (unsigned mask = 0; mask < 8; ++mask) {
        DeviceOptions o;
        o.kind = Kind::Matrix;
        o.backend = SetupBackend::Gpio;
        o.ptt = mask & 1;
        o.tci = mask & 2;
        o.inhibit = mask & 4;
        o.tciUri = "ws://radio:50001";
        auto p = proposeDevice(emptyConfig(), o, jc4880p4Profile());
        IoRegistry io;
        auto driver = std::make_unique<Driver>("test", 5);
        auto *physical = driver.get();
        assert(io.add(std::move(driver)));
        IoRelayBank bank(io, {{"test", 0}, {"test", 1}, {"test", 2}, {"test", 3}},
                         o.inhibit ? std::vector<Channel>{{"test", 4}} : std::vector<Channel>{});
        Matrix matrix("matrix", "Matrix", 1, decodeMatrix(p.config.devices[0]["matrix"]), bank);
        auto fresh = [&](Millis at) {
            RadioEvidence e;
            e.pttKnown = o.ptt;
            e.pttAt = at;
            e.telemetryKnown = o.tci;
            e.telemetryAt = at;
            matrix.radio(0, e);
            matrix.tick(at);
        };
        matrix.tick(1);
        if (o.ptt || o.tci)
            assert(physical->writes.size() == (o.inhibit ? 1u : 0u));
        fresh(10);
        fresh(110);
        fresh(210);
        Command command;
        command.device = "matrix";
        command.request = "switch";
        command.op = Op::Route;
        command.input = 0;
        command.index = 0;
        assert(matrix.command(command, 220).result == Result::Accepted);
        fresh(220);
        assert(physical->values[0] == 0);
        fresh(320);
        assert(physical->values[0] == 1);
        fresh(420);
        assert(!matrix.snapshot(420).busy);
        if (o.inhibit)
            assert(physical->values[4] == 0);
        command.index = 1;
        assert(matrix.command(command, 4000).result ==
               (o.ptt || o.tci ? Result::Unsafe : Result::Accepted));
    }
}
void joystickInput() {
    Runtime runtime;
    auto device = std::make_unique<InputDevice>();
    auto *d = device.get();
    runtime.add(std::move(device));
    JsonDocument config;
    deserializeJson(
        config,
        R"([{"id":"stick","target":"rotor","joystick":{"x":{"device":"adc","channel":0},"y":{"device":"adc","channel":1},"deadzone":0.15,"hysteresis":0.02}}])");
    InputManager manager;
    manager.configure(config);
    double values[2]{.9, .5};
    auto read = [&](const Channel &c, double &v) {
        v = values[c.channel];
        return true;
    };
    manager.tick(runtime, read, 1);
    manager.tick(runtime, read, 50);
    assert(d->commands.empty());
    values[0] = .5;
    manager.tick(runtime, read, 70);
    manager.tick(runtime, read, 120);
    values[0] = .9;
    manager.tick(runtime, read, 140);
    assert(d->commands.back().op == Op::Jog && d->commands.back().a > .5 &&
           d->commands.back().b == 0);
    manager.tick(runtime, read, 160, false);
    assert(d->commands.back().op == Op::Release);
    auto count = d->commands.size();
    manager.tick(runtime, read, 180);
    assert(d->commands.size() == count);
}
void discoveryCodecs() {
    auto c = demoConfiguration();
    std::string request = R"({"v":1,"type":"discover","nonce":"scan-1","sender":"caller"})";
    auto advertisement = discoveryAdvertisement(c, "controller", request);
    assert(!advertisement.empty());
    auto devices =
        parseAdvertisement(advertisement, "scan-1", "caller", "192.168.1.2", SearchTransport::Udp);
    assert(devices.size() == 2);
    assert(parseAdvertisement(advertisement, "other", "caller", "", SearchTransport::Udp).empty());
    assert(parseAdvertisement(advertisement, "scan-1", "controller", "", SearchTransport::Udp)
               .empty());
    assert(discoveryAdvertisement(c, "controller", R"({"v":1,"type":"command","nonce":"scan-1"})")
               .empty());
    auto ldg =
        parseLdgDiscovery("ldg/tuner/abc/state", R"({"source":"local","meter_age_ms":20})", false);
    assert(ldg.size() == 1 && ldg[0].available);
    auto retained =
        parseLdgDiscovery("ldg/tuner/abc/state", R"({"source":"local","meter_age_ms":20})", true);
    assert(retained.size() == 1 && !retained[0].available);
    assert(parseLdgDiscovery("ldg/tuner/abc/state", R"({"source":"remote"})", false).empty());
    mergeDiscovered(ldg, retained[0]);
    assert(ldg.size() == 1);
    std::vector<std::vector<uint8_t>> requests;
    HudScanner scanner(101, 1000, [&](auto &, const uint8_t *p, size_t n) {
        requests.emplace_back(p, p + n);
        return true;
    });
    forkrot::HudEndpoint broadcast{0xffffffffu, 4534, false};
    assert(scanner.scan(broadcast, 1));
    assert(requests.size() == 5);
    for (auto &p : requests)
        assert(p.size() <= forkrot::HUD_FRAME_MAX && p[4] == 1);
    std::vector<std::vector<uint8_t>> responses;
    struct Wire : forkrot::HudTransport {
        std::vector<std::vector<uint8_t>> &data;
        explicit Wire(decltype(data) d) : data(d) {}
        bool sendHud(const forkrot::HudEndpoint &, const uint8_t *p, size_t n) override {
            data.emplace_back(p, p + n);
            return true;
        }
    } wire(responses);
    forkrot::Controller controller;
    forkrot::Protocol protocol(controller);
    forkrot::Hud server(controller, protocol);
    server.config.role = forkrot::DeviceRole::Controller;
    server.begin(202, 2000);
    server.setTransport(&wire);
    forkrot::HudEndpoint source{101, 4534, false};
    for (auto &p : requests)
        server.receive(source, p.data(), p.size(), 2);
    assert(!responses.empty());
    for (auto &p : responses)
        scanner.receive({202, 4534, false}, p.data(), p.size(), 3);
    assert(scanner.peers() && scanner.peers()->id == 202);
}
void moreUi() {
    Ui u;
    u.view().language(false);
    u.render();
    u.capture("13-mqtt-en");
    u.click("Skip");
    u.capture("14-devices-en");
    u.click("Finish");
    assert(u.view().currentPage() == SetupView::Page::Dashboard);
    Ui input;
    input.click("Пропустить");
    input.click("Поворотка");
    input.click("Имитация");
    input.click("Подключение");
    input.click("Добавить");
    input.click("Продолжить");
    input.click("SIM [rotor1]");
    input.capture("15-input-options");
    input.click("Входы кнопок: GPIO");
    input.click("Подключение");
    input.capture("16-input-pcf");
    input.click("Действия / оси");
    input.capture("17-input-actions");
    input.click("Назад");
    input.click("Добавить");
    input.click("Завершить");
    assert(input.app.config().controls.size() == 1);
    valid(input.app.config());
    Ui network;
    network.click("Пропустить");
    network.click("Поворотка");
    network.click("Поиск в сети");
    network.advance(1000);
    network.capture("18-discovery");
    network.click("G5500 (SIM) / g5500 / 192.168.1.90\nПоворотка / Доступно");
    network.capture("19-remote");
    network.click("Добавить");
    network.click("Продолжить");
    network.click("Завершить");
    assert(std::string_view(network.app.config().devices[0]["driver"] | "") == "g5500_hud");
    Ui conflict;
    conflict.click("Пропустить");
    std::string error;
    assert(conflict.app.saveWifi({"Home", "password"}, 0, conflict.now, error));
    conflict.advance(100);
    conflict.click("Завершить");
    assert(conflict.view().currentPage() == SetupView::Page::Conflict);
    conflict.capture("20-conflict");
    conflict.click("Открыть заново");
    assert(conflict.view().currentPage() == SetupView::Page::Mqtt);
}
void moreChecks() {
    Ui pwmView;
    pwmView.click("Пропустить");
    pwmView.click("Поворотка");
    pwmView.click("PWM");
    pwmView.capture("21-pwm-options");
    pwmView.click("BTS7960 / RPWM + LPWM + ENABLE");
    pwmView.click("Подключение");
    pwmView.capture("22-pwm-wiring");
    pwmView.click("Назад");
    pwmView.click("PWM: GPIO / LEDC");
    pwmView.click("Подключение");
    pwmView.capture("24-pwm-pca9685");
    pwmView.click("AZ RPWM / rotor1_pwm / 0");
    pwmView.click("Изменить назначение");
    pwmView.click("rotor1_pwm / 4");
    pwmView.click("Добавить");
    pwmView.click("Продолжить");
    pwmView.click("Завершить");
    valid(pwmView.app.config());
    Ui broker;
    broker.click("Брокер: ...");
    auto *ta = find(broker.view().root(),
                    [](auto *o) { return lv_obj_check_type(o, &lv_textarea_class); });
    assert(ta);
    lv_textarea_set_text(ta, "tls-error");
    broker.click("Готово");
    broker.click("Проверить соединение");
    broker.advance(1000);
    assert(broker.mqtt.status().error == "mqtt_tls");
    broker.capture("23-mqtt-error");
    broker.click("Повторить");
    broker.advance(1000);
    assert(broker.mqtt.status().error == "mqtt_tls");
    broker.click("Изменить настройки");
    assert(broker.view().currentPage() == SetupView::Page::Mqtt);
    broker.click("Проверить соединение");
    broker.advance(1000);
    broker.click("Пропустить");
    assert(broker.view().currentPage() == SetupView::Page::Devices);
    auto c = emptyConfig();
    DiscoveredDevice found;
    found.protocol = "usc";
    found.node = "remote-node";
    found.remoteDevice = "rotor";
    found.transport = SearchTransport::Mqtt;
    auto one = proposeRemote(c, found, "", "", "");
    assert(one.error.empty());
    valid(one.config);
    found.kind = Kind::Tuner;
    found.remoteDevice = "tuner";
    auto two = proposeRemote(one.config, found, "", "", "");
    assert(two.error.empty());
    valid(two.config);
    assert(two.config.network["peers"].size() == 1);
    auto duplicate = proposeRemote(two.config, found, "", "", "");
    assert(duplicate.error == "device_already_added");
    DeviceOptions options;
    options.kind = Kind::Matrix;
    options.backend = SetupBackend::Pcf8575;
    options.activeLow = true;
    auto p = proposeDevice(c, options, jc4880p4Profile());
    std::string error;
    unsigned wire = 0;
    while (wire < p.wiring.size() && p.wiring[wire].scope != "channel")
        ++wire;
    assert(wire < p.wiring.size());
    assert(p.setChannel(wire, 7, error));
    valid(p.config);
    Store store;
    SetupPreviewFactory factory;
    Application app(store, factory, 100);
    store.values["good"] = encodeConfig(c);
    assert(app.begin(0, error));
    SetupCoordinator setup(app);
    setup.begin();
    store.fail = true;
    assert(!setup.finish(1, error));
    assert(app.config().revision == 0 && !setupCompleted(app.config()));
    store.fail = false;
    assert(setup.finish(2, error));
    for (auto password : {"wrongpass", ""}) {
        PreviewMqtt mqtt;
        MqttSettings settings;
        settings.host = "broker";
        settings.password = password;
        assert(mqtt.connect(settings, error));
        mqtt.tick(1000);
        assert(mqtt.status().connected == settings.password.empty());
    }
}
void emptyWorkspaceNavigation() {
    Ui ui;
    auto working = demoConfiguration();
    working.setup["completed"] = true;
    std::string error;
    assert(ui.app.saveSetup(working, ui.app.config().revision, ui.now, error));
    ui.view().mainScreen(); ui.render();
    assert(!ui.view().visible());
    auto next = ui.app.config();
    next.devices.to<JsonArray>();
    for (auto &page : next.layout.pages)
        page.widgets.clear();
    JsonDocument body;
    body["expectedRevision"] = ui.app.config().revision;
    deserializeJson(body["config"], encodeConfig(next));
    std::string bytes; serializeJson(body, bytes);
    assert(ui.app.request("POST", "/api/v1/config/stage", bytes, ui.now).status == 200);
    ui.render();
    assert(ui.view().currentPage() == SetupView::Page::Dashboard);
    ui.capture("37-empty-after-web-removal");
    assert(ui.app.request("POST", "/api/v1/config/rollback", "{}", ui.now).status == 200);
    ui.render();
    assert(!ui.view().visible());
    assert(ui.app.config().devices.size() == working.devices.size());
}
void languageSettings() {
    Ui ui;
    ui.click("Пропустить"); ui.click("Завершить");
    ui.click("EN");
    assert(std::string_view(ui.app.config().setup["language"] | "") == "en");
    assert(!ui.screen->wifiView()->russian());
    ui.capture("38-controller-en");
    ui.click("Settings"); ui.capture("39-settings-en");
    ui.click("RU");
    assert(std::string_view(ui.app.config().setup["language"] | "") == "ru");
    ui.capture("40-settings-ru");
    ui.click("Добавить устройство");
    auto revision = ui.app.config().revision;
    ui.click("EN");
    assert(ui.app.config().revision == revision);
    ui.click("Finish");
    assert(std::string_view(ui.app.config().setup["language"] | "") == "en");
    ui.click("Settings"); ui.click("Wi-Fi");
    ui.point(671, 35);
    assert(ui.screen->wifiView()->russian());
    assert(std::string_view(ui.app.config().setup["language"] | "") == "ru");
    ui.screen->wifiView()->hide(); ui.view().openMenu(); ui.render();
    ui.click("Основной экран");
    assert(ui.view().currentPage() == SetupView::Page::Dashboard);
    Application reboot(ui.store, ui.factory, 999);
    std::string error;
    assert(reboot.begin(ui.now, error));
    assert(std::string_view(reboot.config().setup["language"] | "") == "ru");
}
void languagePersistence() {
    Store store;
    SimulationFactory factory;
    auto c = demoConfiguration();
    store.values["good"] = encodeConfig(c);
    Application app(store, factory, 1000);
    std::string error;
    assert(app.begin(0, error));
    auto before = app.runtime().snapshots(1);
    auto original = encodeConfig(app.config());
    assert(!app.saveLanguage("fr", c.revision, error));
    assert(!app.saveLanguage("en", c.revision + 1, error));
    assert(encodeConfig(app.config()) == original);
    store.failGood = true;
    assert(!app.saveLanguage("en", c.revision, error));
    assert(error == "storage_verify" && encodeConfig(app.config()) == original);
    store.failGood = false;
    assert(app.saveLanguage("en", c.revision, error));
    assert(!app.restartRequested());
    assert(app.runtime().snapshots(1)[0].epoch == before[0].epoch);
    auto saved = app.config();
    saved.revision = c.revision; saved.layout.revision = c.layout.revision;
    saved.setup.set(c.setup);
    assert(encodeConfig(saved) == original);
    auto revision = app.config().revision;
    assert(app.saveLanguage("en", revision, error));
    assert(app.config().revision == revision); // Selected language is an idempotent choice.
    JsonDocument body;
    body["expectedRevision"] = revision;
    deserializeJson(body["config"], encodeConfig(app.config()));
    std::string bytes; serializeJson(body, bytes);
    assert(app.request("POST", "/api/v1/config/stage", bytes, 2).status == 200);
    assert(!app.saveLanguage("ru", app.config().revision, error));
    assert(error == "config_conflict");
}
int main() {
    languageSettings();
    languagePersistence();
    emptyWorkspaceNavigation();
    templates();
    optionalMatrixSafety();
    layoutAndPersistence();
    pwm();
    inputs();
    ui();
    discoveryCodecs();
    joystickInput();
    moreUi();
    moreChecks();
    std::cout << "Setup templates, JP1, safety policies, PWM, inputs, persistence and LVGL flows "
                 "passed\n";
}
