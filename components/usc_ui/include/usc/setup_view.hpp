// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/pixel_buffer.hpp"
#include <span>
#include <optional>
#include "usc/setup.hpp"
#include "usc/settings.hpp"
#include "lvgl.h"
namespace usc {
class SetupView {
  public:
    enum class Page {
        Hidden,
        Dashboard,
        Menu,
        Mqtt,
        MqttWait,
        Devices,
        Backend,
        Pwm,
        Expander,
        Parameters,
        Search,
        Remote,
        Pinout,
        PinPicker,
        ChannelPicker,
        Added,
        Controls,
        InputOptions,
        ButtonActions,
        RemoveDevices,
        RemoveConfirm,
        Placeholder,
        Keyboard,
        Restart,
        Conflict,
        Faults, EditDevices, SettingsGroups, SettingsFields, SettingChoices,
        LayoutList, WidgetEdit, WidgetAddDevice, WidgetAddType, WidgetSmallOptions, DisplayOptions, InputProfiles, InputCalibration,
        ButtonTarget, ButtonEdit, DigitalPicker, SignalBindings, ExpanderAddress
    };

  private:
    Application &app_;
    SetupCoordinator coordinator_;
    MqttService &mqtt_;
    DiscoveryService &discovery_;
    const BoardProfile &board_;
    Page page_ = Page::Hidden, keyboardBack_ = Page::Menu, pinBack_ = Page::Parameters;
    bool dirty_ = true, ru_ = true, down_ = false, pendingRelease_ = false, showSecret_ = false;
    bool buttons_ = true, joystick_ = false, encoder_ = false, joystickButton_ = false, testingMqtt_ = false;
    JsonDocument editDisplay_;
    unsigned editInput_=0;
    unsigned editButton_=0;
    bool moveButton_=false;
    JsonDocument digitalLocator_;
    Page digitalBack_=Page::InputProfiles;
    Page addressBack_=Page::InputProfiles;
    std::string editIo_;
    void openDigital(JsonVariantConst, Page);
    Configuration &digitalConfig();
    void buildDigitalEditor();
    Point point_;
    Millis now_ = 0, lastInput_ = 0, mqttAt_ = 0;
    MqttSettings mqttSettings_;
    DiscoveryStatus search_;
    SetupProposal proposal_;
    DeviceOptions options_;
    DiscoveredDevice remote_;
    SearchTransport transport_ = SearchTransport::Udp;
    unsigned selectedWire_ = 0;
    std::string error_, port_ = "1883", address_ = "32", remotePort_ = "4534", key_, user_,
                        password_, inputTarget_, buttonIo_, removeTarget_;
    std::string *editing_ = nullptr;
    std::string faults_, editTarget_, editGroup_, editValue_, editPath_;
    SettingField editField_;
    std::function<void()> pendingAction_;
    std::optional<unsigned> requestedPage_;
    unsigned editPage_ = 0, editWidget_ = 0;
    unsigned editBrightness_=100;
    uint32_t presentationRevision_=0;
    void buildEditors();
    void startEditor(bool layout);
    JsonVariant editDevice();
    JsonVariant editSetting(std::string_view);
    void changeWidget(const std::function<void(Widget &)> &);
    bool numeric_ = false, secret_ = false;
    lv_display_t *display_ = nullptr;
    lv_indev_t *pointer_ = nullptr;
    lv_obj_t *root_ = nullptr, *textarea_ = nullptr, *list_ = nullptr;
    int32_t restoreScroll_ = -1;
    PixelBuffer pixels_;
    struct Action {
        SetupView *self;
        int id;
        std::function<void()> choose;
    };
    std::vector<std::unique_ptr<Action>> actions_;
    std::function<void()> openWifi_;
    std::function<void(bool)> languageChanged_;
    std::string tr(const char *, const char *) const;
    void page(Page);
    void build();
    void buildMqttPage();
    void buildMqttWaitPage();
    void buildDevicesPage();
    void buildBackendPage();
    void buildPwmPage();
    void buildParametersPage();
    void buildSearchPage();
    void buildRemotePage();
    void buildPinoutPage();
    bool expanderDiagram(lv_obj_t *, int, int, JsonVariantConst, unsigned);
    void buildPinPickerPage();
    void buildChannelPickerPage();
    void buildAddedPage();
    void buildControlsPage();
    void buildInputOptionsPage();
    void buildButtonActionsPage();
    void buildRemoveDevicesPage();
    void buildRemoveConfirmPage();
    void buildPlaceholderPage();
    void buildRestartPage();
    void buildKeyboardPage();

    void action(int);
    void keyboard(std::string &, Page, bool numeric = false, bool secret = false);
    void prepareProposal();
    void finish();
    void begin(bool mqtt);
    void scan();
    lv_obj_t *label(lv_obj_t *, int, int, int, const std::string &, unsigned = 22,
                    uint32_t = 0xe7eef5);
    lv_obj_t *box(lv_obj_t *, int, int, int, int, uint32_t = 0x101f2d);
    lv_obj_t *button(lv_obj_t *, int, int, int, int, const std::string &, int, bool = false);
    lv_obj_t *choice(lv_obj_t *, int &, const std::string &, bool, std::function<void()>);
    void binarySwitch(lv_obj_t *, int &, const std::string &, bool,
                      const std::string &, const std::string &, std::function<void(bool)>,
                      bool enabled = true, bool rebuild = true);
    void numberChoices(lv_obj_t *, int &, const std::string &, unsigned, unsigned,
                       std::function<void(unsigned)>);
    lv_obj_t *list();
    void title(const std::string &);
    void footer(int, const std::string &, int, const std::string &);
    void connector();
    JsonVariant channelBinding();

  public:
    SetupView(Application &, MqttService &, DiscoveryService &, const BoardProfile &);
    ~SetupView();
    void openMenu();
    void faults(std::string text) { faults_ = std::move(text); }
    void openFaults() { app_.setupEditing(false); page(Page::Faults); }
    std::optional<unsigned> takeRequestedPage() { auto result=requestedPage_;requestedPage_.reset();return result; }
    void start();
    void addDevice();
    void mainScreen();
    void onWifi(std::function<void()> callback) {
        openWifi_ = std::move(callback);
    }
    void language(bool ru) {
        if (ru_ == ru)
            return;
        ru_ = ru;
        dirty_ = true;
    }
    void onLanguage(std::function<void(bool)> callback) {
        languageChanged_ = std::move(callback);
    }
    bool visible() const {
        return page_ != Page::Hidden;
    }
    bool inputDown() const {
        return down_;
    }
    Page currentPage() const {
        return page_;
    }
    void cancelInput();
    void touch(const Touch &);
    void render(Millis);
    const auto &pixels() const {
        return pixels_;
    }
    lv_obj_t *root() const {
        return root_;
    }
};
} // namespace usc
