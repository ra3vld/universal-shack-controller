#include "usc/devices.hpp"
#include <cassert>
#include <iostream>
using namespace usc;
static void defaultPlacement() {
    Page p;
    for (auto type : {"rotator.full", "tuner.full"}) {
        const auto &spec = *widgetSpec(type);
        auto w = defaultWidgetPlacement(p, spec);
        assert(w && w->col == 0 && w->row == 0);
        assert(w->cols == (spec.kind == Kind::Rotator ? 3u : 2u));
        assert(w->rows == (spec.kind == Kind::Rotator ? 3u : 2u));
    }
    p.cols = 10; p.rows = 6;
    auto w = defaultWidgetPlacement(p, *widgetSpec("rotator.full"));
    assert(w && w->cols == 3 && w->rows == 3);
    p.cols = 5; p.rows = 3;
    p.widgets = {{"bar", "value", "test", 2, 0, 1, 1, ScaleMode::Fit, "", Op::Stop, 0}};
    w = defaultWidgetPlacement(p, *widgetSpec("tuner.full"));
    assert(w && w->col == 0 && w->row == 0 && w->cols == 2 && w->rows == 2);
    p.widgets = {{"left", "rotator.full", "test", 0, 0, 3, 3, ScaleMode::Fit, "", Op::Stop, 0}};
    assert(!defaultWidgetPlacement(p, *widgetSpec("rotator.full")));
    w = defaultWidgetPlacement(p, *widgetSpec("tuner.full"));
    assert(w && w->col == 3 && w->row == 0 && w->cols == 2 && w->rows == 2);
    w = defaultWidgetPlacement(p, *widgetSpec("tuner.compact"));
    assert(w && w->col == 3 && w->row == 0 && w->cols == 2 && w->rows == 1);
    p.widgets.front().cols = 5;
    assert(!defaultWidgetPlacement(p, *widgetSpec("tuner.full")));
}
int main() {
    defaultPlacement();
    // Every default tile copies its native pixels directly, including offset rows/columns.
    // В штатной сетке пиксели всех виджетов копируются напрямую, включая смещённые ячейки.
    for (const auto &spec : widgetCatalog()) {
        Page page;
        page.widgets = {{"native", spec.type, "test", 5-spec.minCols, 3-spec.minRows,
                         spec.minCols, spec.minRows, ScaleMode::Fit, "", Op::Stop, 0}};
        Viewport viewport; viewport.set(page, 800, 480);
        const auto t = viewport.transform(page.widgets.front());
        assert(t.sx == 1 && t.sy == 1);
        assert(t.bounds.x == t.content.x && t.bounds.y == t.content.y);
        assert(t.bounds.w == t.content.w && t.bounds.h == t.content.h);
        assert(t.content.y + t.content.h == 456);
        assert(viewport.hit(t.toScreen({spec.logicalWidth-1,spec.logicalHeight-1})));
    }
    Layout l;
    l.pages[0].cols = 10;
    l.pages[0].rows = 6;
    l.pages[0].widgets.push_back(
        {"rot", "rotator.full", "r1", 0, 0, 3, 3, ScaleMode::Stretch, "", Op::Stop, 0});
    assert(validate(l).empty());
    Viewport v;
    v.set(l.pages[0], 800, 480);
    // The status rail is outside every widget and its inverse touch transform.
    // Строка состояния не перекрывает виджеты и исключена из их касаний.
    for(auto scale:{ScaleMode::Fit,ScaleMode::Stretch}) {
        auto w=l.pages[0].widgets[0];w.scale=scale;
        auto t=v.transform(w);
        assert(t.bounds.y+t.bounds.h==456);
        assert(t.content.y+t.content.h<=456);
        assert(!v.hit({240,456}) && v.navigation({240,456}));
        assert(v.hit(t.toScreen({240,455})));
    }
    v.scroll(0,10000);
    assert(v.offset().y==456);
    v.set(l.pages[0],800,480);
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
        r.submit({"r1", "req", 4, 1000, Op::Target, 90, 45, 0, 0, 0, 150, "test", 0, {}}, 100);
    assert(result.result == Result::Success || result.result == Result::Accepted);
    assert(r.submit({"r1", "req", 4, 1000, Op::Target, 180, 45, 0, 0, 0, 150, "test", 0, {}}, 101)
               .result == Result::Conflict);
    std::cout << "core scenarios passed\n";
}
