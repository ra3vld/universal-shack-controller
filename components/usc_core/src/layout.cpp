#include "usc/layout.hpp"
#include <algorithm>
#include <set>
namespace usc {
const std::vector<WidgetSpec> &widgetCatalog() {
    // Native 160x152 cells in the 800x456 workspace above the 24-pixel footer.
    // Штатная ячейка 160x152 в области 800x456 над нижней строкой высотой 24 пикселя.
    static const std::vector<WidgetSpec> c = {
        {"rotator.full", "Rotator", Kind::Rotator, 3, 3, 480, 456, true},
        {"rotator.compact", "Rotator compact", Kind::Rotator, 2, 1, 320, 152, true},
        {"tuner.full", "Tuner", Kind::Tuner, 2, 2, 320, 304, false},
        {"tuner.compact", "Tuner compact", Kind::Tuner, 2, 1, 320, 152, false},
        {"matrix.full", "Antenna matrix", Kind::Matrix, 3, 2, 480, 304, false},
        {"matrix.compact", "Antenna selector", Kind::Matrix, 2, 1, 320, 152, false},
        {"value", "Value", Kind::Rotator, 1, 1, 160, 152, false},
        {"button", "Button", Kind::Rotator, 1, 1, 160, 152, false},
        {"status", "Status", Kind::Rotator, 1, 1, 160, 152, false}};
    return c;
}
const WidgetSpec *widgetSpec(std::string_view type) {
    for (const auto &s : widgetCatalog())
        if (s.type == type)
            return &s;
    return nullptr;
}
std::string validate(const Layout &l) {
    if (l.version != 1 || l.pages.empty() || l.pages.size() > 16)
        return "layout_version_or_pages";
    std::set<std::string> pages, ids;
    for (const auto &p : l.pages) {
        if (p.id.empty() || !pages.insert(p.id).second)
            return "duplicate_page";
        if (!p.viewportCols || !p.viewportRows || p.viewportCols > 16 || p.viewportRows > 16 ||
            p.cols < p.viewportCols || p.rows < p.viewportRows || p.cols > 64 || p.rows > 64 ||
            p.widgets.size() > 256)
            return "grid_size";
        std::vector<bool> occupied(p.cols * p.rows);
        for (const auto &w : p.widgets) {
            const auto *spec = widgetSpec(w.type);
            if (!spec || w.id.empty() || !ids.insert(w.id).second || w.device.empty())
                return "widget_identity";
            if (w.scale > ScaleMode::Adaptive || w.cols < spec->minCols || w.rows < spec->minRows ||
                w.col >= p.cols || w.row >= p.rows || w.cols > p.cols - w.col ||
                w.rows > p.rows - w.row)
                return "widget_bounds";
            for (unsigned y = w.row; y < w.row + w.rows; ++y)
                for (unsigned x = w.col; x < w.col + w.cols; ++x) {
                    if (occupied[y * p.cols + x])
                        return "widget_overlap";
                    occupied[y * p.cols + x] = true;
                }
        }
    }
    return {};
}
std::optional<WidgetPlacement> defaultWidgetPlacement(const Page &p, const WidgetSpec &s) {
    std::vector<unsigned> runs(p.cols * p.rows, 1);
    for (const auto &w : p.widgets)
        for (unsigned y = w.row; y < std::min(p.rows, w.row + w.rows); ++y)
            for (unsigned x = w.col; x < std::min(p.cols, w.col + w.cols); ++x)
                runs[y * p.cols + x] = 0;
    for (unsigned y = 0; y < p.rows; ++y) {
        unsigned run = 0;
        for (unsigned x = p.cols; x-- > 0;)
            runs[y * p.cols + x] = runs[y * p.cols + x] ? ++run : (run = 0);
    }
    for (unsigned y = 0; y + s.minRows <= p.rows; ++y)
        for (unsigned x = 0; x + s.minCols <= p.cols; ++x) {
            bool fits = true;
            for (unsigned h = 0; h < s.minRows; ++h)
                if (runs[(y + h) * p.cols + x] < s.minCols) { fits = false; break; }
            if (fits) return WidgetPlacement{x, y, s.minCols, s.minRows};
        }
    return {};
}
void Viewport::set(const Page &p, double w, double h) {
    page_ = &p;
    width_ = w;
    // The shared status rail owns the last 24 physical pixels.
    // Последние 24 пикселя отведены общей строке состояния.
    height_ = std::max(0., h - 24);
    // One uniform grid scale keeps adjacent widgets touching at every zoom.
    // Общий масштаб ячеек сохраняет стыки виджетов при уменьшении.
    const double scale = std::min(width_ / (p.viewportCols * 160.),
                                  height_ / (p.viewportRows * 152.));
    cellWidth_ = 160 * scale;
    cellHeight_ = 152 * scale;
    offset_ = {};
}
void Viewport::scroll(double dx, double dy) {
    offset_.x =
        std::clamp(offset_.x + dx, 0., std::max(0., page_->cols * cellWidth_ - width_));
    offset_.y =
        std::clamp(offset_.y + dy, 0., std::max(0., page_->rows * cellHeight_ - height_));
}
Transform Viewport::transform(const Widget &w) const {
    const auto &s = *widgetSpec(w.type);
    const double cw = cellWidth_, ch = cellHeight_;
    Transform t;
    t.bounds = {w.col * cw - offset_.x, w.row * ch - offset_.y, w.cols * cw, w.rows * ch};
    t.sx = t.bounds.w / s.logicalWidth;
    t.sy = t.bounds.h / s.logicalHeight;
    if (w.scale != ScaleMode::Stretch)
        t.sx = t.sy = std::min(t.sx, t.sy);
    t.content = {t.bounds.x + (t.bounds.w - s.logicalWidth * t.sx) / 2,
                 t.bounds.y + (t.bounds.h - s.logicalHeight * t.sy) / 2, s.logicalWidth * t.sx,
                 s.logicalHeight * t.sy};
    return t;
}
bool Viewport::visible(const Widget &w) const {
    auto r = transform(w).bounds;
    return r.x < width_ && r.y < height_ && r.x + r.w > 0 && r.y + r.h > 0;
}
const Widget *Viewport::hit(Point p) const {
    if (p.x < 0 || p.y < 0 || p.x >= width_ || p.y >= height_)
        return nullptr;
    for (const auto &w : page_->widgets)
        if (transform(w).content.contains(p))
            return &w;
    return nullptr;
}
GestureEvent GestureRouter::cancel() {
    GestureEvent e;
    if (owner_ == GestureOwner::Widget)
        e = {GestureEvent::Type::Cancel,
             captured_.id,
             captured_.device,
             {},
             {},
             gesture_,
             lastSample_};
    blocked_ = blocked_ || owner_ != GestureOwner::None;
    owner_ = GestureOwner::None;
    return e;
}
GestureEvent GestureRouter::expire(Millis now, Millis timeout) {
    if (owner_ != GestureOwner::None && elapsed(now, lastSample_, timeout))
        return cancel();
    return {};
}
GestureEvent GestureRouter::sample(const Touch &t, Viewport &v, uint32_t revision) {
    if (!t.healthy || (owner_ != GestureOwner::None && revision != revision_))
        return cancel();
    if (blocked_) {
        if (!t.down)
            blocked_ = false;
        return {};
    }
    if (owner_ == GestureOwner::None) {
        if (!t.down)
            return {};
        revision_ = revision;
        lastSample_ = t.at;
        start_ = previous_ = t.point;
        moved_ = false;
        const Widget *w = v.navigation(t.point) ? nullptr : v.hit(t.point);
        // Top 24 logical pixels are a visible title/scroll handle on every widget.
        if (w) {
            auto tr = v.transform(*w);
            if (tr.toLocal(t.point).y < 24)
                w = nullptr;
        }
        if (!w) {
            owner_ = GestureOwner::Navigation;
            return {};
        }
        captured_ = *w;
        transform_ = v.transform(*w);
        owner_ = GestureOwner::Widget;
        swipe_ = widgetSpec(w->type)->swipeControl;
        if (!++gesture_)
            ++gesture_;
        return {GestureEvent::Type::Begin,
                w->id,
                w->device,
                transform_.toLocal(t.point),
                {},
                gesture_,
                t.at};
    }
    lastSample_ = t.at;
    const Point delta{t.point.x - previous_.x, t.point.y - previous_.y};
    if (std::hypot(t.point.x - start_.x, t.point.y - start_.y) > 12)
        moved_ = true;
    previous_ = t.point;
    if (owner_ == GestureOwner::Navigation) {
        if (t.down && moved_)
            v.scroll(-delta.x, -delta.y);
        if (!t.down)
            owner_ = GestureOwner::None;
        GestureEvent e;
        e.type = !t.down && !moved_ ? GestureEvent::Type::Navigate : GestureEvent::Type::Scroll;
        e.local = t.point;
        e.delta = delta;
        e.sampledAt = t.at;
        return e;
    }
    GestureEvent e{GestureEvent::Type::Move,
                   captured_.id,
                   captured_.device,
                   transform_.toLocal(t.point),
                   {delta.x / transform_.sx, delta.y / transform_.sy},
                   gesture_,
                   t.at};
    if (!t.down) {
        e.type = (!moved_ && transform_.content.contains(t.point)) ? GestureEvent::Type::Tap
                                                                   : GestureEvent::Type::Release;
        owner_ = GestureOwner::None;
    }
    return e;
}
} // namespace usc
