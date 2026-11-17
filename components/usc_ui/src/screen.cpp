#include "usc/screen.hpp"
#include "usc/frame.hpp"
#include "usc/wifi_view.hpp"
#include "usc/setup_view.hpp"
#include "display_fonts.hpp"
#include "meter_mapping.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#ifdef ESP_PLATFORM
// LVGL's fixed default pool cannot hold the dashboard and setup screens together.
// LV_USE_STDLIB_MALLOC is derived from a Kconfig choice, not a settable option.
static_assert(LV_USE_STDLIB_MALLOC == LV_STDLIB_CLIB,
              "Select CONFIG_LV_USE_CLIB_MALLOC=y and reconfigure the ESP-IDF build");
#endif
LV_FONT_DECLARE(crowpanel_font_22)
LV_FONT_DECLARE(crowpanel_font_28)
LV_FONT_DECLARE(panel_font_14)
LV_FONT_DECLARE(panel_font_18)
LV_FONT_DECLARE(panel_font_28)
LV_FONT_DECLARE(usc_setup_font_36)
LV_FONT_DECLARE(usc_widget_font_40)
LV_FONT_DECLARE(usc_widget_font_48)
LV_FONT_DECLARE(usc_widget_font_56)
LV_FONT_DECLARE(usc_widget_font_64)
LV_FONT_DECLARE(usc_widget_font_72)
LV_FONT_DECLARE(usc_widget_font_80)
LV_FONT_DECLARE(usc_widget_font_96)
LV_FONT_DECLARE(usc_widget_font_112)
LV_FONT_DECLARE(usc_widget_font_144)
LV_FONT_DECLARE(usc_widget_font_192)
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
void fittedButtonText(lv_obj_t *button, const WidgetButton &b, bool wrap) {
    auto *o = label(button, 0, 0, b.rect.w - 8, b.text);
    const int width = std::max(1, int(b.rect.w) - 8), height = std::max(1, int(b.rect.h) - 8);
    // Measure the actual glyphs, including Cyrillic, before selecting the largest face.
    // Выбираем максимальный шрифт по реальным размерам текста, включая кириллицу.
    for (auto *font : {&usc_widget_font_192, &usc_widget_font_144, &usc_widget_font_112, &usc_widget_font_96, &usc_widget_font_80,
                      &usc_widget_font_72, &usc_widget_font_64, &usc_widget_font_56,
                      &usc_widget_font_48, &usc_widget_font_40, &usc_setup_font_36,
                      &panel_font_28, &crowpanel_font_22, &panel_font_18, &panel_font_14, &ldg_font_10}) {
        if ((font == &usc_widget_font_192 || font == &usc_widget_font_144) &&
            b.text.find_first_not_of("0123456789") != std::string::npos) continue;
        const bool ascii=std::all_of(b.text.begin(),b.text.end(),[](unsigned char c){return c<128;});
        if(!ascii && font!=&usc_setup_font_36 && font!=&panel_font_28 &&
            font!=&crowpanel_font_22 && font!=&panel_font_18 && font!=&panel_font_14)continue;
        lv_point_t size;
        lv_text_get_size(&size, b.text.c_str(), font, 0, 0,
                         wrap ? width : LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_obj_set_style_text_font(o, font, 0);
        if (size.x <= width && size.y <= height) break;
    }
    lv_obj_set_width(o, width);
    lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_update_layout(o);
    lv_obj_center(o);
}
lv_display_t *display(std::span<uint16_t> buffer, uint32_t *generation = nullptr,
                      unsigned width = 480, unsigned height = 480) {
    auto *d = lv_display_create(width, height);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, buffer.data(), nullptr, buffer.size() * 2,
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_user_data(d, generation);
    lv_display_set_flush_cb(d, [](lv_display_t *d, const lv_area_t *, uint8_t *) {
        if (auto *generation = static_cast<uint32_t *>(lv_display_get_user_data(d))) ++*generation;
        lv_display_flush_ready(d);
    });
    return d;
}
} // namespace
std::vector<WidgetButton> widgetButtons(const Widget &w, const Snapshot &s, unsigned matrixPage) {
    if (w.type == "button") {
        std::string caption = name(w.action);
        switch (w.action) {
        case Op::TuneMemory: caption = "MEM TUNE"; break;
        case Op::TuneFull: caption = "FULL TUNE"; break;
        case Op::Antenna: case Op::Route: caption = "ANT " + std::to_string(w.index + 1); break;
        case Op::Preset: caption = "P" + std::to_string(w.index + 1); break;
        case Op::Stop: caption = "STOP"; break;
        case Op::Bypass: caption = "BYPASS"; break;
        case Op::Disconnect: caption = "GND"; break;
        case Op::Mode: caption = "MODE"; break;
        case Op::Confirm: caption = "OK"; break;
        case Op::ResetFault: caption = "RESET"; break;
        default: break;
        }
        return {{{12, 45, 136, 103},
                 w.parameter.empty() ? caption : w.parameter,
                 w.action,
                 w.index,
                 0}};
    }
    if (w.type == "tuner.full")
        return {{{154, 48, 152, 40}, "MEM TUNE", Op::TuneMemory},
                {{154, 96, 152, 40}, "FULL TUNE", Op::TuneFull},
                {{154, 144, 72, 54}, "ANT 1", Op::Antenna, 0},
                {{234, 144, 72, 54}, "ANT 2", Op::Antenna, 1},
                {{154, 206, 152, 36}, "BYPASS", Op::Bypass},
                {{154, 250, 152, 36},
                 s.mode,
                 Op::Mode,
                 s.mode == "auto"         ? 2
                 : s.mode == "controlled" ? 0
                                          : 1}};
    if (w.type == "tuner.compact")
        return {{{8, 99, 63, 45}, "TUNE", Op::TuneMemory},
                {{75, 99, 63, 45}, "BYP", Op::Bypass},
                {{142, 99, 48, 45}, "1", Op::Antenna, 0},
                {{194, 99, 48, 45}, "2", Op::Antenna, 1},
                {{246, 99, 66, 45}, s.mode, Op::Mode,
                 s.mode == "auto" ? 2 : s.mode == "controlled" ? 0 : 1}};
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
        double width = compact ? 320 : 480, height = compact ? 152 : 304;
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
                std::string title = off ? "GND" : std::to_string(port + firstPort + 1);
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
    const auto &rotator = *widgetSpec("rotator.full");
    rotatorDisplay_ = display(scratch_, &rotatorGeneration_, rotator.logicalWidth, rotator.logicalHeight);
    lv_display_set_default(rotatorDisplay_);
    panel_.create(false);
    genericDisplay_ = display(generic_);
    footerDisplay_ = display(footerPixels_, nullptr, 800, 24);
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
    panel_.cancelAnimations();
    setup_.reset();
    wifi_.reset();
    app_.beforeChange({});
    lv_display_delete(genericDisplay_);
    lv_display_delete(rotatorDisplay_);
    lv_display_delete(footerDisplay_);
}
Widget Screen::boundWidget(const Widget &configured) const {
    auto w=configured;
    auto i=states_.find(w.id);
    if(w.type=="rotator.full" && i!=states_.end() && !i->second.selectedDevice.empty())
        w.device=i->second.selectedDevice;
    return w;
}
void Screen::nextRotator(const Widget &w, Millis now) {
    auto snapshots=app_.runtime().snapshots(now);
    std::vector<std::string> ids;
    for(const auto &s:snapshots)if(s.kind==Kind::Rotator)ids.push_back(s.id);
    if(ids.size()<2)return;
    auto current=std::find(ids.begin(),ids.end(),w.device);
    const auto next=current==ids.end() || ++current==ids.end()?ids.front():*current;
    auto &state=states_[w.id];
    // Selection is local to this widget and changes only after a completed tap.
    // Выбор локален для виджета и меняется только после завершённого нажатия.
    state.selectedDevice=next;
    state.elevation=false;state.speed=false;
    state.gesture={};state.geometry={};state.geometry.enabled=false;
    active_.clear();forceComposite_=true;
}
Reply Screen::command(const Widget &w, Op op, Millis now, double a, double b, int index, int input,
                      uint32_t gesture, bool absoluteSpeed) {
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
    c.absoluteSpeed = absoluteSpeed;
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
            } else if (setup_ && x >= 440 && x < 664) {
                cancel(now);
                setup_->openFaults();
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
    const auto w = boundWidget(*it);
    auto *device = app_.runtime().find(w.device);
    if (!device)
        return;
    auto s = device->snapshot(now);
    if (event.type == E::Begin) {
        active_ = w.id;
        capturedEpoch_ = s.epoch;
        pressedButton_.clear();
        // The router emits Begin only after neutral rearming; this is a new contact.
        // После нейтрального состояния маршрутизатор начинает новый контакт.
        states_[w.id].gesture = {};
    }
    auto &state = states_[w.id];
    if(w.type=="status" && event.type==E::Tap && setup_){cancel(now);setup_->openFaults();return;}
    if (event.type == E::Cancel || s.epoch != capturedEpoch_) {
        if (state.gesture.manualActive())
            command(w, Op::Release, now, 0, 0, 0, 0, event.gesture);
        state.gesture.cancel();
        return;
    }
    if (w.type == "rotator.full" || w.type == "rotator.compact") {
        bool down = event.type == E::Begin || event.type == E::Move;
        auto geometry=state.geometry;
        if(!s.connected || s.ageMs>=1000) {
            geometry.enabled=false;
            if(state.gesture.manualActive()) {
                command(w,Op::Release,now,0,0,0,0,event.gesture);
                state.gesture.cancel();return;
            }
        }
        auto e = state.gesture.sample(down, uint16_t(std::clamp(event.local.x, 0., 479.)),
                                      uint16_t(std::clamp(event.local.y, 0., 479.)), geometry,
                                      now);
        if (w.type == "rotator.compact" && state.elevation && e.absoluteSpeed)
            std::swap(e.az, e.el);
        if (e.manual)
            command(w, e.release ? Op::Release : Op::Jog, now, e.az, e.el, 0, 0, event.gesture, e.absoluteSpeed);
        using A = forkrot::panel::TouchAction;
        switch (e.action) {
        case A::NextDevice:
            if(event.type==E::Tap)nextRotator(w,now);
            break;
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
        case A::Confirm:
            command(w, Op::Confirm, now);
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
namespace {
bool sameValue(double a, double b) {
    return a == b || (!std::isfinite(a) && !std::isfinite(b));
}
// Only presentation fields are cached; input validation still uses live runtime state.
// Кэшируются только поля изображения; проверки ввода используют текущее состояние.
bool sameVisual(const Snapshot &a, const Snapshot &b) {
    return a.id == b.id && a.label == b.label && a.epoch == b.epoch &&
           a.connected == b.connected && (a.ageMs < 1000) == (b.ageMs < 1000) &&
           a.busy == b.busy && a.simulated == b.simulated && a.mode == b.mode &&
           a.pendingAz == b.pendingAz && a.pendingEl == b.pendingEl &&
           a.fault == b.fault && a.antenna == b.antenna && a.routes == b.routes && a.band==b.band &&
           a.capabilities.az == b.capabilities.az && a.capabilities.el == b.capabilities.el &&
           a.capabilities.variableSpeed == b.capabilities.variableSpeed &&
           a.capabilities.memoryTune == b.capabilities.memoryTune &&
           a.capabilities.fullTune == b.capabilities.fullTune &&
           a.capabilities.bypass == b.capabilities.bypass &&
           a.capabilities.ports == b.capabilities.ports && a.capabilities.inputs == b.capabilities.inputs &&
           sameValue(a.az, b.az) && sameValue(a.el, b.el) &&
           sameValue(a.targetAz, b.targetAz) && sameValue(a.targetEl, b.targetEl) &&
           sameValue(a.speedAz, b.speedAz) && sameValue(a.speedEl, b.speedEl) &&
           sameValue(a.minimumAz, b.minimumAz) && sameValue(a.maximumAz, b.maximumAz) &&
           sameValue(a.minimumEl, b.minimumEl) && sameValue(a.maximumEl, b.maximumEl) &&
           sameValue(a.forward, b.forward) && sameValue(a.reflected, b.reflected) && sameValue(a.swr, b.swr);
}
} // namespace
// Compare only values drawn by generic widgets; live command state stays untouched.
// Сравниваются только отображаемые значения; состояние команд не меняется.
Snapshot widgetVisual(const Widget &w, const Snapshot &s) {
    auto v = s;
    if (w.type == "button" || w.type == "status" || w.type == "value") {
        v.az = v.el = v.targetAz = v.targetEl = v.speedAz = v.speedEl = NAN;
        v.minimumAz = v.maximumAz = v.minimumEl = v.maximumEl = NAN;
        v.forward = v.reflected = v.swr = NAN;
        if (w.type == "value") {
            if (w.parameter == "az") v.az = s.az;
            else if (w.parameter == "el") v.el = s.el;
            else if (w.parameter == "forward") v.forward = s.forward;
            else if (w.parameter == "reflected") v.reflected = s.reflected;
            else if (w.parameter == "swr") v.swr = s.swr;
            else if (w.parameter == "speedAz") v.speedAz = s.speedAz;
            else if (w.parameter == "speedEl") v.speedEl = s.speedEl;
        }
    }
    return v;
}
void Screen::renderWidget(const Widget &w, const Snapshot &s) {
    const auto &spec = *widgetSpec(w.type);
    JsonVariantConst deviceConfig;
    for(auto device:app_.config().devices.as<JsonArrayConst>())if(w.device==(device["id"]|""))deviceConfig=device;
    const double meterScale=deviceConfig["meterScale"]|1000.;
    const bool meterLog=deviceConfig["meterLog"]|false;
    const bool needleMeter=std::string_view(deviceConfig["meterStyle"]|"bar")=="needle";
    const uint16_t *source = generic_.data();
    auto &state = states_[w.id];
    const auto visual = widgetVisual(w, s);
    if (!w.type.starts_with("rotator.") && !state.raster.empty() && sameVisual(state.painted, visual) &&
        state.paintedElevation == state.elevation && state.paintedSpeed == state.speed &&
        state.paintedMatrixPage == state.matrixPage) {
        if (!forceComposite_) return;
        blitFrame(state.raster, spec.logicalWidth, spec.logicalHeight, spec.logicalWidth,
                  pixels_, width_, viewport_.contentHeight(), viewport_.transform(w), columns_);
        frameChanged_ = true;
        return;
    }
    if (w.type == "rotator.full") {
        lv_display_set_default(rotatorDisplay_);
        forkrot::PanelView v;
        v.visible = forkrot::DisplayName | forkrot::DisplayControllerAddress | forkrot::DisplayAxis;
        v.connectionIndicators = false;
        v.bottomModeButton = true;
        v.deviceSelector = true;
        snprintf(v.hudName,sizeof v.hudName,"%s",s.label.c_str());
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
        v.pending = state.elevation ? s.pendingEl : s.pendingAz;
        v.secondaryPending = state.elevation ? s.pendingAz : s.pendingEl;
        v.targetValid = std::isfinite(v.target);
        v.secondaryTargetValid = std::isfinite(v.secondaryTarget);
        // Validity flags carry unknown values; finite placeholders keep view equality stable.
        // Неизвестность задаётся флагами, конечные числа сохраняют стабильное сравнение вида.
        if (!v.feedback) v.current = 0;
        if (!v.secondaryFeedback) v.secondaryCurrent = 0;
        if (!v.targetValid) v.target = 0;
        if (!v.secondaryTargetValid) v.secondaryTarget = 0;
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
        snprintf(v.status, sizeof v.status, "%s", s.simulated ? "SIM" : "");
        panel_.update(v, &state.presentation);
        lv_refr_now(rotatorDisplay_);
        state.geometry = panel_.touchLayout();
        source = scratch_.data();
    } else {
        lv_display_set_default(genericDisplay_);
        // The PPA fill backend requires a contiguous image stride.
        // Для заливки PPA шаг строк должен совпадать с шириной изображения.
        lv_display_set_resolution(genericDisplay_, spec.logicalWidth, spec.logicalHeight);
        lv_display_set_buffers_with_stride(genericDisplay_, generic_.data(), nullptr,
            generic_.size() * 2, unsigned(spec.logicalWidth) * 2, LV_DISPLAY_RENDER_MODE_DIRECT);
        auto *root = lv_screen_active();
        lv_obj_clean(root);
        lv_obj_remove_style_all(root);
        lv_obj_set_style_bg_color(root, lv_color_hex(0x0c1523), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
        auto *heading = label(root, 12, 5, int(spec.logicalWidth) - 24,
                              s.label + (s.simulated ? " · SIM" : "") +
                              (!s.connected && w.type != "tuner.full" ? " · Offline" : ""),
                              20, s.connected ? 0xe4edf6 : 0xee8899);
        lv_label_set_long_mode(heading, LV_LABEL_LONG_DOT);
        if (w.type == "rotator.compact") {
            forkrot::PanelView v;
            v.sourceId = s.epoch;
            for (auto c : s.id) v.sourceId = v.sourceId * 31 + uint8_t(c);
            v.current = state.elevation ? s.el : s.az;
            v.elevation = state.elevation;
            v.dualAxis = s.capabilities.el;
            v.secondaryCurrent = state.elevation ? s.az : s.el;
            v.secondaryFeedback = std::isfinite(v.secondaryCurrent);
            v.feedback = std::isfinite(v.current);
            v.movingNow = s.busy;
            const auto shown = state.presentation.update(v, previous_);
            label(root, 12, 34, 296, std::string(state.elevation ? "EL " : "AZ ") +
                  number(shown.current.position, "°"), 28);
            label(root, 12, 75, 296, "<     AZ/EL     >      STOP", 20);
            label(root, 12, 126, 296, "SWIPE: SPEED", 14);
            state.geometry = {};
            state.geometry.width = 320;
            state.geometry.height = spec.logicalHeight;
            state.geometry.current = {12, 28, 296, 40};
            state.geometry.stop = {225, 73, 90, 48};
            state.geometry.axis = {76, 73, 72, 48};
            state.geometry.arrows[state.elevation ? 3 : 0] = {8, 73, 60, 48};
            state.geometry.arrows[state.elevation ? 2 : 1] = {154, 73, 60, 48};
            state.geometry.dualAxis = s.capabilities.el;
            state.geometry.enabled = s.connected && s.ageMs < 1000;
            state.geometry.mode = {};
            state.geometry.target = {};
            state.geometry.innerRadius = 10000;
            state.geometry.outerRadius = 10001;
        } else if (w.type == "tuner.full") {
            auto *swrCaption = label(root, 8, 32, 140, "SWR", 14);
            lv_obj_set_style_text_align(swrCaption, LV_TEXT_ALIGN_CENTER, 0);
            auto *swrValue = label(root, 8, 48, 140, std::isfinite(s.swr)?number(s.swr):"--", 28,
                                  s.swr>2?0xff6b6b:s.swr>1.5?0xf0b85c:0xe4edf6);
            lv_obj_set_style_text_font(swrValue, &usc_widget_font_56, 0);
            lv_obj_set_style_text_align(swrValue, LV_TEXT_ALIGN_CENTER, 0);
            for (unsigned i = 0; i < 2; ++i) {
                const int x = needleMeter ? 8 : 8 + int(i) * 70;
                auto *caption = label(root, x, needleMeter ? 102 + int(i)*88 : 112, needleMeter ? 140 : 70, i ? "REF" : "FWD", 14);
                lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
                const double fraction=ldg::meterFraction(i ? s.reflected : s.forward,meterScale,meterLog);
                if (needleMeter) {
                    auto *arc=lv_arc_create(root);
                    lv_obj_set_pos(arc,28,116+int(i)*88);lv_obj_set_size(arc,100,100);
                    lv_arc_set_bg_angles(arc,180,360);lv_arc_set_range(arc,0,1000);
                    lv_arc_set_value(arc,0);lv_obj_remove_style(arc,nullptr,LV_PART_KNOB);
                    lv_obj_set_style_arc_width(arc,4,LV_PART_MAIN);
                    lv_obj_set_style_arc_color(arc,lv_color_hex(0x294359),LV_PART_MAIN);
                    lv_obj_set_style_arc_opa(arc,LV_OPA_TRANSP,LV_PART_INDICATOR);
                    const double angle=3.141592653589793*(1+fraction);
                    meterNeedles_[i][0]={50,50};
                    meterNeedles_[i][1]={lv_value_precise_t(50+46*std::cos(angle)),lv_value_precise_t(50+46*std::sin(angle))};
                    auto *line=lv_line_create(root);lv_obj_set_pos(line,28,116+int(i)*88);
                    lv_line_set_points(line,meterNeedles_[i],2);lv_obj_set_style_line_width(line,3,0);
                    lv_obj_set_style_line_color(line,lv_color_hex(i?0xf0b85c:0x64cfff),0);
                } else {
                auto *bar = lv_bar_create(root);
                lv_obj_remove_style_all(bar);
                lv_bar_set_range(bar, 0, 1000);
                lv_bar_set_orientation(bar, LV_BAR_ORIENTATION_VERTICAL);
                lv_obj_set_pos(bar, x + 23, 137);
                lv_obj_set_size(bar, 24, 112);
                lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(bar, lv_color_hex(0x182839), 0);
                lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
                lv_obj_set_style_bg_color(bar, lv_color_hex(i ? 0xf0b85c : 0x64cfff),
                                          LV_PART_INDICATOR);
                lv_bar_set_value(
                    bar, int(ldg::meterFraction(i ? s.reflected : s.forward, meterScale, meterLog) * 1000),
                    LV_ANIM_OFF);
                }
                const auto power = i ? s.reflected : s.forward;
                // The small meter face has no em dash glyph. / В мелком шрифте шкал нет длинного тире.
                auto reading = std::isfinite(power) ? number(power, " W") : "-- W";
                if (auto decimal = reading.find(".0 W"); decimal != std::string::npos)
                    reading.erase(decimal, 2);
                auto *value = label(root, x, needleMeter ? 168+int(i)*88 : 257, needleMeter ? 140 : 70, reading, 14);
                lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_CENTER, 0);
            }
            auto *range = label(root, 8, 281, 140, (s.band.empty()?"":s.band+" ")+"0-" + std::to_string(int(meterScale)) + " W", 14);
            lv_obj_set_style_text_align(range, LV_TEXT_ALIGN_CENTER, 0);
            auto *status = label(root, 154, 288, 152,
                  !s.connected ? "Offline" : s.busy ? "Busy" : s.fault.empty() ? s.label : s.fault,
                  14, !s.connected || !s.fault.empty() ? 0xee8899 : 0xe4edf6);
            lv_label_set_long_mode(status, LV_LABEL_LONG_DOT);
        } else if (w.type == "tuner.compact") {
            label(root, 12, 40, 296, "SWR " + number(s.swr) + "   " + number(s.forward, " W"), 28);
        } else if (w.type == "value") {
            double n = w.parameter == "az"          ? s.az
                       : w.parameter == "el"        ? s.el
                       : w.parameter == "forward"   ? s.forward
                       : w.parameter == "reflected" ? s.reflected
                       : w.parameter == "speedAz"   ? s.speedAz
                       : w.parameter == "speedEl"   ? s.speedEl
                       : w.parameter == "swr"       ? s.swr
                       : w.parameter == "route" && w.index>=0 && unsigned(w.index)<s.routes.size() ? s.routes[w.index]+1
                                                    : NAN;
            label(root, 12, 50, 136, number(n), 28);
            label(root, 12, 110, 136, w.parameter);
        } else if (w.type == "status")
            label(root, 12, 50, 136, s.connected ? s.mode : "Offline");
        for (auto b : widgetButtons(w, s, state.matrixPage)) {
            if(s.kind==Kind::Tuner && b.op==Op::Antenna && (w.type!="button" || w.parameter.empty()))
                if(auto name=deviceConfig["antennaNames"][b.index];name.is<const char *>())b.text=name.as<std::string>();
            auto *button = lv_obj_create(root);
            lv_obj_remove_style_all(button);
            lv_obj_set_pos(button, b.rect.x, b.rect.y);
            lv_obj_set_size(button, b.rect.w, b.rect.h);
            bool selected = (b.op == Op::Antenna && b.index == s.antenna) ||
                            (b.op == Op::Bypass && s.mode == "bypass") ||
                            (b.op == Op::Disconnect && b.input >= 0 &&
                             unsigned(b.input) < s.routes.size() && s.routes[b.input] < 0) ||
                            (b.op == Op::Route && b.input >= 0 &&
                             unsigned(b.input) < s.routes.size() && s.routes[b.input] == b.index);
            lv_obj_set_style_bg_color(button,
                                      lv_color_hex(b.op == Op::Stop && !b.navigation ? 0x9f343e
                                                   : selected                        ? 0x246850
                                                                                     : 0x203b54),
                                      0);
            lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(button, 8, 0);
            if (w.type.starts_with("matrix") || w.type.starts_with("tuner") || w.type == "button")
                fittedButtonText(button, b, w.type == "button");
            else
                label(button, 6, 8, b.rect.w - 12, b.text, w.type == "tuner.full" ? 14 : 20);
        }
        lv_refr_now(genericDisplay_);
    }
    auto t = viewport_.transform(w);
    // The original panel has smoothing/animations.
    // Исходная панель содержит сглаживание и анимации.
    if (w.type == "rotator.full") {
        if (!forceComposite_ && state.panelGeneration == rotatorGeneration_) return;
        blitFrame({source, 480 * 480}, spec.logicalWidth, spec.logicalHeight, 480,
                  pixels_, width_, viewport_.contentHeight(), t, columns_);
        state.panelGeneration = rotatorGeneration_;
        frameChanged_ = true;
        return;
    }
    state.raster.resize(spec.logicalWidth * spec.logicalHeight);
    for (unsigned y = 0; y < spec.logicalHeight; ++y)
        std::copy_n(source + y * unsigned(spec.logicalWidth), spec.logicalWidth,
                    state.raster.data() + y * unsigned(spec.logicalWidth));
    state.painted = visual;
    state.paintedElevation = state.elevation;
    state.paintedSpeed = state.speed;
    state.paintedMatrixPage = state.matrixPage;
    blitFrame(state.raster, spec.logicalWidth, spec.logicalHeight, spec.logicalWidth,
              pixels_, width_, viewport_.contentHeight(), t, columns_);
    frameChanged_ = true;
}
bool Screen::syncLayout(Millis now) {
    if (app_.config().layout.revision != layout_.revision) {
        forceComposite_ = true;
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
        return true;
    }
    return false;
}
void Screen::render(Millis now) {
    syncLayout(now);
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
        if(syncLayout(now))setup_->render(now);
        if(auto requested=setup_->takeRequestedPage())page(*requested,now);
        if (setup_->visible()) {
            forceComposite_ = true;
            if (!setup_->inputDown())
                contactDown_ = false;
            if (width_ == 800 && height_ == 480)
                std::copy(setup_->pixels().begin(), setup_->pixels().end(), pixels_.begin());
            else for (unsigned y = 0; y < height_; ++y)
                for (unsigned x = 0; x < width_; ++x)
                    pixels_[y * width_ + x] =
                        setup_->pixels()[(y * 480 / height_) * 800 + x * 800 / width_];
            ++frameRevision_;
            return;
        }
    }
    if (wifi_) {
        wifi_->render(now);
        if (wifi_->visible()) {
            forceComposite_ = true;
            if (!wifi_->inputDown())
                contactDown_ = false;
            if (width_ == 800 && height_ == 480)
                std::copy(wifi_->pixels().begin(), wifi_->pixels().end(), pixels_.begin());
            else for (unsigned y = 0; y < height_; ++y)
                for (unsigned x = 0; x < width_; ++x)
                    pixels_[y * width_ + x] =
                        wifi_->pixels()[(y * 480 / height_) * 800 + x * 800 / width_];
            ++frameRevision_;
            return;
        }
    }
    auto offset = viewport_.offset();
    forceComposite_ |= composedPage_ != page_ || composedOffset_.x != offset.x || composedOffset_.y != offset.y;
    frameChanged_ = forceComposite_;
    if (forceComposite_) std::fill(pixels_.begin(), pixels_.end(), uint16_t(0x0842));
    for (const auto &w : viewport_.page().widgets)
        if (viewport_.visible(w)) {
            auto selected=boundWidget(w);
            auto *d = app_.runtime().find(selected.device);
            if (d)
                renderWidget(selected, d->snapshot(now));
        }
    if (viewport_.page().widgets.empty()) {
        frameChanged_ = true;
        lv_display_set_default(genericDisplay_);
        lv_display_set_resolution(genericDisplay_, 480, 480);
        lv_display_set_buffers_with_stride(genericDisplay_, generic_.data(), nullptr,
            generic_.size() * 2, 480 * 2, LV_DISPLAY_RENDER_MODE_DIRECT);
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
    composedOffset_ = offset;
    composedPage_ = page_;
    forceComposite_ = false;
    if (frameChanged_) ++frameRevision_;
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
    if (setup_) setup_->faults(errors);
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
            frameChanged_ |= pixel != next;
            pixel = next;
        }
}
} // namespace usc
