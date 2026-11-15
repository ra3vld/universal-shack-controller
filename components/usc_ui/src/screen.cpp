#include "usc/screen.hpp"
#include "usc/frame.hpp"
#include "usc/wifi_view.hpp"
#include "usc/setup_view.hpp"
#include "display_fonts.hpp"
#include "meter_mapping.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
LV_FONT_DECLARE(crowpanel_font_22)
LV_FONT_DECLARE(crowpanel_font_28)
LV_FONT_DECLARE(panel_font_18)
namespace usc {
namespace {
unsigned firstWidgetPage(const Layout &layout) {
    for (unsigned i = 0; i < layout.pages.size(); ++i)
        if (!layout.pages[i].widgets.empty())
            return i;
    return 0;
}
bool hasWidgets(const Layout &layout) {
    return !layout.pages[firstWidgetPage(layout)].widgets.empty();
}
std::string number(double v, const char *unit = "") {
    if (!std::isfinite(v))
        return "—";
    char b[48];
    snprintf(b, sizeof b, "%.1f%s", v, unit);
    return b;
}
lv_obj_t *label(lv_obj_t *parent, int x, int y, int width, const std::string &text, int size = 20,
                uint32_t color = 0xe4edf6) {
    static lv_font_t text28 = crowpanel_font_28, text22 = crowpanel_font_22, text14 = ldg_font_14;
    text28.fallback = &lv_font_montserrat_28;
    text22.fallback = &lv_font_montserrat_22;
    text14.fallback = &lv_font_montserrat_14;
    auto *o = lv_label_create(parent);
    lv_label_set_text(o, text.c_str());
    lv_obj_set_pos(o, x, y);
    lv_obj_set_width(o, width);
    lv_obj_set_style_text_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(o, size >= 28 ? &text28 : size >= 20 ? &text22 : &text14, 0);
    return o;
}
lv_display_t *display(std::vector<uint16_t> &buffer, unsigned width = 480, unsigned height = 480) {
    auto *d = lv_display_create(width, height);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, buffer.data(), nullptr, buffer.size() * 2,
                           LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(
        d, [](lv_display_t *d, const lv_area_t *, uint8_t *) { lv_display_flush_ready(d); });
    return d;
}
} // namespace
std::vector<WidgetButton> widgetButtons(const Widget &w, const Snapshot &s, unsigned matrixPage) {
    if (w.type == "button")
        return {{{12, 45, 136, 103},
                 w.parameter.empty() ? name(w.action) : w.parameter,
                 w.action,
                 w.index,
                 0}};
    if (w.type == "tuner.full")
        return {{{314, 48, 152, 40}, "MEM TUNE", Op::TuneMemory},
                {{314, 96, 152, 40}, "FULL TUNE", Op::TuneFull},
                {{314, 144, 72, 54}, "ANT 1", Op::Antenna, 0},
                {{394, 144, 72, 54}, "ANT 2", Op::Antenna, 1},
                {{314, 206, 152, 36}, "BYPASS", Op::Bypass},
                {{314, 250, 152, 36},
                 s.mode,
                 Op::Mode,
                 s.mode == "auto"         ? 2
                 : s.mode == "controlled" ? 0
                                          : 1}};
    if (w.type == "tuner.compact")
        return {{{12, 105, 140, 43}, "Tune", Op::TuneMemory},
                {{166, 105, 142, 43}, "Bypass", Op::Bypass}};
    std::vector<WidgetButton> out;
    if (w.type == "matrix.full" || w.type == "matrix.compact") {
        bool compact = w.type == "matrix.compact";
        unsigned groups = std::max(1u, (s.capabilities.ports + 7) / 8),
                 pages = groups * (compact ? 1 : std::max(1u, (s.capabilities.inputs + 3) / 4));
        matrixPage %= pages;
        unsigned firstInput =
            compact
                ? std::clamp(w.index, 0, int(s.capabilities.inputs ? s.capabilities.inputs - 1 : 0))
                : (matrixPage / groups) * 4;
        unsigned firstPort = (matrixPage % groups) * 8;
        unsigned inputs = std::min(compact ? 1u : 4u, s.capabilities.inputs - firstInput),
                 ports = std::min(8u, s.capabilities.ports - firstPort);
        double width = compact ? 320 : 480, height = compact ? 160 : 320;
        if (pages > 1) {
            out.push_back({{width - 142, 25, 64, 27}, "<", Op::Stop, 0, 0, -1});
            out.push_back({{width - 74, 25, 62, 27}, ">", Op::Stop, 0, 0, 1});
        }
        if (!s.fault.empty())
            out.push_back({{12, 25, 150, 27}, "Reset fault", Op::ResetFault});
        for (unsigned input = 0; input < inputs; ++input)
            for (unsigned port = 0; port <= ports; ++port) {
                double bw = (width - 24) / (ports + 1), bh = (height - 65) / inputs;
                unsigned actual = input + firstInput;
                bool off = port == ports;
                std::string title = std::to_string(actual + 1) + ":" +
                                    (off ? "OFF" : std::to_string(port + firstPort + 1));
                out.push_back({{12 + port * bw, 55 + input * bh, bw - 4, bh - 8},
                               title,
                               off ? Op::Disconnect : Op::Route,
                               int(port + firstPort),
                               int(actual)});
            }
    }
    return out;
}
Screen::Screen(Application &app, unsigned width, unsigned height)
    : app_(app), width_(width), height_(height), pixels_(width * height), scratch_(480 * 480),
      generic_(480 * 480), columns_(width), footerPixels_(800 * 24) {
    static bool initialized = false;
    if (!initialized) {
        lv_init();
        initialized = true;
    }
    rotatorDisplay_ = display(scratch_);
    lv_display_set_default(rotatorDisplay_);
    panel_.create(false);
    genericDisplay_ = display(generic_);
    footerDisplay_ = display(footerPixels_, 800, 24);
    lv_display_set_default(footerDisplay_);
    auto *root = lv_screen_active();
    lv_obj_remove_style_all(root);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x162b39), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(root, false);
    auto field = [&](int x, int width, bool small = false) {
        auto *o = label(root, x, small ? 4 : 1, width, "", 14);
        lv_obj_set_style_text_font(o, small ? &lv_font_montserrat_14 : &panel_font_18, 0);
        lv_obj_set_height(o, 22);
        lv_label_set_long_mode(o, LV_LABEL_LONG_SCROLL_CIRCULAR);
        return o;
    };
    previousPage_ = field(4, 20);
    addresses_ = field(26, 288, true);
    memory_ = field(320, 175, true);
    errors_ = field(501, 157);
    settings_ = field(664, 112);
    lv_label_set_long_mode(settings_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_color(settings_, lv_color_hex(0x60debd), 0);
    nextPage_ = field(780, 20);
    app_.beforeChange([this](Millis now) { cancel(now); });
    layout_ = app_.config().layout;
    page_ = firstWidgetPage(layout_);
    viewport_.set(layout_.pages[page_], width_, height_);
}
void Screen::attachWifi(WifiService &service) {
    wifiService_ = &service;
    wifi_ = std::make_unique<WifiView>(app_, service, viewport_.page().widgets.empty());
    wifi_->onClose([this] {
        cancel(previous_);
        if (setup_) {
            setup_->language(wifi_->russian());
            setup_->mainScreen();
        }
    });
}
void Screen::attachSetup(MqttService &mqtt, DiscoveryService &discovery) {
    mqttService_ = &mqtt;
    setup_ = std::make_unique<SetupView>(app_, mqtt, discovery, jc4880p4Profile());
    if (wifi_) {
        wifi_->settingsNavigation(true);
        wifi_->language(std::string_view(app_.config().setup["language"] | "ru") == "ru");
    }
    setup_->onLanguage([this](bool ru) {
        if (wifi_)
            wifi_->language(ru);
    });
    if (wifi_)
        wifi_->onLanguage([this](bool ru) { setup_->language(ru); });
    setup_->onWifi([this] {
        if (wifi_)
            wifi_->open();
    });
    if (wifi_)
        wifi_->onSaved([this] {
            if (!setup_)
                return;
            setup_->language(wifi_->russian());
            wifi_->hide();
            if (!setupCompleted(app_.config()) && !hasWidgets(app_.config().layout)) {
                wizardStarted_ = true;
                setup_->start();
            } else
                setup_->mainScreen();
        });
    if (setupCompleted(app_.config()) || hasWidgets(app_.config().layout)) {
        wizardStarted_ = hasWidgets(app_.config().layout);
        if (wifi_)
            wifi_->hide();
        setup_->mainScreen();
    }
}
Screen::~Screen() {
    setup_.reset();
    wifi_.reset();
    app_.beforeChange({});
    lv_display_delete(genericDisplay_);
    lv_display_delete(rotatorDisplay_);
    lv_display_delete(footerDisplay_);
}
Reply Screen::command(const Widget &w, Op op, Millis now, double a, double b, int index, int input,
                      uint32_t gesture) {
    auto *device = app_.runtime().find(w.device);
    if (!device)
        return {{}, w.device, Result::Unavailable, {}};
    auto s = device->snapshot(now);
    Command c;
    c.device = w.device;
    c.request = "panel-" + std::to_string(++serial_);
    c.epoch = s.epoch;
    c.expires = now + 500;
    c.owner = "panel";
    c.op = op;
    c.a = a;
    c.b = b;
    c.index = index;
    c.input = input;
    c.gesture = gesture;
    c.serial = serial_;
    if (op == Op::Jog)
        c.expires = now + c.leaseMs;
    return app_.runtime().submit(c, now);
}
void Screen::cancel(Millis now) {
    if (setup_)
        setup_->cancelInput();
    if (wifi_)
        wifi_->cancelInput();
    contactDown_ = false;
    event(router_.cancel(), now);
    active_.clear();
    pressedButton_.clear();
    for (auto &[id, state] : states_)
        state.gesture.cancel();
}
void Screen::page(unsigned p, Millis now) {
    if (p >= layout_.pages.size())
        return;
    cancel(now);
    page_ = p;
    viewport_.set(layout_.pages[page_], width_, height_);
}
void Screen::touch(const Touch &touch) {
    if (contactDown_ && contact_ != touch.contact)
        return;
    if (touch.down && !contactDown_) {
        contact_ = touch.contact;
        contactDown_ = true;
    }
    if (!touch.down)
        contactDown_ = false;
    if (app_.config().layout.revision != layout_.revision) {
        cancel(touch.at);
        return;
    }
    if (setup_ && setup_->visible()) {
        auto scaled = touch;
        scaled.point = {touch.point.x * 800 / width_, touch.point.y * 480 / height_};
        setup_->touch(scaled);
        return;
    }
    if (wifi_ && wifi_->visible()) {
        auto scaled = touch;
        scaled.point = {touch.point.x * 800 / width_, touch.point.y * 480 / height_};
        wifi_->touch(scaled);
        return;
    }
    event(router_.sample(touch, viewport_, layout_.revision), touch.at);
}
void Screen::event(const GestureEvent &event, Millis now) {
    using E = GestureEvent::Type;
    if (event.type == E::Navigate) {
        if (event.local.y >= height_ - 24) {
            const double x = event.local.x * 800 / width_;
            if (wifi_ && x >= 664 && x < 776) {
                cancel(now);
                if (setup_)
                    setup_->openMenu();
                else
                    wifi_->open();
            } else if (x < 24 && page_ > 0)
                page(page_ - 1, now);
            else if (x >= 776 && page_ + 1 < layout_.pages.size())
                page(page_ + 1, now);
        }
        return;
    }
    if (event.type == E::Cancel)
        contactDown_ = false;
    if (event.widget.empty())
        return;
    auto it = std::find_if(viewport_.page().widgets.begin(), viewport_.page().widgets.end(),
                           [&](const Widget &w) { return w.id == event.widget; });
    if (it == viewport_.page().widgets.end())
        return;
    const auto &w = *it;
    auto *device = app_.runtime().find(w.device);
    if (!device)
        return;
    auto s = device->snapshot(now);
    if (event.type == E::Begin) {
        active_ = w.id;
        capturedEpoch_ = s.epoch;
        pressedButton_.clear();
    }
    auto &state = states_[w.id];
    if (event.type == E::Cancel || s.epoch != capturedEpoch_ ||
        ((w.type.starts_with("rotator")) && (!s.connected || s.ageMs > 1000))) {
        if (state.gesture.manualActive())
            command(w, Op::Release, now, 0, 0, 0, 0, event.gesture);
        state.gesture.cancel();
        return;
    }
    if (w.type == "rotator.full" || w.type == "rotator.compact") {
        bool down = event.type == E::Begin || event.type == E::Move;
        auto e = state.gesture.sample(down, uint16_t(std::clamp(event.local.x, 0., 479.)),
                                      uint16_t(std::clamp(event.local.y, 0., 479.)), state.geometry,
                                      now);
        if (e.manual)
            command(w, e.release ? Op::Release : Op::Jog, now, e.az, e.el, 0, 0, event.gesture);
        using A = forkrot::panel::TouchAction;
        switch (e.action) {
        case A::Stop:
            command(w, Op::Stop, now);
            break;
        case A::Mode:
            command(w, Op::Mode, now, 0, 0, s.mode == "manual" ? 1 : 0);
            break;
        case A::Axis:
            state.elevation = !state.elevation;
            break;
        case A::SpeedOpen:
            state.speed = true;
            break;
        case A::SpeedClose:
            state.speed = false;
            break;
        case A::SpeedValue:
            command(w, Op::Speed, now, e.percent, 0, e.axis);
            break;
        case A::Target: {
            const auto target = std::clamp(double(state.geometry.bearing(event.local.x, event.local.y)),
                                           state.elevation ? s.minimumEl : s.minimumAz,
                                           state.elevation ? s.maximumEl : s.maximumAz);
            command(w, Op::Target, now, state.elevation ? s.az : target,
                    state.elevation ? target : s.el);
            break;
        }
        default:
            break;
        }
    } else {
        auto buttons = widgetButtons(w, s, state.matrixPage);
        for (size_t i = 0; i < buttons.size(); ++i) {
            const auto &b = buttons[i];
            std::string key = std::to_string(i);
            if (event.type == E::Begin && b.rect.contains(event.local)) {
                pressedButton_ = key;
                if (b.op == Op::Stop && !b.navigation)
                    command(w, b.op, now, 0, 0, b.index, b.input);
            }
            if (event.type == E::Tap && pressedButton_ == key && b.rect.contains(event.local)) {
                if (b.navigation) {
                    unsigned groups = std::max(1u, (s.capabilities.ports + 7) / 8),
                             pages = groups * (w.type == "matrix.compact"
                                                   ? 1
                                                   : std::max(1u, (s.capabilities.inputs + 3) / 4));
                    state.matrixPage = (state.matrixPage + pages + b.navigation) % pages;
                } else if (b.op != Op::Stop)
                    command(w, b.op, now, 0, 0, b.index, b.input);
            }
        }
    }
}
void Screen::renderWidget(const Widget &w, const Snapshot &s) {
    const auto &spec = *widgetSpec(w.type);
    const uint16_t *source = generic_.data();
    auto &state = states_[w.id];
    if (w.type == "rotator.full") {
        lv_display_set_default(rotatorDisplay_);
        forkrot::PanelView v;
        v.visible = forkrot::DisplayName | forkrot::DisplayControllerAddress | forkrot::DisplayAxis;
        v.connectionIndicators = false;
        v.bottomModeButton = true;
        v.dualAxis = s.capabilities.el;
        v.enabled = s.connected && s.ageMs < 1000;
        v.elevation = state.elevation;
        v.speedScreen = state.speed;
        v.current = state.elevation ? s.el : s.az;
        v.secondaryCurrent = state.elevation ? s.az : s.el;
        v.feedback = std::isfinite(v.current);
        v.secondaryFeedback = std::isfinite(v.secondaryCurrent);
        v.target = state.elevation ? s.targetEl : s.targetAz;
        v.secondaryTarget = state.elevation ? s.targetAz : s.targetEl;
        v.targetValid = std::isfinite(v.target);
        v.secondaryTargetValid = std::isfinite(v.secondaryTarget);
        v.moving = v.movingNow = s.busy;
        v.autoMode = s.mode != "manual";
        v.minimum = state.elevation ? s.minimumEl : s.minimumAz;
        v.maximum = state.elevation ? s.maximumEl : s.maximumAz;
        v.tolerance = v.secondaryTolerance = 1;
        v.speedAvailable[0] = v.speedAvailable[1] = s.capabilities.variableSpeed;
        v.speedPercent[0] = std::isfinite(s.speedAz) ? unsigned(std::lround(s.speedAz)) : 0;
        v.speedPercent[1] = std::isfinite(s.speedEl) ? unsigned(std::lround(s.speedEl)) : 0;
        v.sourceId = s.epoch;
        for (char c : s.id)
            v.sourceId = v.sourceId * 31 + uint8_t(c);
        v.uncalibrated = !v.feedback;
        v.secondaryUncalibrated = !v.secondaryFeedback;
        snprintf(v.status, sizeof v.status, "%s%s", s.simulated ? "SIM · " : "", s.label.c_str());
        panel_.update(v);
        lv_refr_now(rotatorDisplay_);
        state.geometry = panel_.touchLayout();
        source = scratch_.data();
    } else {
        lv_display_set_default(genericDisplay_);
        auto *root = lv_screen_active();
        lv_obj_clean(root);
        lv_obj_remove_style_all(root);
        lv_obj_set_style_bg_color(root, lv_color_hex(0x0c1523), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
        label(root, 12, 5, int(spec.logicalWidth) - 24, s.label + (s.simulated ? " · SIM" : ""));
        if (w.type == "rotator.compact") {
            label(root, 12, 40, 296, "AZ " + number(s.az, "°") + "   EL " + number(s.el, "°"), 28);
            label(root, 12, 100, 296, "←   AZ / EL   →    STOP");
            state.geometry = {};
            state.geometry.width = 320;
            state.geometry.height = 160;
            state.geometry.current = {12, 30, 296, 65};
            state.geometry.stop = {225, 100, 90, 55};
            state.geometry.arrows[0] = {12, 100, 60, 55};
            state.geometry.arrows[1] = {150, 100, 60, 55};
            state.geometry.dualAxis = s.capabilities.el;
            state.geometry.enabled = s.connected;
            state.geometry.mode = {};
            state.geometry.target = {};
            state.geometry.innerRadius = 10000;
            state.geometry.outerRadius = 10001;
        } else if (w.type == "tuner.full") {
            label(root, 14, 53, 70, "SWR", 14);
            label(root, 90, 43, 200, number(s.swr), 32);
            label(root, 14, 105, 278, "FWD", 14);
            label(root, 14, 117, 278, number(s.forward, " W"), 32);
            label(root, 14, 184, 278, "REF", 14);
            label(root, 14, 196, 278, number(s.reflected, " W"), 32);
            for (unsigned i = 0; i < 2; ++i) {
                auto *bar = lv_bar_create(root);
                lv_obj_remove_style_all(bar);
                lv_bar_set_range(bar, 0, 1000);
                lv_obj_set_pos(bar, 14, i ? 238 : 159);
                lv_obj_set_size(bar, 278, 12);
                lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(bar, lv_color_hex(0x182839), 0);
                lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
                lv_obj_set_style_bg_color(bar, lv_color_hex(i ? 0xf0b85c : 0x64cfff),
                                          LV_PART_INDICATOR);
                lv_bar_set_value(
                    bar, int(ldg::meterFraction(i ? s.reflected : s.forward, 1000, false) * 1000),
                    LV_ANIM_OFF);
            }
            label(root, 14, 271, 278, "1000 W / " + s.mode, 14);
            label(root, 14, 301, 450, s.busy ? "Busy" : s.fault.empty() ? s.label : s.fault, 14);
        } else if (w.type == "tuner.compact") {
            label(root, 12, 40, 296, "SWR " + number(s.swr) + "   " + number(s.forward, " W"), 28);
        } else if (w.type == "value") {
            double n = w.parameter == "az"          ? s.az
                       : w.parameter == "el"        ? s.el
                       : w.parameter == "forward"   ? s.forward
                       : w.parameter == "reflected" ? s.reflected
                       : w.parameter == "swr"       ? s.swr
                                                    : NAN;
            label(root, 12, 50, 136, number(n), 28);
            label(root, 12, 110, 136, w.parameter);
        } else if (w.type == "status")
            label(root, 12, 50, 136, s.connected ? s.mode : "Offline");
        for (const auto &b : widgetButtons(w, s, state.matrixPage)) {
            auto *button = lv_obj_create(root);
            lv_obj_remove_style_all(button);
            lv_obj_set_pos(button, b.rect.x, b.rect.y);
            lv_obj_set_size(button, b.rect.w, b.rect.h);
            bool selected = (b.op == Op::Antenna && b.index == s.antenna) ||
                            (b.op == Op::Route && b.input >= 0 &&
                             unsigned(b.input) < s.routes.size() && s.routes[b.input] == b.index);
            lv_obj_set_style_bg_color(button,
                                      lv_color_hex(b.op == Op::Stop && !b.navigation ? 0x9f343e
                                                   : selected                        ? 0x246850
                                                                                     : 0x203b54),
                                      0);
            lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(button, 8, 0);
            label(button, 6, 8, b.rect.w - 12, b.text,
                  w.type == "tuner.full" || w.type.starts_with("matrix") ? 14 : 20);
        }
        if (!s.connected)
            label(root, 12, int(spec.logicalHeight) - 30, spec.logicalWidth - 24, "Offline", 20,
                  0xee8899);
        lv_refr_now(genericDisplay_);
    }
    auto t = viewport_.transform(w);
    blitFrame({source, 480 * 480}, spec.logicalWidth, spec.logicalHeight, 480,
              pixels_, width_, height_, t, columns_);
}
void Screen::render(Millis now) {
    if (app_.config().layout.revision != layout_.revision) {
        cancel(now);
        layout_ = app_.config().layout;
        states_.clear();
        page_ = std::min(page_, unsigned(layout_.pages.size() - 1));
        if (layout_.pages[page_].widgets.empty())
            page_ = firstWidgetPage(layout_);
        viewport_.set(layout_.pages[page_], width_, height_);
        if (setup_ && !app_.setupEditing() && (!wifi_ || !wifi_->visible()) &&
            (!setup_->visible() || setup_->currentPage() == SetupView::Page::Dashboard))
            setup_->mainScreen();
    }
    event(router_.expire(now), now);
    lv_tick_inc(now - previous_);
    previous_ = now;
    if (setup_) {
        auto wifiState = wifiService_ ? wifiService_->status() : WifiStatus{};
        if (!wizardStarted_ && !setupCompleted(app_.config()) && !hasWidgets(layout_) && wifiService_ &&
            wifiState.connected && !wifiState.trial) {
            wizardStarted_ = true;
            if (wifi_)
                wifi_->hide();
            setup_->start();
        }
        setup_->render(now);
        if (setup_->visible()) {
            if (!setup_->inputDown())
                contactDown_ = false;
            if (width_ == 800 && height_ == 480)
                std::copy(setup_->pixels().begin(), setup_->pixels().end(), pixels_.begin());
            else for (unsigned y = 0; y < height_; ++y)
                for (unsigned x = 0; x < width_; ++x)
                    pixels_[y * width_ + x] =
                        setup_->pixels()[(y * 480 / height_) * 800 + x * 800 / width_];
            return;
        }
    }
    if (wifi_) {
        wifi_->render(now);
        if (wifi_->visible()) {
            if (!wifi_->inputDown())
                contactDown_ = false;
            if (width_ == 800 && height_ == 480)
                std::copy(wifi_->pixels().begin(), wifi_->pixels().end(), pixels_.begin());
            else for (unsigned y = 0; y < height_; ++y)
                for (unsigned x = 0; x < width_; ++x)
                    pixels_[y * width_ + x] =
                        wifi_->pixels()[(y * 480 / height_) * 800 + x * 800 / width_];
            return;
        }
    }
    std::fill(pixels_.begin(), pixels_.end(), uint16_t(0x0842));
    for (const auto &w : viewport_.page().widgets)
        if (viewport_.visible(w)) {
            auto *d = app_.runtime().find(w.device);
            if (d)
                renderWidget(w, d->snapshot(now));
        }
    if (viewport_.page().widgets.empty()) {
        lv_display_set_default(genericDisplay_);
        auto *root = lv_screen_active();
        lv_obj_clean(root);
        lv_obj_remove_style_all(root);
        lv_obj_set_style_bg_color(root, lv_color_hex(0x0c1523), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
        label(root, 30, 70, 420, "Universal Shack Controller", 28);
        label(root, 30, 140, 420, notice_);
        lv_refr_now(genericDisplay_);
        unsigned left = width_ > 480 ? (width_ - 480) / 2 : 0;
        for (unsigned y = 0; y < std::min(height_, 480u); ++y)
            for (unsigned x = 0; x < std::min(width_, 480u); ++x)
                pixels_[y * width_ + x + left] = generic_[y * 480 + x];
    }
    renderFooter(now);
}
void Screen::renderFooter(Millis now) {
    const bool ru = wifi_ ? wifi_->russian()
                          : std::string_view(app_.config().setup["language"] | "ru") == "ru";
    const auto wifi = wifiService_ ? wifiService_->status() : WifiStatus{};
    std::string addresses = "IP " + (wifi.connected && !wifi.ip.empty() ? wifi.ip : "-");
    if (!diagnostics_.apIp.empty()) addresses += " AP " + diagnostics_.apIp;
    auto bytes = [](std::optional<size_t> value) {
        if (!value) return std::string("-");
        char text[32];
        if (*value >= 1024 * 1024)
            snprintf(text, sizeof text, "%.1fM", double(*value) / (1024 * 1024));
        else snprintf(text, sizeof text, "%zuK", *value / 1024);
        return std::string(text);
    };
    const auto memory = "RAM " + bytes(diagnostics_.freeRam) + " PSRAM " + bytes(diagnostics_.freePsram);
    std::string errors;
    auto append = [&](const std::string &text) {
        if (text.empty()) return;
        if (!errors.empty()) errors += " · ";
        errors += text;
    };
    append(diagnostics_.error);
    append(notice_);
    if (wifiService_) {
        if (!wifi.error.empty()) append(wifi.error);
        else if (!wifi.available) append("wifi_unavailable");
        else if (!wifi.connected && !wifi.connecting &&
                 !decodeWifi(app_.config().network).ssid.empty())
            append(ru ? "Wi-Fi: нет связи" : "Wi-Fi: offline");
    }
    if (mqttService_) {
        auto mqtt = mqttService_->status();
        if (!mqtt.error.empty()) append(mqtt.error);
        else if (!decodeMqtt(app_.config().network).host.empty() && !mqtt.connected && !mqtt.connecting)
            append(ru ? "MQTT: нет связи" : "MQTT: offline");
    }
    for (const auto &s : app_.runtime().snapshots(now)) {
        if (!s.fault.empty()) append(s.label + ": " + s.fault);
        else if (!s.connected || s.ageMs >= 1000)
            append(s.label + (ru ? ": нет связи" : ": offline"));
    }
    auto set = [](lv_obj_t *o, const std::string &text) {
        if (text != lv_label_get_text(o)) lv_label_set_text(o, text.c_str());
    };
    set(addresses_, addresses);
    set(memory_, memory);
    set(errors_, errors.empty() ? (ru ? "Ошибок нет" : "No errors") : errors);
    lv_obj_set_style_text_color(errors_, lv_color_hex(errors.empty() ? 0x8ea5b8 : 0xff6b6b), 0);
    set(settings_, wifi_ ? (ru ? "Настройки" : "Settings") : "");
    set(previousPage_, page_ > 0 ? "<" : "");
    set(nextPage_, page_ + 1 < layout_.pages.size() ? ">" : "");
    lv_timer_handler();
    lv_refr_now(footerDisplay_);
    const unsigned rows = std::min(height_, 24u);
    for (unsigned y = 0; y < rows; ++y)
        for (unsigned x = 0; x < width_; ++x) {
            auto &pixel = pixels_[(height_ - rows + y) * width_ + x];
            auto next = footerPixels_[y * 800 + x * 800 / width_];
            pixel = next;
        }
}
} // namespace usc
