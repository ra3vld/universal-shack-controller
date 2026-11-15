#include "usc/devices.hpp"
#include <cassert>
#include <iostream>
using namespace usc;
int main() {
    Layout l;
    l.pages[0].cols = 10;
    l.pages[0].rows = 6;
    l.pages[0].widgets.push_back(
        {"rot", "rotator.full", "r1", 0, 0, 3, 3, ScaleMode::Stretch, "", Op::Stop, 0});
    assert(validate(l).empty());
    Viewport v;
    v.set(l.pages[0], 800, 480);
    GestureRouter g;
    auto e = g.sample({true, true, {100, 200}, 1}, v, 0);
    assert(e.device == "r1");
    e = g.sample({true, true, {780, 220}, 20}, v, 0);
    assert(e.device == "r1" && v.offset().x == 0);
    e = g.sample({true, false, {780, 220}, 40}, v, 0);
    assert(e.type == GestureEvent::Type::Release);
    g.sample({true, true, {700, 250}, 50}, v, 0);
    e = g.sample({true, true, {300, 250}, 70}, v, 0);
    assert(e.type == GestureEvent::Type::Scroll && v.offset().x == 400);
    g.sample({true, false, {300, 250}, 80}, v, 0);
    auto t = v.transform(l.pages[0].widgets[0]);
    auto local = t.toLocal(t.toScreen({47, 123}));
    assert(std::abs(local.x - 47) < 1e-6 && std::abs(local.y - 123) < 1e-6);
    Runtime r;
    r.add(std::make_unique<Rotator>("r1", "Rotator", 4, true));
    auto result =
        r.submit({"r1", "req", 4, 1000, Op::Target, 90, 45, 0, 0, 0, 150, "test", 0}, 100);
    assert(result.result == Result::Success || result.result == Result::Accepted);
    assert(r.submit({"r1", "req", 4, 1000, Op::Target, 180, 45, 0, 0, 0, 150, "test", 0}, 101)
               .result == Result::Conflict);
    std::cout << "core scenarios passed\n";
}
