// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/setup_view.hpp"
#include "usc/native_form.hpp"
#include "usc/inputs.hpp"
#include <algorithm>
#include <charconv>
#include <cstdio>
LV_FONT_DECLARE(crowpanel_font_22)
LV_FONT_DECLARE(panel_font_18)
LV_FONT_DECLARE(panel_font_28)
LV_FONT_DECLARE(usc_setup_font_36)
namespace usc {
namespace {
constexpr uint32_t accent = 0x60debd, muted = 0x8ea5b8;
unsigned number(const std::string &s) {
    unsigned v = 0;
    auto p = std::from_chars(s.data(), s.data() + s.size(), v);
    return p.ec == std::errc{} && p.ptr == s.data() + s.size() ? v : 0;
}
std::string errorText(const std::string &code, bool ru) {
    struct E {
        const char *code, *ru, *en;
    };
    for (auto e :
         {E{"no_free_pins", "Недостаточно свободных контактов. Используйте расширитель.",
            "Not enough free pins. Use an expander."},
          E{"config_conflict", "Конфигурация изменилась. Откройте мастер заново.",
            "Configuration changed. Reopen setup."},
          E{"mqtt_host", "Введите адрес брокера без mqtt://",
            "Enter a broker host without mqtt://"},
          E{"mqtt_port", "Порт должен быть от 1 до 65535", "Port must be 1 to 65535"},
          E{"mqtt_auth", "Брокер отклонил имя или пароль", "Broker rejected the credentials"},
          E{"mqtt_timeout", "Брокер не ответил. Проверьте адрес, порт и TLS.",
            "No broker response. Check host, port and TLS."},
          E{"mqtt_tls", "Ошибка проверки TLS-сертификата", "TLS certificate verification failed"},
          E{"mqtt_unavailable", "MQTT недоступен", "MQTT is unavailable"},
          E{"udp_peer_key_required", "Для USC по UDP нужен ключ не короче 16 символов",
            "USC UDP needs a key of at least 16 characters"},
          E{"remote_fields", "Проверьте адрес, порт и идентификатор устройства",
            "Check the host, port and device ID"},
          E{"input_target", "Выберите устройство", "Choose a device"},
          E{"no_free_input_channel", "Нет свободных входов PCF8575", "No free PCF8575 inputs"},
          E{"tci_address", "Введите адрес TCI", "Enter the TCI address"},
          E{"controls_empty", "Выберите кнопки или джойстик", "Choose buttons or joystick"},
          E{"device_already_added", "Это устройство уже добавлено", "This device is already added"},
          E{"storage_verify", "Не удалось сохранить настройки", "Could not save settings"}})
        if (code == e.code)
            return ru ? e.ru : e.en;
    return ru ? "Не удалось применить настройки. Проверьте параметры устройства."
              : "Could not apply settings. Check the device parameters.";
}
} // namespace
std::string SetupView::tr(const char *ru, const char *en) const {
    return ru_ ? ru : en;
}
SetupView::SetupView(Application &app, MqttService &mqtt, DiscoveryService &discovery,
                     const BoardProfile &board)
    : app_(app), coordinator_(app, board), mqtt_(mqtt), discovery_(discovery), board_(board),
      pixels_(800 * 480) {
    ru_ = std::string_view(app_.config().setup["language"] | "ru") == "ru";
    display_ = lv_display_create(800, 480);
    lv_display_set_color_format(display_, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display_, pixels_.data(), nullptr, pixels_.size() * 2,
                           LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(
        display_, [](lv_display_t *d, const lv_area_t *, uint8_t *) { lv_display_flush_ready(d); });
    root_ = lv_display_get_screen_active(display_);
    pointer_ = lv_indev_create();
    lv_indev_set_type(pointer_, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer_, display_);
    lv_indev_set_mode(pointer_, LV_INDEV_MODE_EVENT);
    lv_indev_set_user_data(pointer_, this);
    lv_indev_set_read_cb(pointer_, [](lv_indev_t *i, lv_indev_data_t *data) {
        auto &s = *static_cast<SetupView *>(lv_indev_get_user_data(i));
        data->point = {int32_t(s.point_.x), int32_t(s.point_.y)};
        data->state = s.down_ ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    });
}
SetupView::~SetupView() {
    lv_indev_delete(pointer_);
    lv_display_delete(display_);
}
void SetupView::page(Page p) {
    page_ = p;
    dirty_ = true;
}
void SetupView::cancelInput() {
    down_ = false;
    pendingRelease_ = true;
    lv_indev_reset(pointer_, nullptr);
}
void SetupView::touch(const Touch &t) {
    now_ = lastInput_ = t.at;
    if (!t.healthy) {
        cancelInput();
        return;
    }
    if (pendingRelease_) {
        down_ = false;
        lv_indev_read(pointer_);
        pendingRelease_ = false;
    }
    point_ = t.point;
    down_ = t.down;
    lv_indev_read(pointer_);
}
void SetupView::openMenu() {
    app_.setupEditing(false);
    error_.clear();
    page(Page::Menu);
}
void SetupView::mainScreen() {
    app_.setupEditing(false);
    bool any = false;
    for (auto &p : app_.config().layout.pages)
        any |= !p.widgets.empty();
    page(any ? Page::Hidden : Page::Dashboard);
}
void SetupView::begin(bool mqtt) {
    coordinator_.begin(now_);
    coordinator_.edit().setup["language"] = ru_ ? "ru" : "en";
    mqttSettings_ = decodeMqtt(coordinator_.draft().network);
    port_ = std::to_string(mqttSettings_.port);
    error_.clear();
    proposal_ = SetupProposal();
    page(mqtt ? Page::Mqtt : Page::Devices);
}
void SetupView::start() {
    begin(true);
}
void SetupView::addDevice() {
    begin(false);
}
void SetupView::finish() {
    discovery_.cancel();
    coordinator_.edit().setup["language"] = ru_ ? "ru" : "en";
    if (!coordinator_.finish(now_, error_)) {
        if (error_ == "config_conflict")
            page(Page::Conflict);
        dirty_ = true;
        return;
    }
    mqtt_.keep();
    page(app_.restartRequested() ? Page::Restart : Page::Hidden);
    if (!app_.restartRequested())
        mainScreen();
}
void SetupView::scan() {
    if (discovery_.scan(transport_, options_.kind, error_)) {
        search_ = discovery_.status();
        page(Page::Search);
    } else
        dirty_ = true;
}
void SetupView::keyboard(std::string &value, Page back, bool numeric, bool secret) {
    editing_ = &value;
    keyboardBack_ = back;
    numeric_ = numeric;
    secret_ = secret;
    showSecret_ = false;
    page(Page::Keyboard);
}
lv_obj_t *SetupView::label(lv_obj_t *parent, int x, int y, int w, const std::string &text,
                           unsigned size, uint32_t color) {
    auto *o = lv_label_create(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_width(o, w);
    lv_label_set_text(o, text.c_str());
    lv_obj_set_style_text_font(o,
                               size >= 36   ? &usc_setup_font_36
                               : size >= 28 ? &panel_font_28
                               : size <= 18 ? &panel_font_18
                                            : &crowpanel_font_22,
                               0);
    lv_obj_set_style_text_color(o, lv_color_hex(color), 0);
    return o;
}
lv_obj_t *SetupView::box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color) {
    auto *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 14, 0);
    return o;
}
lv_obj_t *SetupView::button(lv_obj_t *parent, int x, int y, int w, int h, const std::string &text,
                            int id, bool primary) {
    auto *o = lv_button_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, 10, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(primary ? accent : 0x21394b), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(primary ? 0x42b99c : 0x34566b), LV_STATE_PRESSED);
    auto *l = label(o, 8, 0, w - 16, text, 22, primary ? 0x09231f : 0xe7eef5);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
    auto a = std::make_unique<Action>(Action{this, id});
    lv_obj_add_event_cb(
        o,
        [](lv_event_t *e) {
            auto *a = static_cast<Action *>(lv_event_get_user_data(e));
            a->self->action(a->id);
        },
        LV_EVENT_CLICKED, a.get());
    actions_.push_back(std::move(a));
    return o;
}
lv_obj_t *SetupView::list() {
    auto *o = box(root_, 24, 80, 752, 310);
    lv_obj_set_scrollable(o, true);
    lv_obj_set_scroll_dir(o, LV_DIR_VER);
    return o;
}
void SetupView::title(const std::string &text) {
    label(root_, 28, 20, 100, "USC", 28, accent);
    auto *caption = label(root_, 140, 20, page_ == Page::Keyboard ? 380 : 480, text, 28);
    lv_label_set_long_mode(caption, LV_LABEL_LONG_DOT);
    button(root_, 640, 12, 62, 46, "RU", 120, ru_);
    button(root_, 714, 12, 62, 46, "EN", 121, !ru_);
}
void SetupView::footer(int back, const std::string &left, int next, const std::string &right) {
    if (back)
        button(root_, 24, 421, 255, 48, left, back);
    if (next)
        button(root_, 450, 421, 326, 48, right, next, true);
}
void SetupView::prepareProposal() {
    if (!options_.label.size())
        options_.label = options_.kind == Kind::Rotator ? "Rotator"
                         : options_.kind == Kind::Tuner ? "LDG"
                                                        : "Antennas";
    options_.address = number(address_);
    proposal_ = proposeDevice(coordinator_.draft(), options_, board_);
    error_ = proposal_.error;
    if (!error_.empty()) {
        dirty_ = true;
        return;
    }
    selectedWire_ = 0;
    pinBack_ = Page::Parameters;
    page(Page::Pinout);
}
JsonVariant SetupView::channelBinding() {
    if (selectedWire_ >= proposal_.wiring.size())
        return {};
    auto &w = proposal_.wiring[selectedWire_];
    for (auto d : proposal_.config.devices.as<JsonArray>())
        if (w.owner == (d["id"] | ""))
            return w.scope == "axisChannel" ? d["axes"][w.index][w.field].as<JsonVariant>()
                                            : d[w.field][w.index].as<JsonVariant>();
    for (auto d : proposal_.config.controls.as<JsonArray>())
        if (w.owner == (d["id"] | ""))
            return d["buttons"][w.index]["channel"].as<JsonVariant>();
    return {};
}
void SetupView::action(int id) {
    error_.clear();
    if (id >= 10000) {
        if (proposal_.setChannel(selectedWire_, unsigned(id - 10000), error_))
            page(Page::Pinout);
        else
            dirty_ = true;
        return;
    }
    if (id >= 8000) {
        if (proposal_.setPin(selectedWire_, id - 8000, board_, error_))
            page(Page::Pinout);
        else
            dirty_ = true;
        return;
    }
    if (id >= 6000) {
        selectedWire_ = unsigned(id - 6000);
        dirty_ = true;
        return;
    }
    if (id >= 4000) {
        unsigned index = id - 4000;
        unsigned n = 0;
        for (auto d : coordinator_.draft().devices.as<JsonArrayConst>())
            if (n++ == index) {
                inputTarget_ = d["id"] | "";
                joystick_ = false;
                page(Page::InputOptions);
                break;
            }
        return;
    }
    if (id >= 2000) {
        unsigned index = id - 2000;
        if (index < search_.devices.size()) {
            remote_ = search_.devices[index];
            remotePort_ = std::to_string(remote_.port                  ? remote_.port
                                         : remote_.protocol == "g5500" ? 4534
                                         : remote_.protocol == "ldg"   ? 80
                                                                       : 4535);
            key_.clear();
            user_.clear();
            password_.clear();
            page(Page::Remote);
        }
        return;
    }
    switch (id) {
    case 120:
    case 121: {
        const bool ru = id == 120;
        if (app_.setupEditing()) {
            coordinator_.edit().setup["language"] = ru ? "ru" : "en";
        } else if (!app_.saveLanguage(ru ? "ru" : "en", app_.config().revision, error_)) {
            dirty_ = true;
            break;
        }
        language(ru);
        dirty_ = true;
        if (languageChanged_)
            languageChanged_(ru);
        break;
    }

    case 1:
        begin(true);
        break;
    case 2:
        begin(false);
        break;
    case 3:
        if (openWifi_)
            openWifi_();
        page(Page::Hidden);
        break;
    case 4:
        mainScreen();
        break;
    case 5:
        finish();
        break;
    case 6:
        page(Page::Controls);
        break;
    case 7:
        page(Page::Devices);
        break;
    case 8:
        openMenu();
        break;
    case 10:
        keyboard(mqttSettings_.host, Page::Mqtt);
        break;
    case 11:
        keyboard(port_, Page::Mqtt, true);
        break;
    case 12:
        mqttSettings_.tls = !mqttSettings_.tls;
        port_ = mqttSettings_.tls ? "8883" : "1883";
        dirty_ = true;
        break;
    case 13:
        keyboard(mqttSettings_.user, Page::Mqtt);
        break;
    case 14:
        keyboard(mqttSettings_.password, Page::Mqtt, false, true);
        break;
    case 15:
        mqttSettings_.port = number(port_);
        if (mqtt_.connect(mqttSettings_, error_)) {
            testingMqtt_ = true;
            mqttAt_ = now_;
            page(Page::MqttWait);
        } else
            dirty_ = true;
        break;
    case 16:
        mqtt_.cancel();
        page(Page::Devices);
        break;
    case 17:
        if (mqtt_.status().connected) {
            encodeMqtt(coordinator_.edit().network.as<JsonVariant>(), mqttSettings_);
            testingMqtt_ = false;
            page(Page::Devices);
        }
        break;
    case 18:
        mqtt_.cancel();
        testingMqtt_ = false;
        page(Page::Mqtt);
        break;
    case 20:
    case 21:
    case 22:
        options_ = {};
        options_.kind = id == 20 ? Kind::Rotator : id == 21 ? Kind::Tuner : Kind::Matrix;
        address_ = "0";
        page(Page::Backend);
        break;
    case 23:
        pinBack_ = page_;
        page(Page::Placeholder);
        break;
    case 30:
        transport_ = SearchTransport::Udp;
        scan();
        break;
    case 31:
        options_.backend = SetupBackend::Simulation;
        options_.label = "SIM";
        page(Page::Parameters);
        break;
    case 32:
        options_.backend = options_.kind == Kind::Rotator ? SetupBackend::Yaesu : SetupBackend::Ldg;
        page(Page::Parameters);
        break;
    case 33:
        page(Page::Pwm);
        break;
    case 34:
        page(Page::Expander);
        break;
    case 35:
        options_.backend = SetupBackend::Gpio;
        page(Page::Parameters);
        break;
    case 36:
        options_.backend = SetupBackend::SeparatePwm;
        page(Page::Parameters);
        break;
    case 37:
        options_.backend = SetupBackend::DirPwm;
        page(Page::Parameters);
        break;
    case 38:
        options_.backend = SetupBackend::Bts7960;
        page(Page::Parameters);
        break;
    case 39:
        options_.backend = SetupBackend::Pcf8575;
        address_ = "32";
        page(Page::Parameters);
        break;
    case 40:
        options_.backend = SetupBackend::Pca9685;
        address_ = "64";
        page(Page::Parameters);
        break;
    case 41:
        options_.backend = SetupBackend::Shift595;
        page(Page::Parameters);
        break;
    case 45:
        page(Page::Backend);
        break;
    case 46:
        keyboard(options_.label, Page::Parameters);
        break;
    case 47:
        options_.axes = options_.axes == 2 ? 1 : 2;
        dirty_ = true;
        break;
    case 48:
        options_.antennas = std::max(1u, options_.antennas - 1);
        dirty_ = true;
        break;
    case 49:
        options_.antennas = std::min(32u, options_.antennas + 1);
        dirty_ = true;
        break;
    case 50:
        options_.activeLow = !options_.activeLow;
        dirty_ = true;
        break;
    case 51:
        keyboard(address_, Page::Parameters, true);
        break;
    case 52:
        options_.ptt = !options_.ptt;
        dirty_ = true;
        break;
    case 53:
        options_.inhibit = !options_.inhibit;
        dirty_ = true;
        break;
    case 54:
        options_.tci = !options_.tci;
        dirty_ = true;
        break;
    case 55:
        keyboard(options_.tciUri, Page::Parameters);
        break;
    case 56:
        prepareProposal();
        break;
    case 57:
        options_.pwmExpander = !options_.pwmExpander;
        address_ = options_.pwmExpander ? "64" : "0";
        dirty_ = true;
        break;
    case 60:
        transport_ = SearchTransport::Udp;
        scan();
        break;
    case 61:
        if (mqtt_.status().connected) {
            transport_ = SearchTransport::Mqtt;
            scan();
        }
        break;
    case 62:
        scan();
        break;
    case 63:
        remote_ = {};
        remote_.kind = options_.kind;
        remote_.transport = transport_;
        remote_.protocol = options_.kind == Kind::Rotator ? "g5500" : "ldg";
        remotePort_ = options_.kind == Kind::Rotator ? "4534" : "80";
        page(Page::Remote);
        break;
    case 64:
        remote_.protocol =
            remote_.protocol == "usc" ? (options_.kind == Kind::Rotator ? "g5500" : "ldg") : "usc";
        remotePort_ = remote_.protocol == "usc"     ? "4535"
                      : remote_.protocol == "g5500" ? "4534"
                                                    : "80";
        dirty_ = true;
        break;
    case 65:
        keyboard(remote_.host, Page::Remote);
        break;
    case 66:
        keyboard(remotePort_, Page::Remote, true);
        break;
    case 67:
        keyboard(remote_.node, Page::Remote);
        break;
    case 68:
        keyboard(remote_.remoteDevice, Page::Remote);
        break;
    case 69:
        keyboard(key_, Page::Remote, false, true);
        break;
    case 70:
        keyboard(remote_.topic, Page::Remote);
        break;
    case 71:
        keyboard(user_, Page::Remote);
        break;
    case 72:
        keyboard(password_, Page::Remote, false, true);
        break;
    case 73:
        remote_.port = number(remotePort_);
        if ((transport_ == SearchTransport::Udp &&
             (remote_.host.empty() || !remote_.port || remote_.port > 65535)) ||
            (remote_.protocol == "g5500" && remote_.node.empty()) ||
            (remote_.protocol == "usc" && remote_.remoteDevice.empty()) ||
            (remote_.protocol == "ldg" && transport_ == SearchTransport::Mqtt &&
             remote_.topic.empty())) {
            error_ = "remote_fields";
            dirty_ = true;
            break;
        }
        proposal_ = proposeRemote(coordinator_.draft(), remote_, key_, user_, password_);
        if (coordinator_.accept(std::move(proposal_), error_)) {
            discovery_.cancel();
            page(Page::Added);
        } else
            dirty_ = true;
        break;
    case 74:
        page(Page::Search);
        break;
    case 75:
        remote_.https = !remote_.https;
        dirty_ = true;
        break;
    case 80:
        page(pinBack_);
        break;
    case 81:
        if (coordinator_.accept(proposal_, error_))
            page(proposal_.input ? Page::Controls : Page::Added);
        else
            dirty_ = true;
        break;
    case 82:
        if (selectedWire_ < proposal_.wiring.size() && proposal_.wiring[selectedWire_].editable)
            page(proposal_.wiring[selectedWire_].scope == "channel" ||
                         proposal_.wiring[selectedWire_].scope == "axisChannel" ||
                         proposal_.wiring[selectedWire_].scope == "buttonChannel"
                     ? Page::ChannelPicker
                     : Page::PinPicker);
        break;
    case 83:
        page(Page::Pinout);
        break;
    case 90:
        buttons_ = !buttons_;
        dirty_ = true;
        break;
    case 91:
        joystick_ = !joystick_;
        dirty_ = true;
        break;
    case 92:
        joystickButton_ = !joystickButton_;
        dirty_ = true;
        break;
    case 93: {
        std::vector<std::string> choices = {""};
        for (auto io : coordinator_.draft().hardware["io"].as<JsonArrayConst>())
            if (std::string_view(io["driver"] | "") == "pcf8575")
                choices.push_back(io["id"] | "");
        choices.push_back("newpcf");
        auto it = std::find(choices.begin(), choices.end(), buttonIo_);
        buttonIo_ = it == choices.end() || ++it == choices.end() ? choices.front() : *it;
        dirty_ = true;
        break;
    }
    case 94:
        proposal_ = proposeInputs(coordinator_.draft(), inputTarget_, buttons_, joystick_,
                                  joystickButton_, board_, buttonIo_);
        error_ = proposal_.error;
        if (!error_.empty()) {
            dirty_ = true;
            break;
        }
        pinBack_ = Page::InputOptions;
        selectedWire_ = 0;
        page(Page::Pinout);
        break;
    case 95:
        page(Page::ButtonActions);
        break;
    case 96:
        for (auto p : proposal_.config.controls.as<JsonArray>())
            if (proposal_.id == (p["id"] | "")) {
                p["joystick"]["invertX"] = !(p["joystick"]["invertX"] | false);
            }
        dirty_ = true;
        break;
    case 97:
        for (auto p : proposal_.config.controls.as<JsonArray>())
            if (proposal_.id == (p["id"] | "")) {
                p["joystick"]["invertY"] = !(p["joystick"]["invertY"] | false);
            }
        dirty_ = true;
        break;
    case 98:
        for (auto p : proposal_.config.controls.as<JsonArray>())
            if (proposal_.id == (p["id"] | ""))
                p["joystick"]["swap"] = !(p["joystick"]["swap"] | false);
        dirty_ = true;
        break;
    case 100:
        page(keyboardBack_);
        editing_ = nullptr;
        break;
    case 101:
        showSecret_ = !showSecret_;
        if (textarea_)
            lv_textarea_set_password_mode(textarea_, !showSecret_);
        break;
    default:
        if (id >= 200 && id < 224) {
            for (auto p : proposal_.config.controls.as<JsonArray>())
                if (proposal_.id == (p["id"] | "")) {
                    auto b = p["buttons"][id - 200];
                    auto choices = buttonActions(proposal_.config, inputTarget_);
                    auto old = std::string(b["action"] | "");
                    auto i = std::find(choices.begin(), choices.end(), old);
                    b["action"] = i == choices.end() || ++i == choices.end() ? choices.front() : *i;
                    b["index"] = 0;
                }
            dirty_ = true;
        } else if (id >= 400 && id < 424) {
            for (auto p : proposal_.config.controls.as<JsonArray>())
                if (proposal_.id == (p["id"] | "")) {
                    auto b = p["buttons"][id - 400];
                    b["input"] =
                        ((b["input"] | 0) + 1) %
                        buttonValues(proposal_.config, inputTarget_, b["action"] | "", true);
                }
            dirty_ = true;
        } else if (id >= 300 && id < 324) {
            for (auto p : proposal_.config.controls.as<JsonArray>())
                if (proposal_.id == (p["id"] | "")) {
                    auto b = p["buttons"][id - 300];
                    b["index"] = ((b["index"] | 0) + 1) %
                                 buttonValues(proposal_.config, inputTarget_, b["action"] | "");
                }
            dirty_ = true;
        }
    }
}
} // namespace usc
namespace usc {
void SetupView::connector() {
    label(root_, 530, 68, 230, "JP1 / PIN 1", 18, muted);
    int selected =
        selectedWire_ < proposal_.wiring.size() ? proposal_.wiring[selectedWire_].gpio : -1;
    auto used = assignedPins(proposal_.config);
    for (auto &pin : board_.connector) {
        int y = 98 + int((pin.contact - 1) / 2) * 22;
        bool right = pin.contact % 2 == 0;
        int x = right ? 625 : 590;
        bool wired = false;
        for (auto &w : proposal_.wiring)
            if (w.gpio >= 0 && w.gpio == pin.gpio)
                wired = true;
        uint32_t color = pin.role == PinRole::Power                    ? 0xd8a65c
                         : pin.role == PinRole::Ground                 ? 0x596775
                         : pin.gpio >= 0 && board_.available(pin.gpio) ? 0x316e64
                                                                       : 0x35434e;
        if (wired)
            color = 0x3e7894;
        auto *o = box(root_, x, y, 22, 20, color);
        lv_obj_set_style_radius(o, 5, 0);
        if ((selected >= 0 && pin.gpio == selected) || pin.contact == 1) {
            lv_obj_set_style_border_width(o, 2, 0);
            lv_obj_set_style_border_color(o, lv_color_hex(accent), 0);
        }
        auto *n = label(o, 0, 0, 22, std::to_string(pin.contact), 18);
        lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(n, LV_ALIGN_CENTER, 0, 0);
        auto *l = label(root_, right ? 653 : 444, y + 1, right ? 140 : 140, pin.label, 18, muted);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        if (!right)
            lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    }
}
void SetupView::build() {
    lv_display_set_default(display_);
    lv_indev_reset(pointer_, nullptr);
    down_ = false;
    lv_obj_clean(root_);
    actions_.clear();
    textarea_ = nullptr;
    lv_obj_remove_style_all(root_);
    lv_obj_set_scrollable(root_, false);
    lv_obj_set_style_bg_color(root_, lv_color_hex(0x09131e), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    if (page_ == Page::Hidden)
        return;
    if (page_ == Page::Conflict) {
        title(tr("Настройки изменились", "Configuration changed"));
        label(root_, 35, 135, 730,
              tr("Другой сеанс изменил конфигурацию. Откройте мастер заново, чтобы использовать "
                 "новые настройки.",
                 "Another session changed the configuration. Reopen setup to use the updated "
                 "settings."),
              28, muted);
        footer(4, tr("Основной экран", "Dashboard"), 1, tr("Открыть заново", "Reopen setup"));
        return;
    }
    if (page_ == Page::Dashboard) {
        title(tr("Мой контроллер", "My controller"));
        label(root_, 40, 135, 710, tr("Добавьте первое устройство", "Add your first device"), 36);
        label(root_, 40, 205, 710,
              tr("Поворотки, тюнеры и антенны появятся здесь.",
                 "Your rotators, tuners and antennas will appear here."),
              22, muted);
        button(root_, 40, 300, 450, 62, tr("Добавить устройство", "Add a device"), 2, true);
        button(root_, 510, 300, 250, 62, tr("Настройки", "Settings"), 8);
        if (!error_.empty())
            label(root_, 28, 393, 744, errorText(error_, ru_), 18, 0xf3b16a);
        return;
    }
    if (page_ == Page::Menu) {
        title(tr("Настройки", "Settings"));
        auto *content = list();
        button(content, 12, 12, 728, 56, "Wi-Fi", 3);
        button(content, 12, 80, 728, 56, tr("Мастер настройки", "Setup wizard"), 1, true);
        button(content, 12, 148, 728, 56, tr("Добавить устройство", "Add a device"), 2);
        footer(4, tr("Основной экран", "Dashboard"), 0, "");
        if (!error_.empty())
            label(root_, 28, 393, 744, errorText(error_, ru_), 18, 0xf3b16a);
        return;
    }
    if (page_ == Page::Mqtt) {
        buildMqttPage();
    } else if (page_ == Page::MqttWait) {
        buildMqttWaitPage();
    } else if (page_ == Page::Devices) {
        buildDevicesPage();
    } else if (page_ == Page::Backend) {
        buildBackendPage();
    } else if (page_ == Page::Pwm || page_ == Page::Expander) {
        buildPwmPage();
    } else if (page_ == Page::Parameters) {
        buildParametersPage();
    } else if (page_ == Page::Search) {
        buildSearchPage();
    } else if (page_ == Page::Remote) {
        buildRemotePage();
    } else if (page_ == Page::Pinout) {
        buildPinoutPage();
    } else if (page_ == Page::PinPicker) {
        buildPinPickerPage();
    } else if (page_ == Page::ChannelPicker) {
        buildChannelPickerPage();
    } else if (page_ == Page::Added) {
        buildAddedPage();
    } else if (page_ == Page::Controls) {
        buildControlsPage();
    } else if (page_ == Page::InputOptions) {
        buildInputOptionsPage();
    } else if (page_ == Page::ButtonActions) {
        buildButtonActionsPage();
    } else if (page_ == Page::Placeholder) {
        buildPlaceholderPage();
    } else if (page_ == Page::Restart) {
        buildRestartPage();
    } else if (page_ == Page::Keyboard) {
        buildKeyboardPage();
    }
    if (!error_.empty())
        label(root_, 28, 393, 744, errorText(error_, ru_), 18, 0xf3b16a);
}
void SetupView::render(Millis now) {
    now_ = now;
    if (down_ && elapsed(now, lastInput_, 150))
        cancelInput();
    if (pendingRelease_) {
        lv_indev_read(pointer_);
        pendingRelease_ = false;
    }
    if (page_ == Page::Search) {
        auto next = discovery_.status();
        if (next.revision != search_.revision || next.scanning != search_.scanning) {
            search_ = std::move(next);
            error_ = search_.error;
            dirty_ = true;
        }
    }
    if (page_ == Page::MqttWait) {
        auto state = mqtt_.status();
        if (testingMqtt_ && state.connected) {
            testingMqtt_ = false;
            dirty_ = true;
        }
        if (!state.error.empty() && state.error != error_) {
            error_ = state.error;
            testingMqtt_ = false;
            dirty_ = true;
        }
        if (testingMqtt_ && elapsed(now, mqttAt_, 15000)) {
            error_ = "mqtt_timeout";
            mqtt_.cancel();
            testingMqtt_ = false;
            dirty_ = true;
        }
    }
    if (dirty_) {
        build();
        dirty_ = false;
    }
    if (visible())
        lv_timer_handler();
    lv_refr_now(display_);
}
} // namespace usc
