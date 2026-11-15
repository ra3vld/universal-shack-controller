#include "usc/screen.hpp"
#include <cassert>
#include <iostream>
#include <map>
#include <set>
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
    std::cout
        << "Rendered input, source ownership, lease expiry, pan, matrix pages and epochs passed\n";
}
