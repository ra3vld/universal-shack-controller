#include "usc/screen.hpp"
#include "usc/wifi_view.hpp"
#include <cassert>
#include <iostream>
#include <map>
#include <set>
#include <filesystem>
#include <fstream>
#include <cstdlib>
using namespace usc;
struct Storage : ConfigStorage {
    std::map<std::string, std::string> records;
    bool read(std::string_view key, std::string &out) override {
        auto i = records.find(std::string(key));
        if (i == records.end())
            return false;
        out = i->second;
        return true;
    }
    bool write(std::string_view key, std::string_view value) override {
        records[std::string(key)] = value;
        return true;
    }
    bool remove(std::string_view key) override {
        records.erase(std::string(key));
        return true;
    }
};
struct LiveWifi : WifiService {
    WifiStatus current;
    WifiStatus status() const override { return current; }
    bool scan(std::string &) override { return false; }
    bool connect(const WifiSettings &, std::string &) override { return false; }
    void cancel() override {}
    bool keep(const std::function<bool(std::string &)> &, std::string &) override { return false; }
};
struct FaultDevice : Device {
    std::string fault = "overcurrent";
    Snapshot snapshot(Millis) const override {
        Snapshot s;
        s.id = "fault-fixture"; s.label = "Aux"; s.connected = true; s.ageMs = 0; s.fault = fault;
        return s;
    }
    Reply command(const Command &, Millis) override { return {}; }
    void tick(Millis) override {}
    void shutdown(Millis) override {}
};
static bool visibleText(lv_obj_t *root, std::string_view text) {
    if (lv_obj_is_hidden(root)) return false;
    if (lv_obj_check_type(root, &lv_label_class) &&
        std::string_view(lv_label_get_text(root)).find(text) != std::string_view::npos) return true;
    for (unsigned i = 0; i < lv_obj_get_child_count(root); ++i)
        if (visibleText(lv_obj_get_child(root, i), text)) return true;
    return false;
}
static lv_obj_t *visibleLabel(lv_obj_t *root, std::string_view text) {
    if (lv_obj_is_hidden(root)) return nullptr;
    if (lv_obj_check_type(root, &lv_label_class) && text == lv_label_get_text(root)) return root;
    for (unsigned i = 0; i < lv_obj_get_child_count(root); ++i)
        if (auto *found = visibleLabel(lv_obj_get_child(root, i), text)) return found;
    return nullptr;
}
static void capture(const Screen &screen, const char *name) {
    const char *directory = std::getenv("USC_STATUS_CAPTURE");
    if (!directory) return;
    std::filesystem::create_directories(directory);
    std::ofstream f(std::filesystem::path(directory) / (std::string(name) + ".ppm"), std::ios::binary);
    f << "P6\n" << screen.width() << ' ' << screen.height() << "\n255\n";
    for (auto p : screen.pixels()) {
        const char rgb[] = {char(((p >> 11) & 31) * 255 / 31),
                            char(((p >> 5) & 63) * 255 / 63), char((p & 31) * 255 / 31)};
        f.write(rgb, 3);
    }
}
static void statusLine() {
    Storage saved;
    auto config = demoConfiguration();
    config.network["wifiSsid"] = "Home";
    saved.write("good", encodeConfig(config));
    SimulationFactory simulated;
    Application app(saved, simulated, 90);
    std::string error;
    assert(app.begin(0, error));
    LiveWifi wifi;
    wifi.current.connected = true;
    wifi.current.ip = "192.168.1.87";
    Screen screen(app);
    auto *footer = lv_display_get_screen_active(lv_display_get_default());
    screen.attachWifi(wifi);
    screen.diagnostics({"192.168.4.1", "", 224 * 1024, 28 * 1024 * 1024});
    app.tick(1);
    screen.render(1);
    assert(visibleText(footer, "IP 192.168.1.87 AP 192.168.4.1"));
    assert(visibleText(footer, "RAM 224K PSRAM 28.0M"));
    assert(visibleText(footer, "Ошибок нет"));
    capture(screen, "dashboard-ru");
    // System telemetry must stay out of the full rotor, even after warning timers expire.
    // Диагностика не возвращается в большой виджет после выдержки предупреждений.
    app.tick(6000);
    screen.render(6000);
    for (auto *d = lv_display_get_next(nullptr); d; d = lv_display_get_next(d)) {
        if (lv_display_get_horizontal_resolution(d) != 480) continue;
        auto *root = lv_display_get_screen_active(d);
        assert(!visibleText(root, "IP:"));
        assert(!visibleText(root, "Heap:"));
        assert(!visibleText(root, LV_SYMBOL_WIFI));
        assert(!visibleText(root, "MQTT"));
    }
    auto fault = std::make_unique<FaultDevice>();
    auto *faultState = fault.get();
    assert(app.runtime().add(std::move(fault)));
    wifi.current.connected = false; // Retained old address must not be presented as current.
    wifi.current.error = "wifi_auth";
    screen.diagnostics({"192.168.4.1", "", 0, 27 * 1024 * 1024});
    auto previous = screen.pixels();
    screen.render(6020);
    assert(screen.pixels() != previous);
    assert(visibleText(footer, "IP - AP 192.168.4.1"));
    assert(!visibleText(footer, "192.168.1.87"));
    assert(visibleText(footer, "RAM 0K PSRAM 27.0M"));
    assert(visibleText(footer, "wifi_auth"));
    assert(visibleText(footer, "Aux: overcurrent"));
    capture(screen, "dashboard-errors");
    faultState->fault.clear();
    wifi.current.connected = true;
    wifi.current.ip = "10.0.0.42";
    wifi.current.error.clear();
    screen.wifiView()->language(false);
    screen.render(6040);
    assert(visibleText(footer, "10.0.0.42"));
    assert(visibleText(footer, "No errors"));
    assert(!visibleText(footer, "overcurrent"));
    capture(screen, "dashboard-en");
    // Only the visible Settings field opens setup; the diagnostic fields cannot drive a motor.
    // Настройки открываются по своему полю; касания диагностики не запускают привод.
    screen.touch({true, true, {400, 468}, 6050, 0});
    screen.touch({true, false, {400, 468}, 6060, 0});
    assert(!screen.wifiView()->visible());
    screen.touch({true, true, {720, 468}, 6070, 0});
    screen.touch({true, false, {720, 468}, 6080, 0});
    assert(screen.wifiView()->visible());
    for (const auto &s : app.runtime().snapshots(6080)) assert(!s.busy);
    // The same rail and hit target scale with the screen.
    // Строка и область касания масштабируются вместе с экраном.
    Screen small(app, 400, 240);
    small.attachWifi(wifi);
    small.diagnostics({"192.168.4.1", "", 224 * 1024, 28 * 1024 * 1024});
    small.render(6100);
    capture(small, "dashboard-small");
    small.touch({true, true, {360, 228}, 6110, 0});
    small.touch({true, false, {360, 228}, 6120, 0});
    assert(small.wifiView()->visible());
}
static void directTouch() {
    Storage saved;
    saved.write("good", encodeConfig(demoConfiguration()));
    SimulationFactory factory;
    Application app(saved, factory, 120);
    std::string error;
    assert(app.begin(0, error));
    Screen screen(app);
    app.tick(1);
    screen.render(1);
    auto *rotor = app.runtime().find("rotor");
    assert(rotor && rotor->snapshot(1).mode == "manual");
    // The ring goes through the actual Screen -> Runtime -> Rotator adapter.
    // Касание шкалы проходит через настоящий Screen -> Runtime -> Rotator.
    screen.touch({true, true, {460, 240}, 10, 0});
    auto target = rotor->snapshot(10);
    assert(target.targetAz == 90 && target.busy && target.mode == "manual");
    screen.touch({true, true, {395, 395}, 20, 0});
    assert(rotor->snapshot(20).targetAz == 135);
    screen.touch({true, false, {395, 395}, 30, 0});
    app.tick(40);
    screen.render(40);
    assert(rotor->snapshot(40).busy); // Absolute target motion continues after finger-up.
    capture(screen, "finger-target-moving");
    lv_obj_t *mode = nullptr, *stop = nullptr;
    for (auto *d = lv_display_get_next(nullptr); d; d = lv_display_get_next(d)) {
        if (lv_display_get_horizontal_resolution(d) != 480) continue;
        auto *root = lv_display_get_screen_active(d);
        if (auto *label = visibleLabel(root, "РУЧНОЙ")) {
            mode = lv_obj_get_parent(label);
            if (auto *label = visibleLabel(root, "СТОП")) stop = lv_obj_get_parent(label);
            break;
        }
    }
    assert(mode && stop);
    lv_area_t modeArea, stopArea;
    lv_obj_get_coords(mode, &modeArea);
    lv_obj_get_coords(stop, &stopArea);
    assert(modeArea.x1 <= 16 && modeArea.y1 >= 390 && modeArea.y2 < 456);
    assert(modeArea.x2 < stopArea.x1);
    // A fresh press on the rendered STOP remains immediate.
    const Point stopPoint{(stopArea.x1 + stopArea.x2) / 2., (stopArea.y1 + stopArea.y2) / 2.};
    screen.touch({true, true, stopPoint, 50, 0});
    assert(!rotor->snapshot(50).busy);
    screen.touch({true, false, stopPoint, 60, 0});
    app.tick(70);
    screen.render(70);
    const Point modePoint{(modeArea.x1 + modeArea.x2) / 2., (modeArea.y1 + modeArea.y2) / 2.};
    screen.touch({true, true, modePoint, 80, 0});
    assert(rotor->snapshot(80).mode == "auto");
    screen.touch({true, false, modePoint, 90, 0});
    screen.render(95);
    capture(screen, "mode-bottom-auto");
    screen.touch({true, true, {460, 240}, 100, 0});
    assert(rotor->snapshot(100).targetAz == 90 && rotor->snapshot(100).busy);
    screen.touch({true, false, {460, 240}, 110, 0});
    app.tick(120);
    screen.render(120);
    screen.touch({true, true, stopPoint, 130, 0});
    assert(!rotor->snapshot(130).busy);
    screen.touch({true, false, stopPoint, 140, 0});
    screen.touch({true, true, modePoint, 150, 0});
    assert(rotor->snapshot(150).mode == "manual");
    screen.touch({true, false, modePoint, 160, 0});
    app.tick(170);
    screen.render(170);
    capture(screen, "mode-bottom-idle");
    auto *root = lv_obj_get_parent(mode);
    assert(!visibleText(root, "ЕХАТЬ"));
    auto *axis = visibleLabel(root, "АЗИМУТ · AZ");
    assert(axis);
    lv_area_t axisArea;
    lv_obj_get_coords(axis, &axisArea);
    const Point axisPoint{(axisArea.x1 + axisArea.x2) / 2., (axisArea.y1 + axisArea.y2) / 2.};
    screen.touch({true, true, axisPoint, 180, 0});
    screen.touch({true, false, axisPoint, 190, 0});
    app.tick(200);
    screen.render(200);
    assert(visibleText(root, "ЭЛЕВАЦИЯ · EL"));
    const auto otherAxis = rotor->snapshot(200).az;
    screen.touch({true, true, {20, 240}, 210, 0}); // 270 degrees clamps to the elevation limit.
    assert(rotor->snapshot(210).targetEl == 180 && rotor->snapshot(210).targetAz == otherAxis);
    assert(rotor->snapshot(210).busy);
    screen.touch({true, false, {20, 240}, 220, 0});
    app.tick(230);
    screen.render(230);
    assert(!visibleText(root, "ЕХАТЬ"));
    capture(screen, "finger-elevation-moving");
    screen.touch({true, true, stopPoint, 240, 0});
    assert(!rotor->snapshot(240).busy);
    screen.touch({true, false, stopPoint, 250, 0});
    // Stale feedback cannot start a fresh target.
    // Устаревшие данные не разрешают новую цель.
    auto before = rotor->snapshot(250).targetEl;
    screen.touch({true, true, {460, 240}, 1400, 0});
    screen.touch({true, false, {460, 240}, 1410, 0});
    assert(rotor->snapshot(1410).targetEl == before && !rotor->snapshot(1410).busy);
    // Fresh screen data also cannot bypass a controller configuration lock.
    // Свежие данные экрана не обходят блокировку конфигурации контроллера.
    SimulationFactory guardedFactory;
    Application guarded(saved, guardedFactory, 130);
    assert(guarded.begin(0, error));
    guarded.tick(1);
    auto *guardedRotor = guarded.runtime().find("rotor");
    guardedRotor->localRotator()->core().configurationLocked = true;
    Screen locked(guarded);
    locked.render(1);
    const auto sequence = guardedRotor->snapshot(1).sequence;
    locked.touch({true, true, {460, 240}, 10, 0});
    locked.touch({true, false, {460, 240}, 20, 0});
    assert(guardedRotor->snapshot(20).sequence == sequence + 1);
    assert(!std::isfinite(guardedRotor->snapshot(20).targetAz) && !guardedRotor->snapshot(20).busy);
}
int main() {
    Storage storage;
    storage.write("good", encodeConfig(demoConfiguration()));
    SimulationFactory factory;
    Application app(storage, factory, 0xfffffff012345678ull);
    std::string error;
    assert(app.begin(0, error));
    Screen screen(app);
    app.tick(1);
    screen.render(1);
    std::set<uint16_t> colors(screen.pixels().begin(), screen.pixels().end());
    assert(colors.size() > 100);
    // Original G5500 geometry: right arrow, 480x480 inside the 3x3 allocation.
    screen.touch({true, true, {335, 250}, 10, 0});
    for (unsigned t = 20; t <= 100; t += 20) {
        app.tick(t);
        screen.touch({true, true, {335, 250}, t, 0});
    }
    assert(app.runtime().find("rotor")->snapshot(100).busy);
    // A different input source must not release the physical touch.
    screen.touch({true, false, {0, 0}, 110, 1});
    app.tick(120);
    assert(app.runtime().find("rotor")->snapshot(120).busy);
    screen.touch({true, false, {335, 250}, 130, 0});
    app.tick(140);
    assert(!app.runtime().find("rotor")->snapshot(140).busy);
    screen.touch({true, true, {335, 250}, 150, 0});
    app.tick(160);
    screen.render(310);
    app.tick(320);
    assert(!app.runtime().find("rotor")->snapshot(320).busy);
    screen.touch({true, false, {335, 250}, 330, 0});
    screen.touch({true, true, {700, 478}, 340, 0});
    screen.touch({true, true, {200, 450}, 360, 0});
    screen.touch({true, false, {200, 450}, 380, 0});
    assert(screen.viewport().offset().x == 500);
    assert(!app.runtime().find("rotor")->snapshot(380).busy);
    screen.render(400);
    Snapshot matrix;
    matrix.capabilities.inputs = 16;
    matrix.capabilities.ports = 32;
    Widget widget;
    widget.type = "matrix.full";
    auto buttons = widgetButtons(widget, matrix, 15);
    bool final = false, disconnect = false;
    for (auto b : buttons) {
        final |= b.op == Op::Route && b.input == 15 && b.index == 31;
        disconnect |= b.op == Op::Disconnect && b.input == 15;
    }
    assert(final && disconnect);
    // Decimal strings round-trip all 64 epoch bits through JSON/browser APIs.
    JsonDocument d;
    encodeSnapshot(d.to<JsonVariant>(), app.runtime().find("rotor")->snapshot(400));
    uint64_t epoch = 0;
    assert(d["epoch"].is<const char *>() && decodeEpoch(d["epoch"], epoch));
    assert(epoch == 0xfffffff012345679ull);
    directTouch();
    statusLine();
    std::cout
        << "Rendered input, source ownership, lease expiry, pan, matrix pages and epochs passed\n";
}
