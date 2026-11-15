// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/application.hpp"
#include "usc/setup_services.hpp"
#include "panel_ui.hpp"
#include <map>
namespace usc {
struct WidgetButton {
    Rect rect;
    std::string text;
    Op op;
    int index = 0, input = 0, navigation = 0;
};
std::vector<WidgetButton> widgetButtons(const Widget &, const Snapshot &, unsigned matrixPage = 0);
// Display-neutral canonical rendering; scaling and inverse hit testing use Viewport.
class WifiView;
class SetupView;
class Screen {
    Application &app_;
    std::unique_ptr<WifiView> wifi_;
    std::unique_ptr<SetupView> setup_;
    WifiService *wifiService_ = nullptr;
    bool wizardStarted_ = false;
    unsigned width_, height_;
    Layout layout_;
    unsigned page_ = 0;
    Viewport viewport_;
    GestureRouter router_;
    std::vector<uint16_t> pixels_, scratch_, generic_;
    std::vector<unsigned> columns_;
    lv_display_t *rotatorDisplay_ = nullptr, *genericDisplay_ = nullptr;
    forkrot::PanelUi panel_;
    struct State {
        forkrot::panel::TouchLayout geometry;
        forkrot::panel::TouchGesture gesture;
        bool elevation = false, speed = false;
        double draft = NAN;
        unsigned matrixPage = 0;
        uint64_t epoch = 0;
    };
    std::map<std::string, State> states_;
    uint32_t contact_ = 0;
    bool contactDown_ = false;
    uint32_t serial_ = 0;
    Millis previous_ = 0;
    std::string notice_;
    std::string active_, pressedButton_;
    uint64_t capturedEpoch_ = 0;
    void event(const GestureEvent &, Millis);
    Reply command(const Widget &, Op, Millis, double a = 0, double b = 0, int index = 0,
                  int input = 0, uint32_t gesture = 0);
    void renderWidget(const Widget &, const Snapshot &);

  public:
    Screen(Application &, unsigned width = 800, unsigned height = 480);
    ~Screen();
    void attachWifi(WifiService &);
    void attachSetup(MqttService &, DiscoveryService &);
    SetupView *setupView() const {
        return setup_.get();
    }
    WifiView *wifiView() const {
        return wifi_.get();
    }
    void render(Millis);
    void notice(std::string text) {
        notice_ = std::move(text);
    }
    void touch(const Touch &);
    void cancel(Millis);
    void page(unsigned, Millis);
    void scroll(double dx, double dy) {
        viewport_.scroll(dx, dy);
    }
    const auto &pixels() const {
        return pixels_;
    }
    const Viewport &viewport() const {
        return viewport_;
    }
    unsigned pageIndex() const {
        return page_;
    }
    unsigned width() const {
        return width_;
    }
    unsigned height() const {
        return height_;
    }
};
} // namespace usc
