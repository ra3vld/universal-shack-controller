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
void defaultWidgets() {
    for (auto kind : {Kind::Rotator, Kind::Tuner}) {
        auto c = emptyConfig();
        c.layout.pages[0].cols = 5; c.layout.pages[0].rows = 3;
        const unsigned size = kind == Kind::Rotator ? 3 : 2;
        assert(placeSetupWidget(c, "first", kind));
        const auto w = c.layout.pages[0].widgets.back();
        assert(w.type == (kind == Kind::Rotator ? "rotator.full" : "tuner.full"));
        assert(w.col == 0 && w.row == 0 && w.cols == size && w.rows == size);
        assert(placeSetupWidget(c, "second", kind));
        const auto &other = c.layout.pages[0].widgets.back();
        assert(other.type == w.type && other.cols == size && other.rows == size);
        assert(other.col == (kind == Kind::Rotator ? 0u : 2u));
        assert(other.row == (kind == Kind::Rotator ? 3u : 0u));
        auto narrow = emptyConfig();
        narrow.layout.pages[0].cols = 5; narrow.layout.pages[0].rows = 3;
        narrow.layout.pages[0].widgets = {{"used", "rotator.full", "existing", 0, 0, 3, 3}};
        assert(placeSetupWidget(narrow, "next", kind));
        const auto &next = narrow.layout.pages[0].widgets.back();
        assert(next.type == w.type && next.cols == size && next.rows == size);
        assert(next.col == (kind == Kind::Rotator ? 0u : 3u));
        assert(next.row == (kind == Kind::Rotator ? 3u : 0u));
    }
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
    for (const auto &w : setup.draft().layout.pages[0].widgets) {
        const unsigned size = w.type == "rotator.full" ? 3 : 2;
        assert(w.cols == size && w.rows == size);
        assert(w.type == (w.device == setup.draft().layout.pages[0].widgets[0].device
                          ? "rotator.full" : "tuner.full"));
    }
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
    explicit Ui(const Configuration &initial = emptyConfig()) {
        store.values["good"] = encodeConfig(initial);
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
        // The follow-up prompt now offers Add / No, while older flow steps retain Continue.
        if (view().currentPage() == SetupView::Page::Added) {
            if (std::string_view(text) == "Продолжить") text = "Нет";
            if (std::string_view(text) == "Continue") text = "No";
            if (std::string_view(text) == "Добавить ещё") text = "Добавить";
            if (std::string_view(text) == "Add another") text = "Add";
        }
        auto *o = find(view().root(), [&](auto *v) {
            return lv_obj_check_type(v, &lv_label_class) &&
                   std::string_view(lv_label_get_text(v)) == text;
        });
        if (!o) {
            std::cerr << "Missing: " << text << " / page " << int(view().currentPage()) << "\n";
            capture("missing-control");
            assert(o);
        }
        lv_obj_scroll_to_view_recursive(lv_obj_get_parent(o), LV_ANIM_OFF);
        render();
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
static void pinFrame(Ui &ui, int gpio) {
    const auto &profile = jc4880p4Profile();
    const auto pin = std::find_if(profile.connector.begin(), profile.connector.end(),
                                  [&](const auto &p) { return p.gpio == gpio; });
    assert(pin != profile.connector.end());
    auto *text = find(ui.view().root(), [&](auto *o) {
        return lv_obj_check_type(o, &lv_label_class) && std::string_view(pin->label) == lv_label_get_text(o);
    });
    assert(text);
    const int x = pin->contact % 2 ? 590 : 625;
    const int y = 98 + ((pin->contact - 1) / 2) * 22;
    lv_area_t label; lv_obj_get_coords(text, &label);
    auto *frame = find(ui.view().root(), [&](auto *o) {
        if (lv_obj_get_style_border_width(o, LV_PART_MAIN) != 2 ||
            lv_obj_get_style_bg_opa(o, LV_PART_MAIN) != LV_OPA_TRANSP) return false;
        lv_area_t area; lv_obj_get_coords(o, &area);
        return area.x1 < std::min(x, int(label.x1)) && area.x2 > std::max(x+21, int(label.x2)) &&
               area.y1 < std::min(y, int(label.y1)) && area.y2 > std::max(y+19, int(label.y2));
    });
    assert(frame && !lv_obj_is_clickable(frame));
    assert(lv_color_to_u32(lv_obj_get_style_border_color(frame, LV_PART_MAIN)) ==
           lv_color_to_u32(lv_color_hex(0x60debd)));
}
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
    pinFrame(matrix, 28);
    matrix.capture("10-jp1");
    matrix.click("Изменить назначение");
    matrix.capture("11-free-pins");
    matrix.click("JP1 19 / GPIO32");
    pinFrame(matrix, 32);
    matrix.capture("12-jp1-remapped");
    matrix.click("Изменить назначение");
    matrix.click("JP1 8 / GPIO33");
    pinFrame(matrix, 33);
    matrix.capture("12b-jp1-right");
    matrix.click("Изменить назначение");
    matrix.click("JP1 19 / GPIO32");
    matrix.click("Добавить");
    matrix.click("Продолжить");
    matrix.click("Завершить");
    valid(matrix.app.config());
    assert((matrix.app.config().hardware["io"][0]["pins"][0] | 0) == 32);
}
static lv_obj_t *caption(Ui &ui, std::string_view text) {
    auto *o = find(ui.view().root(), [&](auto *v) {
        return lv_obj_check_type(v, &lv_label_class) && text == lv_label_get_text(v);
    });
    assert(o); return o;
}
static bool selected(Ui &ui, std::string_view text) {
    return lv_color_to_u32(lv_obj_get_style_bg_color(lv_obj_get_parent(caption(ui, text)), LV_PART_MAIN)) == lv_color_to_u32(lv_color_hex(0x60debd));
}
static lv_obj_t *binary(Ui &ui, std::string_view name) {
    auto *text = find(ui.view().root(), [&](auto *o) {
        return lv_obj_check_type(o, &lv_label_class) &&
               std::string_view(lv_label_get_text(o)).starts_with(std::string(name) + ": ");
    });
    assert(text);
    auto *row = lv_obj_get_parent(text);
    auto *toggle = find(row, [](auto *o) { return lv_obj_check_type(o, &lv_switch_class); });
    assert(toggle && lv_obj_get_height(row) == 48 && lv_obj_is_clickable(row));
    lv_area_t labelArea, switchArea;
    lv_obj_get_coords(text, &labelArea); lv_obj_get_coords(toggle, &switchArea);
    assert(labelArea.y1 >= switchArea.y1 && labelArea.y2 <= switchArea.y2);
    assert(labelArea.x2 < switchArea.x1); // One row, no text beneath the knob.
    return toggle;
}
static void checkBinary(Ui &ui, std::string_view name, bool value, std::string_view text) {
    assert(lv_obj_is_checked(binary(ui, name)) == value);
    caption(ui, std::string(name) + ": " + std::string(text));
}
static void flipBinary(Ui &ui, std::string_view name, bool knob = true) {
    auto *toggle = binary(ui, name); auto *row = lv_obj_get_parent(toggle);
    const bool before = lv_obj_is_checked(toggle), enabled = !lv_obj_is_disabled(row);
    lv_obj_scroll_to_view_recursive(row, LV_ANIM_OFF); ui.render();
    toggle = binary(ui, name); row = lv_obj_get_parent(toggle);
    lv_area_t area; lv_obj_get_coords(knob ? toggle : row, &area);
    // Use the left caption area for row presses, then test the knob independently.
    ui.point(knob ? (area.x1+area.x2)/2. : area.x1+40, (area.y1+area.y2)/2.);
    assert(lv_obj_is_checked(binary(ui, name)) == (enabled ? !before : before));
}
static void setBinary(Ui &ui, std::string_view name, bool value) {
    if (lv_obj_is_checked(binary(ui, name)) != value) flipBinary(ui, name);
    assert(lv_obj_is_checked(binary(ui, name)) == value);
}
static void setAntennas(Ui &ui, unsigned count) {
    auto *slider = find(ui.view().root(), [](auto *o) {
        return lv_obj_check_type(o, &lv_slider_class);
    });
    assert(slider && lv_slider_get_min_value(slider) == 1 && lv_slider_get_max_value(slider) == 32);
    lv_slider_set_value(slider, count, LV_ANIM_OFF);
    lv_obj_send_event(slider, LV_EVENT_VALUE_CHANGED, nullptr);
    ui.render();
    caption(ui, "Антенн: " + std::to_string(count));
}
void secondSwitchUi() {
    auto initial = emptyConfig();
    initial.layout.pages[0].cols = 5;
    initial.layout.pages[0].rows = 6;
    DeviceOptions tuner;
    tuner.kind = Kind::Tuner;
    tuner.backend = SetupBackend::Ldg;
    auto t = proposeDevice(initial, tuner, jc4880p4Profile());
    assert(t.error.empty());
    initial = std::move(t.config);
    assert(placeSetupWidget(initial, t.id, Kind::Tuner));
    DeviceOptions first;
    first.kind = Kind::Matrix;
    first.backend = SetupBackend::Gpio;
    first.antennas = 2;
    auto p = proposeDevice(initial, first, jc4880p4Profile());
    assert(p.error.empty());
    initial = std::move(p.config);
    assert(placeSetupWidget(initial, p.id, Kind::Matrix));
    initial.setup["completed"] = true;
    valid(initial);
    for (const char *backend : {"Реле на GPIO", "PCF8575", "PCA9685", "74HC595"}) {
        std::cout << "Second switch: " << backend << std::endl;
        Ui ui(initial);
        ui.view().addDevice();
        ui.render();
        ui.click("Переключатель антенн");
        if (std::string_view(backend) != "Реле на GPIO")
            ui.click("Расширитель портов");
        ui.click(backend);
        assert(ui.view().currentPage() == SetupView::Page::Parameters);
        for (unsigned count : {1u, 32u, 4u, 2u})
            setAntennas(ui, count);
        setBinary(ui,"Активный уровень реле",true);
        setBinary(ui,"Активный уровень реле",false);
        setBinary(ui,"TCI",true);
        setBinary(ui,"TCI",false);
        ui.click("Подключение");
        assert(ui.view().currentPage() == SetupView::Page::Pinout);
        ui.click("Добавить");
        ui.click("Продолжить");
        ui.click("Завершить");
        assert(ui.view().currentPage() == SetupView::Page::Hidden);
        assert(ui.app.config().devices.size() == 3);
        assert(ui.app.config().devices[0] == initial.devices[0]);
        assert(ui.app.config().devices[1] == initial.devices[1]);
        assert((ui.app.config().devices[2]["matrix"]["antennas"] | 0) == 2);
        assert(!ui.app.restartRequested());
        valid(ui.app.config());
        SetupPreviewFactory factory;
        Application reboot(ui.store, factory, 2);
        std::string error;
        assert(reboot.begin(0, error));
        assert(reboot.config().devices == ui.app.config().devices);
    }
}
void choiceLists() {
    Ui rotor;
    rotor.click("Пропустить");rotor.click("Поворотка");rotor.click("Yaesu");
    assert(selected(rotor, "G5500 / AZ + EL") && !selected(rotor, "G800 / AZ"));
    rotor.capture("25-model-g5500");
    rotor.click("G800 / AZ");
    assert(selected(rotor, "G800 / AZ") && !selected(rotor, "G5500 / AZ + EL"));
    rotor.click("G800 / AZ"); // Re-selecting never advances to another variant.
    assert(selected(rotor, "G800 / AZ"));
    rotor.capture("26-model-g800");
    rotor.click("Подключение");rotor.click("Добавить");rotor.click("Продолжить");rotor.click("Завершить");
    assert(rotor.app.config().devices[0]["axes"].size() == 1);

    Ui pwmUi;
    pwmUi.click("Пропустить");pwmUi.click("Поворотка");pwmUi.click("PWM");pwmUi.click("DIR + PWM");
    checkBinary(pwmUi,"PWM",false,"GPIO / LEDC");
    setBinary(pwmUi,"PWM",true);
    checkBinary(pwmUi,"PWM",true,"PCA9685");
    pwmUi.click("Адрес I2C (dec): 64");
    auto *area = find(pwmUi.view().root(), [](auto *o) { return lv_obj_check_type(o, &lv_textarea_class); });
    assert(area);lv_textarea_set_text(area,"65");pwmUi.click("Готово");
    setBinary(pwmUi,"PWM",true);caption(pwmUi, "Адрес I2C (dec): 65");
    pwmUi.capture("27-pwm-choices");

    Ui matrix;
    matrix.click("Пропустить");matrix.click("Переключатель антенн");matrix.click("Реле на GPIO");
    caption(matrix,"Антенн: 4");
    matrix.capture("28a-antenna-slider");
    auto *slider = find(matrix.view().root(), [](auto *o) { return lv_obj_check_type(o, &lv_slider_class); });
    assert(slider && lv_slider_get_value(slider) == 4);
    lv_area_t sliderArea; lv_obj_get_coords(slider, &sliderArea);
    for (unsigned count : {1u, 32u, 2u}) {
        matrix.point(sliderArea.x1 + std::lround((sliderArea.x2-sliderArea.x1)*double(count-1)/31), (sliderArea.y1+sliderArea.y2)/2.);
        assert(lv_slider_get_value(slider) == int(count));
        caption(matrix, "Антенн: " + std::to_string(count));
    }
    checkBinary(matrix,"Активный уровень реле",false,"HIGH");
    flipBinary(matrix,"Активный уровень реле",false);flipBinary(matrix,"Активный уровень реле");flipBinary(matrix,"Активный уровень реле");
    checkBinary(matrix,"Активный уровень реле",true,"LOW");
    setBinary(matrix,"PTT",true);
    checkBinary(matrix,"PTT",true,"Подключить");
    lv_area_t position;lv_obj_get_coords(caption(matrix,"PTT: Подключить"),&position);
    assert(position.y1>=80 && position.y2<390); // Selection retains the scrolled position.
    matrix.capture("28-matrix-interlocks");
    setBinary(matrix,"TX inhibit",true);checkBinary(matrix,"TX inhibit",true,"Подключить");
    setBinary(matrix,"TCI",true);caption(matrix,"Адрес TCI: ws://...");
    setBinary(matrix,"TCI",false);checkBinary(matrix,"TCI",false,"Нет");
    matrix.click("Подключение");matrix.click("Добавить");matrix.click("Продолжить");matrix.click("Завершить");
    auto cfg=matrix.app.config().devices[0]["matrix"];
    assert((cfg["antennas"]|0)==2 && (cfg["requirePtt"]|false) && (cfg["useInhibit"]|false));
    assert(!(cfg["requireTci"]|true));valid(matrix.app.config());

    Ui remote;
    remote.click("Пропустить");remote.click("Поворотка");remote.click("Поиск в сети");remote.click("Ввести вручную");
    assert(selected(remote,"Протокол: g5500") && !selected(remote,"Протокол: usc"));
    remote.click("Протокол: usc");assert(selected(remote,"Протокол: usc"));
    remote.click("Порт: 4535");
    area=find(remote.view().root(),[](auto *o){return lv_obj_check_type(o,&lv_textarea_class);});
    assert(area);lv_textarea_set_text(area,"12345");remote.click("Готово");remote.click("Протокол: usc");
    caption(remote,"Порт: 12345");remote.capture("29-remote-protocols");
    remote.click("Протокол: g5500");caption(remote,"Порт: 4534");

    Ui tuner;
    tuner.click("Пропустить");tuner.click("Тюнер");tuner.click("Поиск в сети");tuner.click("Ввести вручную");
    caption(tuner,"Протокол: ldg");caption(tuner,"Протокол: usc");
    checkBinary(tuner,"HTTPS",false,"Нет");flipBinary(tuner,"HTTPS");
    flipBinary(tuner,"HTTPS",false);flipBinary(tuner,"HTTPS");
    checkBinary(tuner,"HTTPS",true,"Да");
    tuner.capture("30-tuner-https");

    Ui tls;
    checkBinary(tls,"TLS",false,"Нет");
    setBinary(tls,"TLS",true);caption(tls,"Порт: 8883");
    flipBinary(tls,"TLS",false);flipBinary(tls,"TLS");flipBinary(tls,"TLS");
    checkBinary(tls,"TLS",false,"Нет");caption(tls,"Порт: 1883");
    tls.capture("30b-tls-switch");
    tls.click("Пароль: ...");checkBinary(tls,"Показать пароль",false,"Нет");
    area=find(tls.view().root(),[](auto *o){return lv_obj_check_type(o,&lv_textarea_class);});
    assert(area);lv_textarea_set_text(area,"simulated-key");lv_textarea_set_cursor_pos(area,3);
    flipBinary(tls,"Показать пароль");
    assert(area==find(tls.view().root(),[](auto *o){return lv_obj_check_type(o,&lv_textarea_class);}));
    assert(!lv_textarea_get_password_mode(area) && lv_textarea_get_cursor_pos(area)==3);
    assert(std::string_view(lv_textarea_get_text(area))=="simulated-key");
    tls.capture("30c-password-switch");
    flipBinary(tls,"Показать пароль",false);assert(lv_textarea_get_password_mode(area));

    Ui input;
    input.click("Пропустить");input.click("Поворотка");input.click("Имитация");
    input.click("Подключение");input.click("Добавить");input.click("Продолжить");input.click("SIM [rotor1]");
    for(auto name:{"Кнопки","Джойстик","Кнопка джойстика STOP"})binary(input,name);
    caption(input,"Входы кнопок: GPIO");caption(input,"Входы кнопок: PCF8575 (новый)");
    setBinary(input,"Джойстик",true);setBinary(input,"Кнопка джойстика STOP",true);
    input.click("Входы кнопок: PCF8575 (новый)");
    input.capture("31-input-choices");input.click("Подключение");input.click("Действия / оси");
    for(auto action:{"stop","az-","az+","preset","mode","el-","el+"})caption(input,std::string("Кнопка 1: ")+action);
    input.click("Кнопка 1: preset");input.click("4");input.click("Кнопка 1: preset");
    assert(selected(input,"Кнопка 1: preset") && selected(input,"4"));
    input.capture("32-button-action-choices");
    flipBinary(input,"Инверсия X");flipBinary(input,"Инверсия X",false);flipBinary(input,"Инверсия X");
    setBinary(input,"Оси",true);
    checkBinary(input,"Инверсия X",true,"ON");checkBinary(input,"Оси",true,"X -> EL / Y -> AZ");
    input.capture("33-joystick-choices");
    input.click("Назад");input.click("Добавить");input.click("Завершить");
    auto profile=input.app.config().controls[0];
    assert(std::string_view(profile["buttons"][0]["action"]|"")=="preset" && (profile["buttons"][0]["index"]|0)==3);
    assert((profile["joystick"]["invertX"]|false) && (profile["joystick"]["swap"]|false));
    valid(input.app.config());
    Ui disabled;
    disabled.click("Пропустить");disabled.click("Тюнер");disabled.click("Имитация");
    disabled.click("Подключение");disabled.click("Добавить");disabled.click("Продолжить");disabled.click("SIM [tuner1]");
    assert(lv_obj_is_disabled(binary(disabled,"Джойстик")));
    flipBinary(disabled,"Джойстик");flipBinary(disabled,"Джойстик",false);
    disabled.capture("33b-disabled-joystick");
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
    input.click("Входы кнопок: PCF8575 (новый)");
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
    setBinary(pwmView,"PWM",true);
    pwmView.click("Подключение");
    pwmView.capture("24-pwm-pca9685");
    pwmView.click("AZ RPWM / rotor1_pwm / 0");
    pwmView.capture("44-pca9685-pin6");caption(pwmView,"6 LED0");assert(lv_obj_get_height(caption(pwmView,"25 EXTCLK"))<=18);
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
void remoteReadd() {
    for (const auto &[protocol, transport] :
         {std::pair{"g5500", SearchTransport::Udp},
          std::pair{"g5500", SearchTransport::Mqtt},
          std::pair{"ldg", SearchTransport::Udp},
          std::pair{"ldg", SearchTransport::Mqtt},
          std::pair{"usc", SearchTransport::Udp}}) {
        DiscoveredDevice found;
        found.protocol = protocol;
        found.transport = transport;
        found.kind = std::string_view(protocol) == "ldg" ? Kind::Tuner : Kind::Rotator;
        found.host = "192.168.3.235";
        found.port = found.kind == Kind::Tuner ? 80 : 4534;
        found.node = "212091161817876";
        found.remoteDevice = "rotor";
        found.topic = "shack/tuner";
        auto first = proposeRemote(emptyConfig(), found, "0123456789abcdef", "user", "secret");
        valid(first.config);
        auto orphan = first.config;
        orphan.devices.to<JsonArray>();
        std::string retained;
        serializeJson(orphan.network["peers"], retained);
        // A different endpoint also needs a distinct peer; the old one may be shared.
        if (std::string_view(protocol) == "usc") found.host = "192.168.3.236";
        Store store;
        SetupPreviewFactory factory;
        Application app(store, factory, 100);
        store.values["good"] = encodeConfig(orphan);
        std::string error;
        assert(app.begin(0, error));
        SetupCoordinator setup(app);
        setup.begin();
        auto again = proposeRemote(setup.draft(), found, "0123456789abcdef", "user", "secret");
        if (!setup.accept(std::move(again), error)) {
            std::cerr << "Re-add " << protocol << ": " << error << "\n";
            assert(false);
        }
        assert(setup.finish(1, error));
        valid(app.config());
        assert(app.config().devices.size() == 1);
        assert(app.config().layout.pages[0].widgets.size() == 1);
        assert(app.config().network["peers"].size() == 2);
        JsonDocument expected;
        deserializeJson(expected, retained);
        std::string previous, current;
        serializeJson(expected[0], previous);
        serializeJson(app.config().network["peers"][0], current);
        assert(previous == current);
        assert(std::string(app.config().devices[0]["peer"] | "") !=
               std::string(app.config().network["peers"][0]["id"] | ""));
        assert(std::string(app.config().devices[0]["id"] | "") == first.id);
        Application reboot(store, factory, 101);
        assert(reboot.begin(2, error));
        valid(reboot.config());
        assert(encodeConfig(reboot.config()) == encodeConfig(app.config()));
    }
    Ui ui;
    auto orphan = emptyConfig();
    auto peer = orphan.network["peers"].to<JsonArray>().add<JsonObject>();
    peer["id"] = "rotor1_peer";
    peer["protocol"] = "g5500";
    peer["transport"] = "udp";
    peer["host"] = "192.168.3.235";
    peer["port"] = 4534;
    std::string error;
    assert(ui.app.saveSetup(orphan, ui.app.config().revision, ui.now, error));
    ui.view().addDevice();
    ui.render();
    ui.click("Поворотка");
    ui.click("Поиск в сети");
    ui.advance(1000);
    ui.click("G5500 (SIM) / g5500 / 192.168.1.90\nПоворотка / Доступно");
    ui.click("Добавить");
    assert(ui.view().currentPage() == SetupView::Page::Added);
    ui.click("Продолжить");
    ui.click("Завершить");
    assert(ui.app.config().devices.size() == 1);
    valid(ui.app.config());
}
void deviceRemoval() {
    DeviceOptions options;
    options.kind = Kind::Matrix;
    options.backend = SetupBackend::Pcf8575;
    options.address = 32;
    auto one = proposeDevice(emptyConfig(), options, jc4880p4Profile());
    assert(one.error.empty());
    auto c = proposeInputs(one.config, one.id, true, false, false, jc4880p4Profile()).config;
    options.address = 33;
    auto two = proposeDevice(c, options, jc4880p4Profile());
    c = two.config;
    assert(placeSetupWidget(c, one.id, Kind::Matrix));
    assert(placeSetupWidget(c, two.id, Kind::Matrix));
    for (auto id : {one.id, two.id}) {
        auto rule = c.automation.as<JsonArray>();
        if (rule.isNull()) rule = c.automation.to<JsonArray>();
        auto r = rule.add<JsonObject>();
        r["device"] = id; r["input"] = 0; r["antenna"] = 0;
        r["fromHz"] = uint64_t(7000000); r["toHz"] = uint64_t(7200000);
    }
    c.network["wifiPassword"] = "preserve-wifi-secret";
    valid(c);
    auto initial = encodeConfig(c);
    std::string error;
    assert(!removeDevice(c, "missing", error));
    assert(error == "device_not_found" && encodeConfig(c) == initial);
    auto allIo = c.hardware["io"].size();
    assert(removeDevice(c, one.id, error));
    valid(c);
    assert(c.devices.size() == 1 && std::string(c.devices[0]["id"] | "") == two.id);
    assert(c.controls.size() == 0 && c.automation.size() == 1);
    assert(c.layout.pages[0].widgets.size() == 1);
    assert(c.hardware["io"].size() == allIo - 2); // Matrix and its GPIO buttons.
    assert(c.hardware["buses"].size() == 1); // The second matrix shares I2C.
    assert(removeDevice(c, two.id, error));
    valid(c);
    assert(c.devices.size() == 0 && c.hardware["io"].size() == 0);
    assert(c.hardware["buses"].size() == 0 && c.automation.size() == 0);
    assert(c.layout.pages[0].widgets.empty());

    // Shared I/O remains intact even when its creator is removed.
    c = two.config;
    auto shared = c.devices[0]["outputs"][0]["device"].as<std::string>();
    for (unsigned i = 0; i < 4; ++i) {
        c.devices[1]["outputs"][i]["device"] = shared;
        c.devices[1]["outputs"][i]["channel"] = i + 4;
        c.hardware["io"][0]["outputs"][i + 4] = true;
        c.hardware["io"][0]["safe"][i + 4] = false;
    }
    c.hardware["io"].as<JsonArray>().remove(c.hardware["io"].size() - 1);
    valid(c);
    auto sharedResources = c.hardware;
    assert(removeDevice(c, one.id, error));
    valid(c);
    assert(c.hardware["io"].size() == 1 && c.hardware["buses"].size() == 1);
    assert(c.hardware["io"][0] == sharedResources["io"][0]);

    // Shared remote connections survive until their final device is removed.
    DiscoveredDevice found;
    found.protocol = "usc"; found.node = "shared-node";
    found.transport = SearchTransport::Mqtt; found.remoteDevice = "rotor";
    auto rotor = proposeRemote(emptyConfig(), found, "", "", "");
    found.kind = Kind::Tuner; found.remoteDevice = "tuner";
    auto tuner = proposeRemote(rotor.config, found, "", "", "");
    c = tuner.config;
    c.network["peers"][0]["key"] = "shared-peer-secret";
    valid(c);
    assert(removeDevice(c, rotor.id, error));
    valid(c);
    assert(c.network["peers"].size() == 1);
    assert(std::string(c.network["peers"][0]["key"] | "") == "shared-peer-secret");
    assert(removeDevice(c, tuner.id, error));
    assert(c.network["peers"].size() == 0);

    // Preview is revision-checked, redacted and does not apply or stop anything.
    assert(decodeConfig(initial, c, error));
    Store store;
    SetupPreviewFactory factory;
    Application app(store, factory, 200);
    store.values["good"] = initial;
    assert(app.begin(0, error));
    unsigned changes = 0;
    app.beforeChange([&](Millis) { ++changes; });
    auto previewRequest = [&](uint32_t revision) {
        JsonDocument d;
        d["expectedRevision"] = revision; d["device"] = one.id;
        std::string body; serializeJson(d, body);
        return app.request("POST", "/api/v1/config/preview-remove-device", body, 1);
    };
    assert(previewRequest(c.revision + 1).status == 409);
    auto preview = previewRequest(c.revision);
    assert(preview.status == 200 && changes == 0);
    assert(encodeConfig(app.config()) == initial);
    JsonDocument next;
    assert(!deserializeJson(next, preview.body));
    assert(next["network"]["wifiPassword"].isNull());
    JsonDocument request;
    request["expectedRevision"] = c.revision;
    request["config"].set(next);
    std::string body; serializeJson(request, body);
    assert(app.request("POST", "/api/v1/config/stage", body, 2).status == 200);
    assert(std::string(app.config().network["wifiPassword"] | "") == "preserve-wifi-secret");
    assert(app.request("POST", "/api/v1/config/rollback", "{}", 3).status == 200);
    assert(app.config().devices.size() == 2);
    request["expectedRevision"] = app.config().revision;
    serializeJson(request, body = "");
    assert(app.request("POST", "/api/v1/config/stage", body, 4).status == 200);
    assert(app.request("POST", "/api/v1/config/confirm",
                       "{\"revision\":" + std::to_string(app.config().revision) + "}", 5).status == 200);
    Application reboot(store, factory, 201);
    assert(reboot.begin(6, error));
    assert(reboot.config().devices.size() == 1);
    valid(reboot.config());

    Ui ui;
    ui.click("Пропустить"); ui.click("Поворотка"); ui.click("Имитация");
    ui.click("Подключение"); ui.click("Добавить");
    ui.click("Продолжить"); ui.click("Завершить");
    ui.view().openMenu(); ui.render();
    ui.click("Удалить устройство");
    ui.capture("34-remove-list");
    ui.click("SIM [rotor1]");
    ui.capture("35-remove-confirm");
    ui.click("Назад");
    assert(ui.app.config().devices.size() == 1);
    ui.click("SIM [rotor1]"); ui.click("Удалить");
    assert(ui.app.config().devices.size() == 0);
    assert(ui.view().currentPage() == SetupView::Page::Dashboard);
    ui.view().language(false); ui.view().openMenu(); ui.render();
    ui.click("Remove a device");
    ui.capture("36-remove-empty-en");
    ui.click("Back");
    assert(!ui.app.setupEditing());
}
void liveDeviceChanges() {
    struct BoundFactory : SimulationFactory {
        Configuration applied;
        bool failNext = false;
        bool liveReconfigure() const override { return false; }
        bool liveReconfigure(const Configuration &next) const override {
            return devicesCanApplyLive(applied, next);
        }
        bool prepare(const Configuration &c, std::string &error) override {
            if (failNext) { failNext = false; error = "test_prepare"; return false; }
            applied = c;
            return true;
        }
    } factory;
    Store store;
    auto initial = demoConfiguration();
    store.values["good"] = encodeConfig(initial);
    Application app(store, factory, 300);
    std::string error;
    assert(app.begin(0, error));
    auto add = [&](bool prepareFail, bool confirmFail) {
        auto next = app.config();
        auto d = next.devices.as<JsonArray>().add<JsonObject>();
        d["id"] = "extra"; d["kind"] = "rotator"; d["driver"] = "simulation";
        factory.failNext = prepareFail; store.failGood = confirmFail;
        return app.saveSetup(next, app.config().revision, 1, error);
    };
    assert(!add(true, false));
    assert(error == "test_prepare" && app.config().devices.size() == initial.devices.size());
    assert(app.runtime().snapshots(1).size() == initial.devices.size());
    assert(!add(false, true));
    assert(error == "storage_verify" && app.config().devices.size() == initial.devices.size());
    assert(app.runtime().snapshots(1).size() == initial.devices.size());
    assert(store.values["good"] == encodeConfig(initial));
    store.failGood = false;
    auto oldEpoch = app.runtime().find("rotor")->snapshot(1).epoch;
    assert(add(false, false));
    assert(!app.restartRequested());
    assert(app.runtime().find("extra"));
    assert(app.runtime().find("rotor")->snapshot(2).epoch != oldEpoch);
    assert(!std::string(app.state(2)).empty());
    auto next = app.config();
    next.network["udpPort"] = 4567;
    assert(!devicesCanApplyLive(app.config(), next));
    assert(app.saveSetup(next, app.config().revision, 3, error));
    assert(app.restartRequested());
    auto local = app.config();
    local.devices[0]["driver"] = "local";
    assert(devicesCanApplyLive(app.config(), local));
    local.devices[0]["driver"] = "g5500_hud";
    assert(!devicesCanApplyLive(app.config(), local));
}
void emptyWorkspaceNavigation() {
    Ui ui;
    ui.click("Пропустить"); ui.click("Поворотка"); ui.click("Имитация");
    ui.click("Подключение"); ui.click("Добавить");
    ui.click("Продолжить"); ui.click("Завершить");
    assert(!ui.view().visible());
    auto next = ui.app.config();
    std::string error;
    assert(removeDevice(next, "rotor1", error));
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
    assert(ui.app.config().devices.size() == 1);
}
void languageSettings() {
    Ui ui;
    ui.click("Пропустить"); ui.click("Завершить");
    ui.click("EN");
    assert(std::string_view(ui.app.config().setup["language"] | "") == "en");
    assert(!ui.screen->wifiView()->russian());
    ui.capture("38-controller-en");
    ui.click("Settings");
    ui.capture("39-settings-en");
    ui.click("RU");
    assert(std::string_view(ui.app.config().setup["language"] | "") == "ru");
    ui.capture("40-settings-ru");
    ui.click("Добавить устройство");
    auto revision = ui.app.config().revision;
    ui.click("EN");
    assert(ui.app.config().revision == revision); // Wizard changes remain in its draft.
    ui.click("Rotator"); ui.click("Simulation"); ui.click("Wiring");
    ui.click("Add"); ui.click("Continue"); ui.click("Finish");
    assert(std::string_view(ui.app.config().setup["language"] | "") == "en");
    assert(ui.app.config().devices.size() == 1);
    ui.view().openMenu(); ui.render();
    ui.click("Wi-Fi");
    ui.point(671, 35); // RU, using the actual Wi-Fi header geometry.
    assert(ui.screen->wifiView()->russian());
    assert(std::string_view(ui.app.config().setup["language"] | "") == "ru");
    ui.screen->wifiView()->hide(); ui.view().openMenu(); ui.render();
    ui.click("Основной экран");
    assert(!ui.view().visible());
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
void nativeEditors() {
    Ui ui;
    ui.click("Пропустить");ui.click("Поворотка");ui.click("Имитация");ui.click("Подключение");ui.click("Добавить");
    assert(ui.view().currentPage()==SetupView::Page::Added);
    auto *add=caption(ui,"Добавить");
    assert(lv_color_to_u32(lv_obj_get_style_bg_color(lv_obj_get_parent(add),LV_PART_MAIN))==lv_color_to_u32(lv_color_hex(0x60debd)));
    ui.click("Нет");ui.click("Завершить");
    ui.view().openMenu();ui.render();ui.click("Настроить устройство");ui.click("SIM [rotor1]");ui.click("Устройство");ui.click("Имя: SIM");
    auto *area=find(ui.view().root(),[](auto *o){return lv_obj_check_type(o,&lv_textarea_class);});assert(area);
    lv_textarea_set_text(area,"Renamed");lv_obj_send_event(area,LV_EVENT_VALUE_CHANGED,nullptr);
    ui.click("Готово");ui.click("Сохранить");
    assert(std::string_view(ui.app.config().devices[0]["label"]|"")=="Renamed");
    const auto before=ui.app.config().layout;
    ui.view().openMenu();ui.render();ui.click("Раскладка экрана");ui.click("Добавить виджет");ui.click("Renamed [rotor1]");
    ui.click("Value / 1x1");ui.click("el");ui.click("Сохранить");
    assert(ui.app.config().layout.pages[0].widgets.size()==before.pages[0].widgets.size()+1);
    assert(ui.app.config().layout.pages[0].widgets.back().parameter=="el");
    auto saved=encodeConfig(ui.app.config());
    ui.view().openMenu();ui.render();ui.click("Раскладка экрана");ui.click("Добавить страницу");ui.click("Отмена");
    assert(encodeConfig(ui.app.config())==saved && !ui.app.setupEditing());
    ui.view().faults("axis_stall · network_timeout");ui.view().openFaults();ui.render();
    assert(find(ui.view().root(),[](auto *o){return lv_obj_check_type(o,&lv_label_class)&&std::string_view(lv_label_get_text(o)).find("axis_stall")!=std::string_view::npos;}));
    ui.click("Закрыть");assert(ui.view().currentPage()==SetupView::Page::Hidden);
}
void nativePeripheralEditors() {
    auto config=demoConfiguration();config.setup["completed"]=true;
    auto proposal=proposeInputs(config,"rotor",false,false,true,jc4880p4Profile(),"",true);assert(proposal.error.empty());
    Ui ui(proposal.config);ui.view().openMenu();ui.render();ui.click("Органы ввода");
    const std::string label=std::string(ui.app.config().controls[0]["id"]|"")+" / rotor";ui.click(label.c_str());
    ui.capture("41-encoder-editor");ui.click("Шаг (градусы): 5.000000");ui.click("Сохранить");
    assert(ui.app.config().controls[0]["encoder"]["step"]==5.);
    ui.view().openMenu();ui.render();ui.click("Яркость экрана");ui.capture("42-brightness-editor");
    const auto available=freePins(jc4880p4Profile(),ui.app.config(),PinRole::Analog);assert(!available.empty());
    const auto banks=ui.app.config().hardware["io"].size();const std::string add="Добавить ADC GPIO "+std::to_string(available.front());ui.click(add.c_str());
    setBinary(ui,"Автоматическая яркость",true);ui.capture("43-brightness-sensor");ui.click("Сохранить");
    assert(ui.app.config().setup["backlight"]["automatic"]==true);assert(ui.app.config().hardware["io"].size()==banks+1);
}
void individualButtonsUi() {
    auto c=demoConfiguration();c.setup["completed"]=true;std::string error;const auto chip=addButtonExpander(c,error);assert(!chip.empty());
    Ui u(c);u.view().openMenu();u.render();u.click("Органы ввода");u.click((chip+" / I2C 32").c_str());u.click("I2C 33");u.capture("47-expander-address");u.click("Назад");u.click("Добавить кнопку");u.click((std::string(c.devices[0]["label"]|"")+" [rotor]").c_str());
    assert(u.view().currentPage()==SetupView::Page::ButtonEdit);u.click("Действие: az+");u.capture("44-individual-button");
    u.click(("Канал: "+chip+" / 0").c_str());u.capture("45-digital-picker");u.click((chip+" / CH 3").c_str());
    u.click("Назад");u.click("Сохранить");valid(u.app.config());assert(u.app.config().controls[0]["buttons"][0]["action"]=="az+");assert(u.app.config().controls[0]["buttons"][0]["channel"]["channel"]==3);
    DeviceOptions o;o.kind=Kind::Matrix;o.backend=SetupBackend::Pcf8575;o.antennas=2;o.ptt=true;o.inhibit=true;o.pttIo="relay";o.inhibitIo="relay";
    o.label="Matrix test";o.address=33;auto p=proposeDevice(c,o,jc4880p4Profile());assert(p.error.empty());valid(p.config);Ui matrix(p.config);matrix.view().openMenu();matrix.render();matrix.click("Настроить устройство");matrix.click(("Matrix test ["+p.id+"]").c_str());matrix.click("PTT / запрет TX");matrix.capture("46-matrix-signals");
}
int main(int argc, char **argv) {
    if(argc==2 && std::string_view(argv[1])=="--digital") {individualButtonsUi();std::cout<<"Individual button and matrix signal editors passed\n";return 0;}
    if (argc == 2 && std::string_view(argv[1]) == "--second-switch") {
        secondSwitchUi();
        std::cout << "Second antenna switch setup and persistence passed\n";
        return 0;
    }
    secondSwitchUi();
    individualButtonsUi();
    nativeEditors();
    nativePeripheralEditors();
    languageSettings();
    languagePersistence();
    emptyWorkspaceNavigation();
    if (argc == 2 && std::string_view(argv[1]) == "--home-language") {
        std::cout << "Empty workspace routing, language geometry and persistence passed\n";
        return 0;
    }
    liveDeviceChanges();
    deviceRemoval();
    remoteReadd();
    templates();
    optionalMatrixSafety();
    defaultWidgets();
    layoutAndPersistence();
    pwm();
    inputs();
    ui();
    discoveryCodecs();
    joystickInput();
    moreUi();
    choiceLists();
    moreChecks();
    std::cout << "Setup templates, JP1, safety policies, PWM, inputs, persistence and LVGL flows "
                 "passed\n";
}
