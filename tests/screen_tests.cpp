#include "usc/screen.hpp"
#include "usc/wifi_view.hpp"
#include "usc/setup.hpp"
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
    auto touch=[&](Touch t) {
        t.point=screen.viewport().transform(screen.viewport().page().widgets.front()).toScreen(t.point);
        screen.touch(t);
    };
    auto *rotor = app.runtime().find("rotor");
    assert(rotor && rotor->snapshot(1).mode == "manual");
    // The ring goes through the actual Screen -> Runtime -> Rotator adapter.
    // Касание шкалы проходит через настоящий Screen -> Runtime -> Rotator.
    touch({true, true, {449, 228}, 10, 0});
    auto target = rotor->snapshot(10);
    assert(target.targetAz == 90 && target.busy && target.mode == "manual");
    touch({true, true, {387, 375}, 20, 0});
    assert(rotor->snapshot(20).targetAz == 135);
    touch({true, false, {387, 375}, 30, 0});
    app.tick(40);
    screen.render(40);
    assert(rotor->snapshot(40).busy); // Absolute target motion continues after finger-up.
    capture(screen, "finger-target-moving");
    lv_obj_t *mode = nullptr, *stop = nullptr;
    for (auto *d = lv_display_get_next(nullptr); d; d = lv_display_get_next(d)) {
        if (lv_display_get_horizontal_resolution(d) != 480) continue;
        auto *root = lv_display_get_screen_active(d);
        if (auto *label = visibleLabel(root, "M")) {
            mode = lv_obj_get_parent(label);
            if (auto *label = visibleLabel(root, "СТОП")) stop = lv_obj_get_parent(label);
            break;
        }
    }
    assert(mode && stop);
    lv_area_t modeArea, stopArea;
    lv_obj_get_coords(mode, &modeArea);
    lv_obj_get_coords(stop, &stopArea);
    assert(modeArea.x1 <= 16 && modeArea.y1 >= 360 && modeArea.y2 < 456);
    assert(modeArea.x2 < stopArea.x1);
    assert(std::abs((stopArea.x1+stopArea.x2)/2.-240)<2);
    assert(stopArea.y2<448);
    assert(screen.viewport().transform(screen.viewport().page().widgets.front()).content.h==456);
    // A fresh press on the rendered STOP remains immediate.
    const Point stopPoint{(stopArea.x1 + stopArea.x2) / 2., (stopArea.y1 + stopArea.y2) / 2.};
    touch({true, true, stopPoint, 50, 0});
    assert(!rotor->snapshot(50).busy);
    touch({true, false, stopPoint, 60, 0});
    app.tick(70);
    screen.render(70);
    const Point modePoint{modeArea.x1+(modeArea.x2-modeArea.x1)/3., modeArea.y1+2*(modeArea.y2-modeArea.y1)/3.};
    touch({true, true, modePoint, 80, 0});
    assert(rotor->snapshot(80).mode == "auto");
    touch({true, false, modePoint, 90, 0});
    screen.render(95);
    assert(visibleText(lv_obj_get_parent(mode), "A"));
    capture(screen, "mode-bottom-auto");
    touch({true, true, {449, 228}, 100, 0});
    assert(rotor->snapshot(100).targetAz == 90 && rotor->snapshot(100).busy);
    touch({true, false, {449, 228}, 110, 0});
    app.tick(120);
    screen.render(120);
    touch({true, true, stopPoint, 130, 0});
    assert(!rotor->snapshot(130).busy);
    touch({true, false, stopPoint, 140, 0});
    touch({true, true, modePoint, 150, 0});
    assert(rotor->snapshot(150).mode == "manual");
    touch({true, false, modePoint, 160, 0});
    // An external target must remain pending until the rendered confirmation is pressed.
    auto *core = &rotor->localRotator()->core();
    assert(core && core->target({110, 0, true, false}, true, 200) == forkrot::Result::Pending);
    app.tick(201); screen.render(201);
    assert(rotor->snapshot(201).pendingAz && !rotor->snapshot(201).pendingEl);
    assert(rotor->snapshot(201).targetAz == 110 && !rotor->snapshot(201).busy);
    lv_obj_t *confirmation = nullptr;
    for (auto *d = lv_display_get_next(nullptr); d; d = lv_display_get_next(d)) {
        auto *root = lv_display_get_screen_active(d);
        if (auto *o = visibleLabel(root, "ЕХАТЬ · AZ")) confirmation = o;
        if (auto *o = visibleLabel(root, "ЕХАТЬ")) confirmation = o;
    }
    assert(confirmation);
    capture(screen, "network-pending-confirmation");
    lv_area_t confirmArea; lv_obj_get_coords(confirmation, &confirmArea);
    Point confirmPoint{(confirmArea.x1+confirmArea.x2)/2., (confirmArea.y1+confirmArea.y2)/2.};
    touch({true,true,confirmPoint,220,0});
    touch({true,false,confirmPoint,230,0});
    assert(!core->pendingValid && rotor->snapshot(230).busy);
    core->stopNow(-1,240);
    touch({true, false, modePoint, 160, 0});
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
    touch({true, true, axisPoint, 180, 0});
    touch({true, false, axisPoint, 190, 0});
    app.tick(200);
    screen.render(200);
    assert(visibleText(root, "ЭЛЕВАЦИЯ · EL"));
    const auto otherAxis = rotor->snapshot(200).az;
    touch({true, true, {31, 228}, 210, 0}); // 270 degrees clamps to the elevation limit.
    assert(rotor->snapshot(210).targetEl == 180 && rotor->snapshot(210).targetAz == otherAxis);
    assert(rotor->snapshot(210).busy);
    touch({true, false, {31, 228}, 220, 0});
    app.tick(230);
    screen.render(230);
    assert(!visibleText(root, "ЕХАТЬ"));
    capture(screen, "finger-elevation-moving");
    touch({true, true, stopPoint, 240, 0});
    assert(!rotor->snapshot(240).busy);
    touch({true, false, stopPoint, 250, 0});
    // Stale feedback cannot start a fresh target.
    // Устаревшие данные не разрешают новую цель.
    auto before = rotor->snapshot(250).targetEl;
    touch({true, true, {449, 228}, 1400, 0});
    touch({true, false, {449, 228}, 1410, 0});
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
    const auto lockedRing=locked.viewport().transform(locked.viewport().page().widgets.front()).toScreen({449,228});
    locked.touch({true, true, lockedRing, 10, 0});
    locked.touch({true, false, lockedRing, 20, 0});
    assert(guardedRotor->snapshot(20).sequence == sequence + 1);
    assert(!std::isfinite(guardedRotor->snapshot(20).targetAz) && !guardedRotor->snapshot(20).busy);
}
static void rotatorSelection() {
    Storage saved;
    auto config=demoConfiguration();
    auto second=config.devices.as<JsonArray>().add<JsonObject>();
    second["id"]="rotor-2";second["label"]="Second rotator";
    second["kind"]="rotator";second["driver"]="simulation";
    // A second large widget also exercises the shared panel renderer's contexts.
    auto &page=config.layout.pages[0];
    page.viewportCols=page.cols=6;page.rows=3;
    page.widgets={page.widgets.front(),
        {"second-panel","rotator.full","rotor-2",3,0,3,3,ScaleMode::Fit,"",Op::Stop,0}};
    saved.write("good",encodeConfig(config));
    const auto persisted=saved.records;
    SimulationFactory factory;
    Application app(saved,factory,180);
    std::string error;assert(app.begin(0,error));
    app.tick(1);
    Screen screen(app);screen.render(1);
    const auto tr=screen.viewport().transform(screen.viewport().page().widgets.front());
    auto touch=[&](bool down,Point local,Millis at,bool healthy=true) {
        screen.touch({healthy,down,tr.toScreen(local),at,0});
    };
    auto *first=app.runtime().find("rotor"),*other=app.runtime().find("rotor-2");
    const Point name{240,64}, ring{449,228};
    // Name DOWN is inert. Only a completed tap selects the next rotator.
    touch(true,name,10);
    screen.render(15); // A refresh between DOWN and UP must keep the same selector.
    touch(false,name,20);
    screen.render(21);
    capture(screen,"selected-second");
    touch(true,ring,30);
    assert(other->snapshot(30).targetAz==90 && other->snapshot(30).busy);
    assert(!std::isfinite(first->snapshot(30).targetAz) && !first->snapshot(30).busy);
    // Crossing the title during a captured ring gesture does not switch devices.
    touch(true,name,40);touch(false,name,50);
    screen.render(51);
    touch(true,ring,60);touch(false,ring,70);
    assert(!std::isfinite(first->snapshot(70).targetAz));
    // A title drag or cancellation cannot change the selection.
    for(int scenario=0;scenario<3;++scenario) {
        const Millis t=80+scenario*40;
        touch(true,name,t);
        if(scenario==0)touch(true,{300,64},t+10);
        if(scenario==1)touch(false,name,t+10,false);
        if(scenario==2)screen.cancel(t+10);
        touch(false,name,t+20);
        touch(true,ring,t+25);touch(false,ring,t+30);
        assert(!std::isfinite(first->snapshot(t+30).targetAz));
    }
    // Release outside the title is rejected even without an intermediate MOVE.
    touch(true,name,210);touch(false,{400,64},220);
    touch(true,ring,230);touch(false,ring,240);
    assert(!std::isfinite(first->snapshot(240).targetAz));
    // An actual router timeout cannot commit a pending name press.
    touch(true,name,250);screen.render(410);touch(false,name,420);
    touch(true,ring,430);touch(false,ring,440);
    assert(!std::isfinite(first->snapshot(440).targetAz));
    // With stale data, movement is blocked but the operator can select away.
    screen.render(1400);
    touch(true,name,1410);touch(false,name,1420);
    app.tick(1430);screen.render(1430);
    touch(true,ring,1440);touch(false,ring,1450);
    assert(first->snapshot(1450).targetAz==90 && first->snapshot(1450).busy);
    assert(app.config().layout.pages[0].widgets.front().device=="rotor");
    assert(saved.records==persisted); // Selection does not rewrite persistent bindings.
    // A swipe keeps its device and its release even when it crosses the name.
    screen.render(1460);
    touch(true,{335,250},1470);
    touch(true,name,1480);touch(false,name,1490);
    assert(!first->snapshot(1490).busy);
    screen.render(1500);
    touch(true,ring,1510);touch(false,ring,1520);
    assert(first->snapshot(1520).targetAz==90 && first->snapshot(1520).busy);
}

