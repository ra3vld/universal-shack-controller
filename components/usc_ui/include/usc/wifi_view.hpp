// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/pixel_buffer.hpp"
#include <span>
#include "usc/application.hpp"
#include "lvgl.h"
namespace usc {
// Local setup is independent of station widgets and owns its own pointer/display.
class WifiView {
  public:
    enum class Page {
        Home,
        Networks,
        Credentials,
        Address,
        Keyboard,
        Connecting,
        Connected,
        Guide,
        Hidden
    };

  private:
    Application &app_;
    WifiService &service_;
    Page page_ = Page::Home, keyboardReturn_ = Page::Credentials;
    WifiSettings draft_;
    WifiStatus status_;
    uint32_t revision_ = 0, layoutRevision_ = 0;
    Millis now_ = 0, lastInput_ = 0;
    bool dirty_ = true, down_ = false, reveal_ = false, pendingRelease_ = false;
    Point point_;
    unsigned field_ = 0;
    std::string error_, language_ = "ru";
    PixelBuffer pixels_;
    lv_display_t *display_ = nullptr;
    lv_indev_t *pointer_ = nullptr;
    lv_obj_t *root_ = nullptr, *textarea_ = nullptr;
    struct Action {
        WifiView *self;
        int id;
    };
    std::vector<std::unique_ptr<Action>> actions_;
    std::function<void()> saved_, closed_;
    std::function<void(bool)> languageChanged_;
    bool settingsNavigation_ = false;
    const char *tr(const char *ru, const char *en) const;
    bool hasWidgets() const;
    void build();
    void action(int);
    void edit(unsigned field, Page back);
    void setPage(Page);
    std::string &field();
    lv_obj_t *label(lv_obj_t *, int x, int y, int w, const std::string &, int size = 22,
                    uint32_t color = 0xe7eef5);
    lv_obj_t *box(int x, int y, int w, int h, uint32_t color = 0x142333);
    lv_obj_t *button(lv_obj_t *, int x, int y, int w, int h, const std::string &, int action,
                     bool primary = false);
    void heading(const std::string &, const std::string &);

  public:
    WifiView(Application &, WifiService &, bool welcome);
    ~WifiView();
    void open();
    void onClose(std::function<void()> callback) {
        closed_ = std::move(callback);
    }
    void language(bool ru) {
        if (russian() == ru)
            return;
        language_ = ru ? "ru" : "en";
        dirty_ = true;
    }
    void hide() {
        setPage(Page::Hidden);
    }
    bool russian() const {
        return language_ == "ru";
    }
    void onSaved(std::function<void()> callback) {
        saved_ = std::move(callback);
    }
    void settingsNavigation(bool value) {
        settingsNavigation_ = value;
        dirty_ = true;
    }
    void touch(const Touch &);
    void cancelInput();
    bool inputDown() const {
        return down_;
    }
    void onLanguage(std::function<void(bool)> callback) {
        languageChanged_ = std::move(callback);
    }
    bool visible() const {
        return page_ != Page::Hidden;
    }
    Page page() const {
        return page_;
    }
    const WifiSettings &draft() const {
        return draft_;
    }
    const auto &pixels() const {
        return pixels_;
    }
    lv_obj_t *root() const {
        return root_;
    }
    void render(Millis);
    // Draw the 24px navigation rail, retaining widget gesture ownership outside it.
    void navigation(std::span<uint16_t>, unsigned width, unsigned height);
};
} // namespace usc
