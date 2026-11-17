// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "types.hpp"
#include <optional>

namespace usc {
enum class ScaleMode { Fit, Stretch, Adaptive };
struct WidgetSpec {
    std::string type, title;
    Kind kind;
    unsigned minCols, minRows;
    double logicalWidth, logicalHeight;
    bool swipeControl = false;
};
const std::vector<WidgetSpec> &widgetCatalog();
const WidgetSpec *widgetSpec(std::string_view);
struct Widget {
    std::string id, type, device;
    unsigned col = 0, row = 0, cols = 1, rows = 1;
    ScaleMode scale = ScaleMode::Fit;
    std::string parameter;
    Op action = Op::Stop;
    int index = 0;
};
struct Page {
    std::string id = "main", name = "Main";
    unsigned viewportCols = 5, viewportRows = 3, cols = 5, rows = 3;
    std::vector<Widget> widgets;
};
struct Layout {
    uint32_t version = 1, revision = 0;
    std::vector<Page> pages{Page{}};
};
std::string validate(const Layout &);
struct WidgetPlacement {
    unsigned col, row, cols, rows;
};
// Place the default-sized widget in the first free rectangle, row then column.
// Виджет стандартного размера занимает первое свободное место по строкам и столбцам.
std::optional<WidgetPlacement> defaultWidgetPlacement(const Page &, const WidgetSpec &);
struct Transform {
    Rect bounds, content;
    double sx = 1, sy = 1;
    Point toLocal(Point p) const {
        return {(p.x - content.x) / sx, (p.y - content.y) / sy};
    }
    Point toScreen(Point p) const {
        return {content.x + p.x * sx, content.y + p.y * sy};
    }
};
class Viewport {
    const Page *page_ = nullptr;
    double width_ = 800, height_ = 456;
    double cellWidth_ = 160, cellHeight_ = 152;
    Point offset_{};

  public:
    void set(const Page &, double width, double height);
    void scroll(double dx, double dy);
    Point offset() const {
        return offset_;
    }
    Transform transform(const Widget &) const;
    bool visible(const Widget &) const;
    const Widget *hit(Point) const;
    bool navigation(Point p) const {
        return p.y >= height_;
    }
    unsigned contentHeight() const {
        return unsigned(height_);
    }
    const Page &page() const {
        return *page_;
    }
};
enum class GestureOwner { None, Navigation, Widget };
struct Touch {
    bool healthy = true, down = false;
    Point point;
    Millis at = 0;
    uint32_t contact = 0;
};
struct GestureEvent {
    enum class Type { None, Begin, Move, Tap, Release, Cancel, Scroll, Navigate } type = Type::None;
    std::string widget, device;
    Point local, delta;
    uint32_t gesture = 0;
    Millis sampledAt = 0;
};
// Ownership and the presented transform are captured on DOWN. Crossing another
// widget never changes the recipient. No renewed lease is synthesized from age.
class GestureRouter {
    GestureOwner owner_ = GestureOwner::None;
    Widget captured_;
    Transform transform_;
    Point start_, previous_;
    uint32_t gesture_ = 0, revision_ = 0;
    Millis lastSample_ = 0;
    bool moved_ = false, blocked_ = false, swipe_ = false;

  public:
    GestureOwner owner() const {
        return owner_;
    }
    GestureEvent sample(const Touch &, Viewport &, uint32_t revision);
    GestureEvent cancel();
    GestureEvent expire(Millis now, Millis timeout = 150);
};
} // namespace usc
