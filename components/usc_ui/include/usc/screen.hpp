// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/pixel_buffer.hpp"
#include <span>
#include "usc/application.hpp"
#include "usc/setup_services.hpp"
#include "panel_ui.hpp"
#include <map>
#include <optional>
namespace usc {
struct WidgetButton {
    Rect rect;
    std::string text;
    Op op;
    int index = 0, input = 0, navigation = 0;
};
struct SystemDiagnostics {
    std::string apIp, error;
    std::optional<size_t> freeRam, freePsram;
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
    MqttService *mqttService_ = nullptr;
    SystemDiagnostics diagnostics_;
    bool wizardStarted_ = false;
    unsigned width_, height_;
    Layout layout_;
    unsigned page_ = 0;
    Viewport viewport_;
    GestureRouter router_;
    PixelBuffer pixels_, scratch_, generic_;
    std::vector<unsigned> columns_;
    uint32_t rotatorGeneration_ = 0, frameRevision_ = 0;
    bool forceComposite_ = true, frameChanged_ = false;
    Point composedOffset_;
    unsigned composedPage_ = UINT32_MAX;
    lv_display_t *rotatorDisplay_ = nullptr, *genericDisplay_ = nullptr;
    PixelBuffer footerPixels_;
    lv_display_t *footerDisplay_ = nullptr;
    lv_obj_t *addresses_ = nullptr, *memory_ = nullptr, *errors_ = nullptr,
             *settings_ = nullptr, *previousPage_ = nullptr, *nextPage_ = nullptr;
    forkrot::PanelUi panel_;
    lv_point_precise_t meterNeedles_[2][2]{};
    struct State {
        forkrot::panel::Presentation presentation;
        forkrot::panel::TouchLayout geometry;
        forkrot::panel::TouchGesture gesture;
        bool elevation = false, speed = false;
        unsigned matrixPage = 0;
        uint64_t epoch = 0;
        std::string selectedDevice;
        Snapshot painted;
        std::vector<uint16_t> raster;
        bool paintedElevation = false, paintedSpeed = false;
        unsigned paintedMatrixPage = 0;
        uint32_t panelGeneration = 0;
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
    Widget boundWidget(const Widget &) const;
    void nextRotator(const Widget &, Millis);
    Reply command(const Widget &, Op, Millis, double a = 0, double b = 0, int index = 0,
                  int input = 0, uint32_t gesture = 0, bool absoluteSpeed = false);
    void renderWidget(const Widget &, const Snapshot &);
    void renderFooter(Millis);
    bool syncLayout(Millis);

  public:
    Screen(Application &, unsigned width = 800, unsigned height = 480);
    ~Screen();
    void attachWifi(WifiService &);
    void attachSetup(MqttService &, DiscoveryService &);
    void diagnostics(SystemDiagnostics value) {
        diagnostics_ = std::move(value);
    }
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
    uint32_t frameRevision() const { return frameRevision_; }
};
} // namespace usc