static void squareTuner() {
    struct MeterTuner final : Device {
        Snapshot data;
        std::vector<Command> commands;
        MeterTuner() {
            data.id = "tuner"; data.label = "Tuner"; data.kind = Kind::Tuner;
            data.epoch = 99; data.connected = data.simulated = true;
            data.mode = "manual"; data.swr = 1.4; data.forward = 500; data.reflected = 125;
        }
        Snapshot snapshot(Millis now) const override { auto s = data; s.sampledAt = now; return s; }
        Reply command(const Command &c, Millis) override {
            commands.push_back(c); return {c.request, data.id, Result::Success, {}};
        }
        void tick(Millis) override {}
        void shutdown(Millis) override {}
    };
    auto config = demoConfiguration();
    auto &page = config.layout.pages[0];
    page.widgets = {{"square-tuner", "tuner.full", "tuner", 3, 0, 2, 2}};
    assert(validate(config.layout).empty());
    Storage saved; saved.write("good", encodeConfig(config));
    SimulationFactory factory; Application app(saved, factory, 50);
    std::string error; assert(app.begin(0, error));
    app.runtime().clear(0);
    auto fixture = std::make_unique<MeterTuner>(); auto *tuner = fixture.get();
    assert(app.runtime().add(std::move(fixture)));
    Screen screen(app); Millis now = 1; screen.render(now);
    auto root = [&] {
        for (auto *d = lv_display_get_next(nullptr); d; d = lv_display_get_next(d))
            if (lv_display_get_horizontal_resolution(d) == 320 &&
                lv_display_get_vertical_resolution(d) == 304 &&
                visibleLabel(lv_display_get_screen_active(d), "FWD"))
                return lv_display_get_screen_active(d);
        return static_cast<lv_obj_t *>(nullptr);
    };
    auto bars = [&] {
        std::vector<lv_obj_t *> out; auto *r = root(); assert(r);
        for (unsigned i = 0; i < lv_obj_get_child_count(r); ++i)
            if (auto *o = lv_obj_get_child(r, i); lv_obj_check_type(o, &lv_bar_class))
                out.push_back(o);
        assert(out.size() == 2);
        for (auto *bar : out) {
            assert(lv_bar_get_orientation(bar) == LV_BAR_ORIENTATION_VERTICAL);
            assert(lv_obj_get_height(bar) > lv_obj_get_width(bar));
        }
        return out;
    };
    const auto initialBars = bars();
    assert(lv_bar_get_value(initialBars[0]) == 500 && lv_bar_get_value(initialBars[1]) == 125);
    for (unsigned i = 0; i < 2; ++i) {
        auto *value = visibleLabel(root(), i ? "125 W" : "500 W"); assert(value);
        lv_area_t textArea, barArea;
        lv_obj_get_coords(value, &textArea); lv_obj_get_coords(initialBars[i], &barArea);
        assert(textArea.y1 > barArea.y2 && textArea.x1 <= barArea.x1 && textArea.x2 >= barArea.x2);
        assert(textArea.x2 < 154); // Values stay out of the unchanged button column.
    }
    assert(visibleLabel(root(), "SWR") && visibleLabel(root(), "1.4"));
    Viewport viewport; viewport.set(page, 800, 480);
    const auto transform = viewport.transform(page.widgets.front());
    auto pixel = [&](Point p) { p = transform.toScreen(p); return screen.pixels()[int(p.y) * 800 + int(p.x)]; };
    assert(pixel({43, 150}) != pixel({43, 240})); // A half-full vertical scale fills from below.
    capture(screen, "tuner-square");
    const auto buttons = widgetButtons(page.widgets.front(), tuner->snapshot(now));
    assert(buttons.size() == 6);
    for (const auto &b : buttons) {
        assert(b.rect.x >= 154 && b.rect.x + b.rect.w <= 320);
        auto point = transform.toScreen({b.rect.x + b.rect.w / 2, b.rect.y + b.rect.h / 2});
        screen.touch({true, true, point, now += 10, 0});
        screen.touch({true, false, point, now += 10, 0});
        assert(!tuner->commands.empty());
        const auto &command = tuner->commands.back();
        assert(command.op == b.op && command.index == b.index);
        screen.render(++now);
    }
    assert(tuner->commands.size() == buttons.size());
    for (double power : {0., 1000., std::numeric_limits<double>::quiet_NaN()}) {
        tuner->data.forward = tuner->data.reflected = power;
        screen.render(now += 40);
        auto current = bars();
        assert(lv_bar_get_value(current[0]) == (std::isfinite(power) ? int(power) : 0));
        auto *value = visibleLabel(root(), !std::isfinite(power) ? "-- W" : power == 0 ? "0 W" : "1000 W");
        assert(value);
        lv_point_t size;
        lv_text_get_size(&size, lv_label_get_text(value), lv_obj_get_style_text_font(value, LV_PART_MAIN),
                         0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        assert(size.x <= lv_obj_get_width(value));
        capture(screen, !std::isfinite(power) ? "tuner-unknown" : power == 0 ? "tuner-zero" : "tuner-maximum");
    }
}

static void mediumControls() {
    struct Fixture final:Device {
        Snapshot state;std::vector<Command> commands;
        Fixture(std::string id,Kind kind) {
            state.id=id;state.label=id;state.kind=kind;state.epoch=7;
            state.connected=state.simulated=true;state.mode="manual";state.ageMs=0;
            state.capabilities.el=state.capabilities.az=state.capabilities.variableSpeed=true;
            state.capabilities.ports=2;state.az=30;state.el=60;
        }
        Snapshot snapshot(Millis now)const override {auto out=state;out.sampledAt=now;return out;}
        Reply command(const Command &c,Millis)override {commands.push_back(c);return {c.request,c.device,Result::Success,{}};}
        void tick(Millis)override {} void shutdown(Millis)override {}
    };
    auto config=demoConfiguration();auto &page=config.layout.pages[0];
    page.widgets={{"rotor-medium","rotator.compact","rotor",0,0,2,1},
                  {"tuner-medium","tuner.compact","tuner",2,0,2,1}};
    Storage saved;saved.write("good",encodeConfig(config));SimulationFactory factory;
    Application app(saved,factory,19);std::string error;assert(app.begin(0,error));app.runtime().clear(0);
    auto rotor=std::make_unique<Fixture>("rotor",Kind::Rotator);auto *r=rotor.get();app.runtime().add(std::move(rotor));
    auto tuner=std::make_unique<Fixture>("tuner",Kind::Tuner);auto *t=tuner.get();app.runtime().add(std::move(tuner));
    Screen screen(app);Millis now=1;screen.render(now);Viewport viewport;viewport.set(page,800,480);
    auto touch=[&](const Widget &w,bool down,Point local){screen.touch({true,down,viewport.transform(w).toScreen(local),now+=20,0});};
    const auto buttons=widgetButtons(page.widgets[1],t->state);assert(buttons.size()==5);
    for(const auto &b:buttons){Point p{b.rect.x+b.rect.w/2,b.rect.y+b.rect.h/2};touch(page.widgets[1],true,p);touch(page.widgets[1],false,p);assert(t->commands.back().op==b.op&&t->commands.back().index==b.index);}
    screen.page(0,++now); // A cancelled context must accept the first fresh axis tap.
    touch(page.widgets[0],true,{110,90});touch(page.widgets[0],false,{110,90});screen.render(++now);
    touch(page.widgets[0],true,{180,90});assert(!r->commands.empty());assert(r->commands.back().op==Op::Jog&&r->commands.back().a==0&&r->commands.back().b>0);
    touch(page.widgets[0],false,{180,90});assert(r->commands.back().op==Op::Release);
    touch(page.widgets[0],true,{100,48});touch(page.widgets[0],true,{210,48});
    assert(r->commands.back().op==Op::Jog&&r->commands.back().a==0&&r->commands.back().b>0&&r->commands.back().absoluteSpeed);
    touch(page.widgets[0],false,{210,48});assert(r->commands.back().op==Op::Release);
    capture(screen,"medium-controls");
}
static void switcherText() {
    for (auto type : {"matrix.compact", "matrix.full", "button"}) {
        auto base = demoConfiguration();
        DeviceOptions options;
        options.kind = Kind::Matrix; options.backend = SetupBackend::Simulation; options.antennas = 2;
        auto proposal = proposeDevice(base, options, jc4880p4Profile());
        assert(proposal.error.empty());
        auto &p = proposal.config.layout.pages[0];
        p.widgets = {{"matrix-text", type, proposal.id, 0, 0,
                     std::string_view(type) == "matrix.full" ? 3u : 2u,
                     std::string_view(type) == "matrix.full" ? 2u : 1u}};
        if (std::string_view(type) == "button") {
            p.widgets[0].cols = p.widgets[0].rows = 1;
            p.widgets[0].parameter = "Переключить антенну";
        }
        Storage saved; saved.write("good", encodeConfig(proposal.config));
        SimulationFactory factory;
        Application app(saved, factory, 300);
        std::string error; assert(app.begin(0, error)); app.tick(1);
        Screen screen(app); screen.render(1);
        const auto *spec = widgetSpec(type);
        const auto text = std::string_view(type) == "button" ? "Переключить антенну" : "1";
        lv_obj_t *root = nullptr;
        for (auto *d = lv_display_get_next(nullptr); d; d = lv_display_get_next(d))
            if (lv_display_get_horizontal_resolution(d) == spec->logicalWidth &&
                lv_display_get_vertical_resolution(d) == spec->logicalHeight &&
                visibleLabel(lv_display_get_screen_active(d), text))
                root = lv_display_get_screen_active(d);
        assert(root);
        auto *caption = visibleLabel(root, text);
        assert(caption);
        const auto line = lv_obj_get_style_text_font(caption, LV_PART_MAIN)->line_height;
        assert(line >= (std::string_view(type) == "matrix.full" ? 80 :
                        std::string_view(type) == "matrix.compact" ? 48 : 22));
        auto buttons = widgetButtons(p.widgets.front(), app.runtime().find(proposal.id)->snapshot(1));
        if (std::string_view(type) != "button") {
            assert(buttons.size() == 3 && buttons[0].text == "1" && buttons[1].text == "2" && buttons[2].text == "GND");
            assert(buttons[0].index == 0 && buttons[1].index == 1 && buttons[2].op == Op::Disconnect);
        }
        for (auto &b : buttons) {
            auto *text = visibleLabel(root, b.text); assert(text);
            const auto *font = lv_obj_get_style_text_font(text, LV_PART_MAIN);
            auto glyph = [&](uint32_t cp) {
                lv_font_glyph_dsc_t dsc{};
                assert(lv_font_get_glyph_dsc(font, &dsc, cp, 0) && !dsc.is_placeholder);
            };
            if (std::string_view(type) == "button") {
                for (char32_t cp : U"Переключить антенну") if (cp) glyph(cp);
            } else for (unsigned char cp : b.text) glyph(cp);
            lv_area_t labelArea, buttonArea;
            lv_obj_get_coords(text, &labelArea); lv_obj_get_coords(lv_obj_get_parent(text), &buttonArea);
            assert(labelArea.x1 >= buttonArea.x1 + 3 && labelArea.x2 <= buttonArea.x2 - 3);
            assert(labelArea.y1 >= buttonArea.y1 + 3 && labelArea.y2 <= buttonArea.y2 - 3);
        }
        capture(screen, type);
    }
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
    // Original G5500 geometry: right arrow, native 480x456 inside the 3x3 allocation.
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
    // Cached rasters must match a newly rendered screen after live values change.
    // Кэш должен совпадать с новой отрисовкой после изменения состояния устройства.
    {
        Storage saved;
        saved.write("good", encodeConfig(demoConfiguration()));
        SimulationFactory simulated;
        Application live(saved, simulated, 70);
        assert(live.begin(0, error));
        live.tick(1);
        Screen cached(live);
        cached.render(1);
        auto initial = cached.pixels();
        cached.render(2);
        assert(cached.pixels() == initial);
        auto *rotor = live.runtime().find("rotor");
        Command move;
        move.device = "rotor"; move.request = "cache-target"; move.owner = "qa";
        move.epoch = rotor->snapshot(2).epoch; move.expires = 1500;
        move.op = Op::Target; move.a = 90; move.b = 45;
        auto accepted = rotor->command(move, 2);
        assert(accepted.result == Result::Success || accepted.result == Result::Accepted);
        for (Millis t = 10; t <= 500; t += 10) live.tick(t);
        cached.render(500);
        assert(cached.pixels() != initial);
        Screen rebuilt(live);
        rebuilt.render(500);
        assert(cached.pixels() == rebuilt.pixels());
        live.runtime().shutdown(501);
        cached.render(510);
        rebuilt.render(510);
        assert(cached.pixels() == rebuilt.pixels());
        auto *tuner = live.runtime().find("tuner");
        Command antenna;
        antenna.device = "tuner"; antenna.request = "cache-antenna"; antenna.owner = "qa";
        antenna.epoch = tuner->snapshot(510).epoch; antenna.expires = 1500;
        antenna.op = Op::Antenna; antenna.index = 1;
        auto switched = tuner->command(antenna, 510);
        assert(switched.result == Result::Success || switched.result == Result::Accepted);
        live.tick(520);
        cached.render(520);
        rebuilt.render(520);
        assert(cached.pixels() == rebuilt.pixels());
    }
    directTouch();
    rotatorSelection();
    statusLine();
    squareTuner();
    mediumControls();
    switcherText();
    std::cout
        << "Rendered input, source ownership, lease expiry, pan, matrix pages and epochs passed\n";
}
