#include "usc/application.hpp"
#include "usc/drivers.hpp"
#include "usc/remote.hpp"
#include <cassert>
#include <iostream>
#include <map>
using namespace usc;
struct Memory : ConfigStorage {
    std::map<std::string, std::string> values;
    bool fail = false;
    bool read(std::string_view key, std::string &value) override {
        auto it = values.find(std::string(key));
        if (it == values.end())
            return false;
        value = it->second;
        return true;
    }
    bool write(std::string_view key, std::string_view value) override {
        if (fail)
            return false;
        values[std::string(key)] = value;
        return true;
    }
    bool remove(std::string_view key) override {
        values.erase(std::string(key));
        return true;
    }
};
struct Relays : RelayBank {
    std::vector<std::vector<bool>> writes;
    std::vector<bool> allowed;
    bool failed = false;
    bool inhibit(bool value) override {
        allowed.assign(2, !value);
        return !failed;
    }
    bool permit(const std::vector<bool> &mask) override {
        allowed = mask;
        return !failed;
    }
    bool apply(const std::vector<bool> &bits) override {
        writes.push_back(bits);
        return !failed;
    }
};
static void safe(Matrix &m, Millis now) {
    for (unsigned i = 0; i < 2; ++i)
        m.radio(i, {true, false, true, false, false, true, 0, now, now, now});
    m.tick(now);
}
static MatrixConfig matrix(bool latch = false) {
    MatrixConfig c;
    c.inputs = 2;
    c.antennas = 2;
    c.outputs = 4;
    c.safe = {false, false, false, false};
    c.latching = latch;
    c.connections = {{0, 0, {true, false, false, false}},
                     {0, 1, {false, true, false, false}},
                     {1, 0, {false, false, true, false}},
                     {1, 1, {false, false, false, true}}};
    return c;
}
static Command request(std::string id, Op op, Millis now) {
    Command c;
    c.device = id;
    c.request = "test";
    c.owner = "test";
    c.op = op;
    c.expires = now + 500;
    c.epoch = 1;
    return c;
}
static void matrixSafety() {
    Relays bank;
    Matrix m("matrix", "Matrix", 1, matrix(), bank);
    m.tick(100);
    assert(bank.writes.empty());
    safe(m, 200);
    safe(m, 300);
    safe(m, 400);
    assert(!m.snapshot(400).busy && !bank.allowed[0] && !bank.allowed[1]);
    auto c = request("matrix", Op::Route, 410);
    assert(m.command(c, 410).result == Result::Accepted);
    assert(!bank.allowed[0] && !bank.allowed[1]);
    safe(m, 410);
    assert(bank.writes.back() == std::vector<bool>(4, false));
    safe(m, 510);
    assert(bank.writes.back()[0]);
    safe(m, 610);
    assert(bank.allowed[0] && !bank.allowed[1]);
    c.input = 1;
    assert(m.command(c, 611).result == Result::Conflict);
    c.index = 1;
    auto before = bank.writes.size();
    m.radio(0, {true, true, true, true, false, true, 20, 611, 611, 611});
    assert(m.command(c, 612).result == Result::Unsafe);
    assert(bank.writes.size() == before);
    safe(m, 620);
    assert(m.command(c, 621).result == Result::Accepted);
    safe(m, 621);
    m.radio(0, {true, true, true, true, false, true, 20, 622, 622, 622});
    m.tick(622);
    assert(!m.snapshot(622).fault.empty() && !bank.allowed[0] && !bank.allowed[1]);
    Relays latches;
    Matrix l("latch", "Latch", 1, matrix(true), latches);
    safe(l, 0);
    assert(latches.writes.back() ==
           std::vector<bool>({false, true, false, true, false, true, false, true}));
    safe(l, 50);
    assert(latches.writes.back() == std::vector<bool>(8, false));
    safe(l, 150);
    safe(l, 200);
    safe(l, 300);
    assert(!l.snapshot(300).busy);
    auto lc = request("latch", Op::Route, 310);
    assert(l.command(lc, 310).result == Result::Accepted);
    safe(l, 310);
    safe(l, 360);
    safe(l, 460);
    assert(latches.writes.back()[0] && !latches.writes.back()[1]);
    safe(l, 510);
    assert(latches.writes.back() == std::vector<bool>(8, false));
    safe(l, 610);
    assert(latches.allowed[0] && !latches.allowed[1]);
}
static void configTransactions() {
    Memory memory;
    ConfigStore store(memory);
    std::string error;
    assert(store.load(error));
    auto demo = demoConfiguration();
    std::string encoded = encodeConfig(demo);
    Configuration parsed;
    assert(decodeConfig(encoded, parsed, error));
    assert(store.stage(demo, 4, error) == Result::Conflict);
    assert(store.stage(demo, 0, error) == Result::Success);
    assert(store.trial());
    assert(store.confirm(1, error) == Result::Success);
    auto edit = store.active();
    edit.layout.pages[0].cols = 12;
    assert(store.stage(edit, 1, error) == Result::Success);
    ConfigStore restarted(memory);
    assert(restarted.load(error));
    assert(restarted.active().revision == 1 && !restarted.trial() &&
           restarted.active().layout.pages[0].cols == 10);
    memory.fail = true;
    assert(restarted.stage(edit, 1, error) == Result::Failed);
    assert(restarted.active().revision == 1);
    memory.fail = false;
    SimulationFactory factory;
    Application app(memory, factory, 0x100000000);
    assert(app.begin(0, error));
    app.tick(1);
    auto oldEpoch = app.runtime().find("rotor")->snapshot(1).epoch;
    JsonDocument body;
    body["expectedRevision"] = 1;
    deserializeJson(body["config"].to<JsonVariant>(), encodeConfig(edit));
    std::string bytes;
    serializeJson(body, bytes);
    auto r = app.request("POST", "/api/v1/config/stage", bytes, 2);
    assert(r.status == 200);
    assert(app.runtime().find("rotor")->snapshot(2).epoch == oldEpoch);
    app.tick(180003);
    assert(app.config().revision == 1);
}
static void inputOwnership() {
    auto config = demoConfiguration();
    Viewport v;
    v.set(config.layout.pages[0], 800, 480);
    GestureRouter g;
    g.cancel(); // Reconfiguration without a held contact must not discard the next DOWN.
    assert(g.sample({true, true, {100, 200}, 1, 0}, v, 0).type == GestureEvent::Type::Begin);
    auto e = g.sample({true, true, {750, 400}, 2, 0}, v, 0);
    assert(e.device == "rotor" && v.offset().x == 0);
    e = g.expire(152);
    assert(e.type == GestureEvent::Type::Cancel);
    assert(g.sample({true, true, {750, 400}, 153, 0}, v, 0).type == GestureEvent::Type::None);
    g.sample({true, false, {750, 400}, 154, 0}, v, 0);
    g.sample({true, true, {700, 478}, 155, 0}, v, 0);
    g.sample({true, true, {200, 250}, 156, 0}, v, 0);
    assert(v.offset().x == 500 && v.offset().y == 228);
    g.sample({true, false, {200, 250}, 157, 0}, v, 0);
    v.set(config.layout.pages[0], 800, 480);
    g.sample({true, true, {100, 200}, 160, 0}, v, 0);
    assert(g.sample({true, true, {105, 201}, 161, 0}, v, 1).type == GestureEvent::Type::Cancel);
    for (auto scale : {ScaleMode::Fit, ScaleMode::Stretch, ScaleMode::Adaptive}) {
        config.layout.pages[0].widgets[0].scale = scale;
        v.set(config.layout.pages[0], 1024, 600);
        auto t = v.transform(config.layout.pages[0].widgets[0]);
        auto p = t.toLocal(t.toScreen({99, 251}));
        assert(std::abs(p.x - 99) < 1e-8 && std::abs(p.y - 251) < 1e-8);
    }
}
struct Bus : PeripheralBus {
    std::vector<std::vector<uint8_t>> tx;
    bool fail = false;
    bool transmit(unsigned, std::span<const uint8_t> b) override {
        tx.emplace_back(b.begin(), b.end());
        return !fail;
    }
    bool receive(unsigned, std::span<uint8_t> b) override {
        for (auto &x : b)
            x = 0xff;
        return !fail;
    }
};
static void drivers() {
    Bus bus;
    Pcf8575 p("pcf", bus, 0x20, 3, 0);
    assert(p.flush());
    assert(bus.tx.back() == std::vector<uint8_t>({0xfc, 0xff}));
    assert(!p.write(2, 0));
    assert(p.write(1, 1) && p.flush());
    assert(bus.tx.back()[0] == 0xfe);
    double value;
    assert(p.read(2, value) && value == 1 && !p.read(0, value));
    bus.fail = true;
    assert(!p.write(16, 1));
    assert(p.write(0, 1) && !p.flush());
    bus.fail = false;
    Pca9685 pwm("pwm", bus, 0x40, 50);
    assert(pwm.start());
    assert(pwm.write(0, 1) && pwm.write(1, .5) && pwm.flush());
    auto b = bus.tx.back();
    assert(b[2] == 0x10 && b[10] == 0 && b[12] == 0x10);
    assert(!pwm.read(0, value));
    Resources resources;
    std::string error;
    assert(resources.add({"one", "pcf8575", "i2c", 32, 16, DigitalWrite, 0}, error));
    assert(!resources.add({"two", "pcf8575", "i2c", 32, 16, DigitalWrite, 0}, error));
    assert(resources.claim({"rotor", "one", 0, DigitalWrite}, error));
    assert(!resources.claim({"switch", "one", 0, DigitalWrite}, error));
    assert(!resources.claim({"rotor", "one", 1, Pwm}, error));
}
static void remoteReplies() {
    std::vector<std::string> packets;
    RemoteDevice remote("local", "Remote", Kind::Rotator, "peer", "remote", [&](auto, auto bytes) {
        packets.emplace_back(bytes);
        return true;
    });
    Snapshot state;
    state.id = "remote";
    state.kind = Kind::Rotator;
    state.epoch = 0xfedcba9876543210ull;
    state.sequence = 10;
    state.ageMs = 0;
    state.connected = true;
    JsonDocument d;
    encodeSnapshot(d.to<JsonVariant>(), state);
    assert(remote.ingest(d, 1000, 10));
    assert(!remote.ingest(d, 1000, 20));
    auto c = request("local", Op::Stop, 20);
    c.epoch = state.epoch;
    assert(remote.command(c, 20).result == Result::Accepted);
    JsonDocument sent;
    assert(!deserializeJson(sent, packets.back()));
    uint64_t epoch = 0;
    assert(decodeEpoch(sent["command"]["epoch"], epoch) && epoch == state.epoch);
    JsonDocument reply;
    reply["device"] = "remote";
    reply["request"] = c.request;
    reply["result"] = "success";
    assert(remote.acknowledge(reply));
    assert(remote.progress(c, 30) == Result::Success);
    state.sequence = 9;
    encodeSnapshot(d.to<JsonVariant>(), state);
    assert(!remote.ingest(d, 1020, 30));
    assert(!remote.snapshot(1510).connected);
    state.epoch++;
    state.sequence = 0;
    encodeSnapshot(d.to<JsonVariant>(), state);
    assert(remote.ingest(d, 0, 1600));
    assert(remote.progress(c, 1600) == Result::Unknown);
    c.request = "no-ack";
    c.epoch = state.epoch;
    c.expires = 2000;
    assert(remote.command(c, 1700).result == Result::Accepted);
    remote.tick(31701);
    assert(remote.progress(c, 31701) == Result::Unknown);
}
static void automation() {
    auto config = demoConfiguration();
    auto d = config.devices.to<JsonArray>();
    auto device = d.add<JsonObject>();
    device["id"] = "matrix";
    device["kind"] = "matrix";
    device["driver"] = "simulation";
    device["matrix"]["inputs"] = 1;
    device["matrix"]["antennas"] = 2;
    device["matrix"]["outputs"] = 2;
    auto safeBits = device["matrix"]["safe"].to<JsonArray>();
    safeBits.add(false);
    safeBits.add(false);
    // Rebuilding the JSON array removes demo devices; use an empty page here.
    config.layout.pages[0].widgets.clear();
    auto a = config.automation.to<JsonArray>();
    auto rule = a.add<JsonObject>();
    rule["device"] = "matrix";
    rule["input"] = 0;
    rule["antenna"] = 1;
    rule["fromHz"] = 14000000;
    rule["toHz"] = 14350000;
    assert(validateConfiguration(config).empty());
    a.add(rule);
    assert(validateConfiguration(config) == "automation_overlap");
    Relays bank;
    Matrix matrixDevice("matrix", "Matrix", 1, matrix(), bank);
    safe(matrixDevice, 0);
    safe(matrixDevice, 100);
    safe(matrixDevice, 200);
    assert(matrixDevice.automatic(0, 0, 1, 210) == Result::Accepted);
    safe(matrixDevice, 210);
    safe(matrixDevice, 310);
    safe(matrixDevice, 410);
    auto c = request("matrix", Op::Route, 420);
    c.index = 1;
    assert(matrixDevice.command(c, 420).result == Result::Accepted);
    safe(matrixDevice, 420);
    safe(matrixDevice, 520);
    safe(matrixDevice, 620);
    assert(matrixDevice.automatic(0, 0, 1, 630) == Result::Cancelled);
    assert(matrixDevice.automatic(0, -1, 0, 630) == Result::Accepted);
}
static void commands() {
    Runtime r;
    r.add(std::make_unique<Rotator>("rotor", "Rotor", 1, true));
    r.tick(1);
    auto c = request("rotor", Op::Target, 10);
    c.a = 90;
    c.b = 45;
    assert(r.submit(c, 10).result == Result::Success);
    auto result = r.submit(c, 11);
    assert(result.result == Result::Success);
    c.a = 180;
    assert(r.submit(c, 12).result == Result::Conflict);
    c.request = "expired";
    c.expires = 1;
    assert(r.submit(c, 10).result == Result::Expired);
    c.request = "context";
    c.expires = 1000;
    c.epoch = 2;
    assert(r.submit(c, 10).result == Result::ContextChanged);
    JsonDocument d;
    d["device"] = "rotor";
    d["request"] = "bad";
    d["epoch"] = 1;
    d["expires"] = 100;
    d["op"] = "target";
    d["a"] = "not-a-number";
    std::string why;
    assert(!decodeCommand(d, c, why));
}
int main() {
    matrixSafety();
    configTransactions();
    inputOwnership();
    drivers();
    commands();
    remoteReplies();
    automation();
    std::cout << "Safety, persistence, drivers, layout and command regressions passed\n";
}
