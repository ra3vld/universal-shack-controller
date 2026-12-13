// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/setup_view.hpp"
#include "usc/pinout.hpp"
#include "usc/native_form.hpp"
#include "usc/inputs.hpp"
#include <algorithm>
LV_FONT_DECLARE(panel_font_28)
LV_FONT_DECLARE(panel_font_14)
namespace usc {
namespace {
unsigned channelCount(JsonVariantConst value, std::string_view id, unsigned channel) {
    if (value.is<JsonObjectConst>()) {
        unsigned count =
            (id == (value["device"] | "") && (value["channel"] | 999u) == channel) ? 1 : 0;
        for (JsonPairConst pair : value.as<JsonObjectConst>())
            count += channelCount(pair.value(), id, channel);
        return count;
    }
    unsigned count = 0;
    for (auto v : value.as<JsonArrayConst>())
        count += channelCount(v, id, channel);
    return count;
}
} // namespace
namespace {
constexpr uint32_t accent = 0x60debd, muted = 0x8ea5b8;
}
void SetupView::buildMqttPage() {
    title(tr("1 / MQTT", "1 / MQTT"));
    auto *content = list();
    button(content, 12, 12, 728, 48,
           tr("Брокер: ", "Broker: ") + (mqttSettings_.host.empty() ? "..." : mqttSettings_.host), 10);
    button(content, 12, 72, 728, 48, tr("Порт: ", "Port: ") + port_, 11);
    int y = 132;
    binarySwitch(content, y, "TLS", mqttSettings_.tls, tr("Нет", "No"), tr("Да", "Yes"),
        [this](bool value) {
            if (mqttSettings_.tls != value) { mqttSettings_.tls = value; port_ = value ? "8883" : "1883"; }
        });
    button(content, 12, y, 728, 48, tr("Пользователь: ", "User: ") + mqttSettings_.user, 13);
    y += 60;
    button(content, 12, y, 728, 48,
           tr("Пароль: ", "Password: ") + (mqttSettings_.password.empty() ? "..." : "********"), 14);
    footer(16, tr("Пропустить", "Skip"), 15, tr("Проверить соединение", "Test connection"));
}

void SetupView::buildMqttWaitPage() {
    title("MQTT");
    auto status = mqtt_.status();
    const bool failed = !status.connected && !error_.empty();
    label(root_, 40, 130, 710,
          status.connected ? tr("Брокер подключён", "Broker connected")
          : failed         ? tr("Не удалось подключиться", "Connection failed")
                           : tr("Подключаемся к брокеру...", "Connecting to broker..."),
          36, status.connected ? accent : muted);
    label(root_, 40, 220, 710, mqttSettings_.host + ":" + port_, 28, muted);
    if (failed) {
        button(root_, 24, 315, 390, 48, tr("Изменить настройки", "Edit settings"), 18);
        footer(16, tr("Пропустить", "Skip"), 15, tr("Повторить", "Retry"));
    } else
        footer(18, tr("Назад", "Back"), status.connected ? 17 : 0, tr("Продолжить", "Continue"));
}
void SetupView::buildDevicesPage() {
    title(tr("2 / Добавим устройства?", "2 / Add devices?"));
    button(root_, 24, 92, 366, 70, tr("Поворотка", "Rotator"), 20, true);
    button(root_, 410, 92, 366, 70, tr("Тюнер", "Tuner"), 21);
    button(root_, 24, 180, 366, 70, tr("Переключатель антенн", "Antenna switch"), 22);
    button(root_, 410, 180, 366, 70, tr("Трансивер", "Transceiver"), 23);
    button(root_, 24, 268, 366, 70, tr("Усилитель мощности", "Power amplifier"), 23);
    label(root_, 415, 285, 350,
          tr("Устройств: ", "Devices: ") + std::to_string(coordinator_.draft().devices.size()), 22,
          muted);
    footer(5, tr("Завершить", "Finish"), 6, tr("Кнопки / джойстик", "Buttons / joystick"));
}
void SetupView::buildBackendPage() {
    title(options_.kind == Kind::Rotator ? tr("Поворотка / подключение", "Rotator / connection")
          : options_.kind == Kind::Tuner ? tr("Тюнер / подключение", "Tuner / connection")
                                         : tr("Антенны / подключение", "Antennas / connection"));
    auto *content = list();
    int y = 12;
    auto choice = [&](const std::string &s, int id, bool selected = false) {
        button(content, 12, y, 728, 52, s, id, selected);
        y += 64;
    };
    choice(tr("Поиск в сети", "Find on network"), options_.kind == Kind::Matrix ? 23 : 30);
    if (options_.kind == Kind::Matrix) {
        choice(tr("Расширитель портов", "Port expander"), 34, options_.backend == SetupBackend::Pcf8575 || options_.backend == SetupBackend::Pca9685 || options_.backend == SetupBackend::Shift595);
        choice(tr("Реле на GPIO", "Relays on GPIO"), 35, options_.backend == SetupBackend::Gpio);
    } else {
        choice(tr("Имитация", "Simulation"), 31, options_.backend == SetupBackend::Simulation);
        choice(options_.kind == Kind::Rotator ? "Yaesu" : "LDG / UART", 32, options_.backend == SetupBackend::Yaesu || options_.backend == SetupBackend::Ldg);
        if (options_.kind == Kind::Rotator)
            choice("PWM", 33, options_.backend == SetupBackend::SeparatePwm || options_.backend == SetupBackend::DirPwm || options_.backend == SetupBackend::Bts7960);
    }
    footer(7, tr("Назад", "Back"), 0, "");
}
void SetupView::buildPwmPage() {
    title(page_ == Page::Pwm ? tr("Схема PWM-привода", "PWM drive interface")
                             : tr("Тип расширителя", "Expander type"));
    auto *content = list();
    if (page_ == Page::Pwm) {
        button(content, 12, 12, 728, 60,
               tr("Два направления + PWM скорости", "Two directions + speed PWM"), 36, options_.backend == SetupBackend::SeparatePwm);
        button(content, 12, 90, 728, 60, "DIR + PWM", 37, options_.backend == SetupBackend::DirPwm);
        button(content, 12, 168, 728, 60, "BTS7960 / RPWM + LPWM + ENABLE", 38, options_.backend == SetupBackend::Bts7960);
    } else {
        button(content, 12, 12, 728, 60, "PCF8575", 39, options_.backend == SetupBackend::Pcf8575);
        button(content, 12, 90, 728, 60, "PCA9685", 40, options_.backend == SetupBackend::Pca9685);
        button(content, 12, 168, 728, 60, "74HC595", 41, options_.backend == SetupBackend::Shift595);
    }
    footer(45, tr("Назад", "Back"), 0, "");
}
void SetupView::buildParametersPage() {
    title(tr("Параметры устройства", "Device options"));
    auto *content = list();
    int y = 12;
    auto row = [&](const std::string &text, int id) {
        button(content, 12, y, 728, 50, text, id); y += 62;
    };
    row(tr("Имя: ", "Name: ") + (options_.label.empty() ? "..." : options_.label), 46);
    if (options_.kind == Kind::Rotator) {
        for (unsigned axes : {2u, 1u})
            choice(content, y, options_.backend == SetupBackend::Yaesu
                       ? (axes == 2 ? "G5500 / AZ + EL" : "G800 / AZ")
                       : (axes == 2 ? "AZ + EL" : "AZ"), options_.axes == axes,
                   [this, axes] { options_.axes = axes; });
        if (options_.backend == SetupBackend::SeparatePwm ||
            options_.backend == SetupBackend::DirPwm || options_.backend == SetupBackend::Bts7960) {
            binarySwitch(content, y, "PWM", options_.pwmExpander, "GPIO / LEDC", "PCA9685",
                [this](bool value) {
                    if (options_.pwmExpander != value) { options_.pwmExpander = value; address_ = value ? "64" : "0"; }
                });
            if (options_.pwmExpander)
                row(tr("Адрес I2C (dec): ", "I2C address (dec): ") + address_, 51);
        }
    }
    if (options_.kind == Kind::Matrix) {
        const auto name = tr("Антенн", "Antennas");
        auto *value = label(content, 12, y, 728, name + ": " + std::to_string(options_.antennas), 22);
        auto *slider = lv_slider_create(content);
        lv_obj_set_pos(slider, 26, y + 48);
        lv_obj_set_size(slider, 700, 16);
        lv_slider_set_range(slider, 1, 32);
        lv_slider_set_value(slider, options_.antennas, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(slider, lv_color_hex(accent), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(slider, lv_color_hex(accent), LV_PART_KNOB);
        auto action = std::make_unique<Action>(Action{this, 0, [this, slider, value, name] {
            options_.antennas = lv_slider_get_value(slider);
            error_.clear();
            lv_label_set_text(value, (name + ": " + std::to_string(options_.antennas)).c_str());
        }});
        lv_obj_add_event_cb(slider, [](lv_event_t *e) {
            static_cast<Action *>(lv_event_get_user_data(e))->choose();
        }, LV_EVENT_VALUE_CHANGED, action.get());
        actions_.push_back(std::move(action));
        label(content, 12, y + 73, 70, "1", 18, muted);
        auto *maximum = label(content, 670, y + 73, 70, "32", 18, muted);
        lv_obj_set_style_text_align(maximum, LV_TEXT_ALIGN_RIGHT, 0);
        y += 108;
        binarySwitch(content, y, tr("Активный уровень реле", "Relay active level"),
                      options_.activeLow, "HIGH", "LOW", [this](bool value) { options_.activeLow = value; });
        if (options_.backend == SetupBackend::Pcf8575 || options_.backend == SetupBackend::Pca9685)
            row(tr("Адрес I2C (dec): ", "I2C address (dec): ") + address_, 51);
        binarySwitch(content, y, "PTT", options_.ptt, tr("Нет", "None"), tr("Подключить", "Connected"),
                      [this](bool value) { options_.ptt = value; });
        binarySwitch(content, y, "TX inhibit", options_.inhibit, tr("Нет", "None"), tr("Подключить", "Connected"),
                      [this](bool value) { options_.inhibit = value; });
        auto source=[&](const char *name,std::string &selected) {
            choice(content,y,std::string(name)+": GPIO",selected.empty(),[&selected]{selected.clear();});
            if(options_.backend==SetupBackend::Pcf8575)
                choice(content,y,std::string(name)+tr(": расширитель реле",": relay expander"),selected=="relay",[&selected]{selected="relay";});
            for(auto io:coordinator_.draft().hardware["io"].as<JsonArrayConst>())if(std::string_view(io["driver"]|"")=="pcf8575") {
                const std::string id=io["id"]|"";
                choice(content,y,std::string(name)+": "+id,selected==id,[&selected,id]{selected=id;});
            }
            choice(content,y,std::string(name)+tr(": новый PCF8575",": new PCF8575"),selected=="newpcf",[&selected]{selected="newpcf";});
        };
        if(options_.ptt)source("PTT",options_.pttIo);
        if(options_.inhibit)source("TX inhibit",options_.inhibitIo);
        binarySwitch(content, y, "TCI", options_.tci, tr("Нет", "None"), tr("Подключить", "Connected"),
                      [this](bool value) { options_.tci = value; });
        if (options_.tci)
            row(tr("Адрес TCI: ", "TCI address: ") + (options_.tciUri.empty() ? "ws://..." : options_.tciUri), 55);
    }
    footer(45, tr("Назад", "Back"), 56, tr("Подключение", "Wiring"));
}

void SetupView::buildSearchPage() {
    title(tr("Поиск устройств", "Find devices"));
    button(root_, 24, 68, 350, 44, "UDP", 60, transport_ == SearchTransport::Udp);
    auto *mq = button(root_, 394, 68, 382, 44, "MQTT", 61, transport_ == SearchTransport::Mqtt);
    if (!mqtt_.status().connected)
        lv_obj_add_state(mq, LV_STATE_DISABLED);
    auto *content = box(root_, 24, 124, 752, 250);
    lv_obj_set_scrollable(content, true);
    lv_obj_set_scroll_dir(content, LV_DIR_VER);
    if (search_.scanning)
        label(content, 20, 12, 700, tr("Поиск...", "Searching..."), 22, accent);
    if (search_.devices.empty() && !search_.scanning)
        label(content, 20, 22, 700,
              tr("Устройства не найдены. Обновите поиск или введите адрес.",
                 "No devices found. Refresh or enter an address."),
              22, muted);
    int y = search_.scanning ? 48 : 12;
    for (unsigned i = 0; i < search_.devices.size(); ++i) {
        auto &d = search_.devices[i];
        button(content, 12, y, 728, 82,
               d.label + " / " + d.protocol + " / " + (d.host.empty() ? d.node : d.host) + "\n" +
                   (d.kind == Kind::Rotator ? tr("Поворотка", "Rotator") : tr("Тюнер", "Tuner")) +
                   " / " +
                   tr(d.available ? "Доступно" : "Нет свежего ответа",
                      d.available ? "Available" : "No fresh response"),
               2000 + i);
        y += 94;
    }
    button(root_, 24, 421, 170, 48, tr("Назад", "Back"), 45);
    button(root_, 210, 421, 230, 48, tr("Обновить", "Refresh"), 62);
    button(root_, 456, 421, 320, 48, tr("Ввести вручную", "Enter manually"), 63, true);
}
void SetupView::buildRemotePage() {
    title(tr("Сетевое устройство", "Network device"));
    auto *content = list();
    int y = 12;
    auto row = [&](const std::string &text, int id) {
        button(content, 12, y, 728, 50, text, id); y += 62;
    };
    for (std::string protocol : {options_.kind == Kind::Rotator ? "g5500" : "ldg", "usc"})
        choice(content, y, tr("Протокол: ", "Protocol: ") + protocol, remote_.protocol == protocol,
            [this, protocol] {
                if (remote_.protocol != protocol) {
                    remote_.protocol = protocol;
                    remotePort_ = protocol == "usc" ? "4535" : protocol == "g5500" ? "4534" : "80";
                }
            });
    if (transport_ == SearchTransport::Udp) {
        row(tr("Адрес: ", "Host: ") + (remote_.host.empty() ? "..." : remote_.host), 65);
        row(tr("Порт: ", "Port: ") + remotePort_, 66);
    }
    if (remote_.protocol == "g5500" || remote_.protocol == "usc")
        row("Node ID: " + (remote_.node.empty() ? "..." : remote_.node), 67);
    if (remote_.protocol == "usc") {
        row("Device ID: " + (remote_.remoteDevice.empty() ? "..." : remote_.remoteDevice), 68);
        if (transport_ == SearchTransport::Udp)
            row(tr("Ключ связи: ", "Peer key: ") + (key_.empty() ? "..." : "********"), 69);
    }
    if (remote_.protocol == "ldg") {
        if (transport_ == SearchTransport::Mqtt)
            row("Topic: " + (remote_.topic.empty() ? "ldg/tuner/..." : remote_.topic), 70);
        else {
            binarySwitch(content, y, "HTTPS", remote_.https, tr("Нет", "No"), tr("Да", "Yes"),
                          [this](bool value) { remote_.https = value; });
            row(tr("Пользователь: ", "User: ") + user_, 71);
            row(tr("Пароль: ", "Password: ") + (password_.empty() ? "..." : "********"), 72);
        }
    }
    footer(74, tr("Назад", "Back"), 73, tr("Добавить", "Add"));
}

bool SetupView::expanderDiagram(lv_obj_t *parent,int x,int y,JsonVariantConst io,unsigned channel) {
    const auto chip=chipPinout(io["driver"]|"",channel/8);
    if(chip.pins.empty())return false;
    const unsigned half=chip.pins.size()/2;
    label(parent,x,y,334,chip.name,22,accent);
    label(parent,x,y+27,334,chip.package+tr(" / вид сверху"," / top view"),14,muted);
    auto *body=box(parent,x+106,y+55,116,half*18+8);
    auto *dot=box(body,7,7,7,7);lv_obj_set_style_bg_color(dot,lv_color_hex(0xe4edf6),0);
    label(body,7,half*9,102,chip.name.substr(0,8),14,muted);
    for(unsigned row=0;row<half;++row)for(unsigned side=0;side<2;++side) {
        const auto &pin=chip.pins[side?chip.pins.size()-1-row:row];
        const bool selected=pin.channel==int(channel);
        const int px=x+(side?222:80),py=y+59+row*18;
        auto *pad=box(parent,px,py,26,15);
        lv_obj_set_style_bg_color(pad,lv_color_hex(selected?0x63dfb5:0x526775),0);
        auto *caption=label(parent,x+(side?252:0),py-2,side?106:80,std::to_string(pin.number)+" "+pin.label,14,
              selected?0x63dfb5:0xe4edf6);
        lv_obj_set_style_text_font(caption,&panel_font_14,0);lv_label_set_long_mode(caption,LV_LABEL_LONG_MODE_CLIP);
        const auto &config=page_==Page::DigitalPicker?digitalConfig():proposal_.config;
        const bool occupied=pin.channel>=0 && digitalUsers(config,{io["id"]|"",unsigned(pin.channel),false})>0;
        if(occupied && !selected) {lv_obj_set_style_opa(pad,LV_OPA_30,0);lv_obj_set_style_opa(caption,LV_OPA_30,0);}
        if(selected) {lv_obj_set_style_border_width(pad,2,0);lv_obj_set_style_border_color(pad,lv_color_hex(0xc5fff0),0);}
    }
    for(const auto &pin:chip.pins)if(pin.channel==int(channel))
        label(parent,x,y+half*18+69,334,"CH "+std::to_string(channel)+" -> "+pin.label+" / "+std::to_string(pin.number),18,accent);
    return true;
}
void SetupView::buildPinoutPage() {
    title(tr("Подключение / логика 3.3В", "Wiring / 3.3V logic"));
    auto binding=channelBinding();JsonVariantConst descriptor;
    for(auto io:proposal_.config.hardware["io"].as<JsonArrayConst>())
        if(std::string_view(io["id"]|"")==std::string_view(binding["device"]|""))descriptor=io;
    if(!expanderDiagram(root_,442,74,descriptor,binding["channel"]|0u))connector();
    auto *content = box(root_, 24, 80, 400, 268);
    lv_obj_set_scrollable(content, true);
    lv_obj_set_scroll_dir(content, LV_DIR_VER);
    int y = 8;
    if (proposal_.input) {
        button(content, 8, y, 384, 46, tr("Действия / оси", "Actions / axes"), 95);
        y += 54;
    }
    for (unsigned i = 0; i < proposal_.wiring.size(); ++i) {
        auto &w = proposal_.wiring[i];
        std::string text = w.label;
        if (w.gpio >= 0)
            text += " / JP1 " + std::to_string(board_.contact(w.gpio)) + " / GPIO" +
                    std::to_string(w.gpio);
        else if (w.scope != "info") {
            auto old = selectedWire_;
            selectedWire_ = i;
            auto b = channelBinding();
            selectedWire_ = old;
            text +=
                " / " + std::string(b["device"] | "") + " / " + std::to_string(b["channel"] | 0u);
        }
        button(content, 8, y, 384, 46, text, 6000 + i, i == selectedWire_);
        y += 54;
    }
    if (proposal_.wiring.empty())
        label(content, 15, 30, 365,
              tr("Аппаратное подключение не требуется", "No hardware wiring required"), 22, muted);
    if (selectedWire_ < proposal_.wiring.size() && proposal_.wiring[selectedWire_].editable)
        button(root_, 24, 356, 400, 46, tr("Изменить назначение", "Change assignment"), 82);
    footer(80, tr("Назад", "Back"), 81, tr("Добавить", "Add"));
}
void SetupView::buildPinPickerPage() {
    title(tr("Выберите свободный контакт", "Choose a free pin"));
    auto *content = list();
    int y = 12;
    auto used = assignedPins(proposal_.config);
    if (selectedWire_ < proposal_.wiring.size()) {
        auto &w = proposal_.wiring[selectedWire_];
        for (auto pin :
             w.role == PinRole::Analog ? board_.preferredAnalog : board_.preferredDigital) {
            if (!board_.supports(pin, w.role))
                continue;
            bool busy = used.contains(pin) && pin != w.gpio;
            auto text = "JP1 " + std::to_string(board_.contact(pin)) + " / GPIO" +
                        std::to_string(pin) + (busy ? " / " + used[pin] : "");
            auto *o = button(content, 12, y, 728, 46, text, 8000 + pin, pin == w.gpio);
            if (busy)
                lv_obj_add_state(o, LV_STATE_DISABLED);
            y += 56;
        }
    }
    footer(83, tr("Назад", "Back"), 0, "");
}
void SetupView::buildChannelPickerPage() {
    title(tr("Канал расширителя", "Expander channel"));
    auto *content = list();
    auto binding = channelBinding();
    std::string io = binding["device"] | "";
    unsigned old = binding["channel"] | 0u, count = 0;
    bool input = false;
    if (selectedWire_ < proposal_.wiring.size())
        input = proposal_.wiring[selectedWire_].scope == "buttonChannel";
    JsonVariantConst descriptor;
    for (auto d : proposal_.config.hardware["io"].as<JsonArrayConst>())
        if (io == (d["id"] | "")) {
            descriptor = d;
            count = d["channels"] | 16u;
        }
    const bool diagram=expanderDiagram(root_,442,74,descriptor,old);
    if(diagram)lv_obj_set_width(content,390);
    int y = 12;
    for (unsigned ch = 0; ch < count; ++ch) {
        bool capability =
            !input || descriptor["outputs"].isNull() || !(descriptor["outputs"][ch] | true);
        unsigned users = channelCount(proposal_.config.devices, io, ch) +
                         channelCount(proposal_.config.controls, io, ch);
        bool busy = !capability || (ch != old && users > 0);
        auto *o = button(content, 12, y, diagram?366:728, 46,
                         io + " / " + std::to_string(ch) + (busy ? tr(" / занят", " / used") : ""),
                         10000 + ch, ch == old);
        if (busy)
            lv_obj_add_state(o, LV_STATE_DISABLED);
        y += 56;
    }
    footer(83, tr("Назад", "Back"), 0, "");
}
void SetupView::buildAddedPage() {
    title(tr("Устройство добавлено", "Device added"));
    label(root_, 35, 140, 730, tr("Настроим ещё одно?", "Add another device?"), 36, accent);
    label(root_, 35, 230, 730,
          tr("Виджет появится на основном экране.", "A widget will appear on the dashboard."), 22,
          muted);
    button(root_, 24, 421, 390, 48, tr("Добавить", "Add"), 7, true);
    button(root_, 450, 421, 326, 48, tr("Нет", "No"), 6);
}
void SetupView::buildControlsPage() {
    title(tr("3 / Кнопки и джойстик", "3 / Buttons and joystick"));
    auto *content = list();
    int y = 12;
    unsigned i = 0;
    for (auto d : coordinator_.draft().devices.as<JsonArrayConst>()) {
        button(content, 12, y, 728, 52,
               std::string(d["label"] | d["id"].as<std::string>()) + " [" +
                   std::string(d["id"] | "") + "]",
               4000 + i);
        y += 64;
        ++i;
    }
    if (!i)
        label(content, 20, 30, 700,
              tr("Сначала добавьте устройство либо завершите настройку.",
                 "Add a device first or finish setup."),
              22, muted);
    footer(7, tr("К устройствам", "Devices"), 5, tr("Завершить", "Finish"));
}
void SetupView::buildInputOptionsPage() {
    title(tr("Органы ввода / ", "Controls / ") + inputTarget_);
    auto *content = list();
    int y = 12;
    binarySwitch(content, y, tr("Кнопки", "Buttons"), buttons_, tr("Нет", "No"), tr("Да", "Yes"),
                  [this](bool value) { buttons_ = value; });
    bool rotor = false;
    for (auto d : coordinator_.draft().devices.as<JsonArrayConst>())
        if (inputTarget_ == (d["id"] | "")) rotor = std::string_view(d["kind"] | "") == "rotator";
    binarySwitch(content, y, tr("Джойстик", "Joystick"), joystick_, tr("Нет", "No"), tr("Да", "Yes"),
                  [this](bool value) { joystick_ = value;if(value)encoder_=false; }, rotor);
    binarySwitch(content,y,tr("Энкодер вместо джойстика","Encoder instead of joystick"),encoder_,tr("Нет","No"),tr("Да","Yes"),
                  [this](bool value){encoder_=value;if(value)joystick_=false;},rotor);
    binarySwitch(content, y, (encoder_?tr("Кнопка STOP / ось", "STOP / axis button"):tr("Кнопка джойстика STOP", "Joystick STOP button")), joystickButton_,
                  tr("Нет", "No"), tr("Да", "Yes"), [this](bool value) { joystickButton_ = value; });
    choice(content, y, tr("Входы кнопок: GPIO", "Button inputs: GPIO"), buttonIo_.empty(),
           [this] { buttonIo_.clear(); });
    for (auto io : coordinator_.draft().hardware["io"].as<JsonArrayConst>()) {
        if (std::string_view(io["driver"] | "") != "pcf8575") continue;
        std::string id = io["id"] | "";
        choice(content, y, tr("Входы кнопок: ", "Button inputs: ") + id, buttonIo_ == id,
               [this, id] { buttonIo_ = id; });
    }
    choice(content, y, tr("Входы кнопок: PCF8575 (новый)", "Button inputs: PCF8575 (new)"),
           buttonIo_ == "newpcf", [this] { buttonIo_ = "newpcf"; });
    footer(6, tr("Назад", "Back"), 94, tr("Подключение", "Wiring"));
}

void SetupView::buildButtonActionsPage() {
    title(tr("Действия и оси", "Actions and axes"));
    auto *content = list();
    int y = 12;
    for (auto p : proposal_.config.controls.as<JsonArray>())
        if (proposal_.id == (p["id"] | "")) {
            unsigned i = 0;
            const auto buttons = p["buttons"].as<JsonArray>();
            for (auto b : buttons) {
                const auto prefix = tr("Кнопка ", "Button ") + std::to_string(++i);
                const std::string current = b["action"] | "";
                for (const auto &action : buttonActions(proposal_.config, inputTarget_))
                    choice(content, y, prefix + ": " + action, current == action,
                           [b, action] {
                               if (action != (b["action"] | "")) { b["action"] = action; b["index"] = 0; }
                           });
                const auto values = buttonValues(proposal_.config, inputTarget_, current);
                if (values > 1)
                    numberChoices(content, y, prefix + tr(" / параметр", " / value"), (b["index"] | 0u) + 1, values,
                                  [b](unsigned value) { b["index"] = value - 1; });
                const auto inputs = buttonValues(proposal_.config, inputTarget_, current, true);
                if (inputs > 1)
                    numberChoices(content, y, prefix + tr(" / вход", " / input"), (b["input"] | 0u) + 1, inputs,
                                  [b](unsigned value) { b["input"] = value - 1; });
                y += 12;
            }
            if (!p["joystick"].isNull()) {
                auto j = p["joystick"].as<JsonVariant>();
                binarySwitch(content, y, tr("Инверсия X", "Invert X"), j["invertX"] | false, "OFF", "ON",
                              [j](bool value) { j["invertX"] = value; });
                binarySwitch(content, y, tr("Инверсия Y", "Invert Y"), j["invertY"] | false, "OFF", "ON",
                              [j](bool value) { j["invertY"] = value; });
                if (!j["y"].isNull())
                    binarySwitch(content, y, tr("Оси", "Axes"), j["swap"] | false,
                                  "X -> AZ / Y -> EL", "X -> EL / Y -> AZ",
                                  [j](bool value) { j["swap"] = value; });
            }
        }
    footer(83, tr("Назад", "Back"), 0, "");
}

void SetupView::buildPlaceholderPage() {
    title(tr("Будет добавлено", "Coming later"));
    label(root_, 40, 140, 710,
          tr("Этот модуль пока в разработке.", "This module is under development."), 36, muted);
    footer(80, tr("Назад", "Back"), 0, "");
}
void SetupView::buildRemoveDevicesPage() {
    title(tr("Удаление устройства", "Remove a device"));
    auto *content = list();
    int y = 12;
    for (auto device : coordinator_.draft().devices.as<JsonArrayConst>()) {
        std::string id = device["id"] | "";
        choice(content, y, std::string(device["label"] | "") + " [" + id + "]", false,
               [this, id] { removeTarget_ = id; page(Page::RemoveConfirm); });
    }
    if (!coordinator_.draft().devices.size())
        label(content, 12, 20, 720, tr("Нет устройств", "No devices"));
    footer(112, tr("Назад", "Back"), 0, "");
}
void SetupView::buildRemoveConfirmPage() {
    title(tr("Удалить устройство?", "Remove device?"));
    std::string labelText = removeTarget_;
    for (auto device : coordinator_.draft().devices.as<JsonArrayConst>())
        if (removeTarget_ == (device["id"] | ""))
            labelText = std::string(device["label"] | "") + " [" + removeTarget_ + "]";
    auto *selected = label(root_, 35, 110, 730, labelText, 36, accent);
    lv_obj_set_height(selected, 84);
    lv_label_set_long_mode(selected, LV_LABEL_LONG_DOT);
    label(root_, 35, 215, 730,
          tr("Связанные виджеты, кнопки и правила будут удалены. Общие ресурсы других "
             "устройств сохранятся.",
             "Linked widgets, controls and rules will be removed. Resources shared with "
             "other devices will be kept."), 22);
    footer(113, tr("Назад", "Back"), 111, tr("Удалить", "Remove"));
}
void SetupView::buildRestartPage() {
    title(tr("Настройки сохранены", "Settings saved"));
    label(root_, 40, 150, 710, tr("Запускаем контроллер...", "Starting controller..."), 36, accent);
}
void SetupView::buildKeyboardPage() {
    title(secret_ ? tr("Пароль / ключ", "Password / key") : tr("Ввод значения", "Enter a value"));
    button(root_, 528, 12, 100, 46, tr("Готово", "Done"), 100, true);
    textarea_ = formTextArea(root_, &panel_font_28, 24, 82, 752, numeric_ ? 20 : 128,
                             editing_ ? *editing_ : "", numeric_ ? "-.0123456789" : nullptr,
                             secret_ && !showSecret_);
    lv_obj_add_event_cb(
        textarea_,
        [](lv_event_t *e) {
            auto *s = static_cast<SetupView *>(lv_event_get_user_data(e));
            if (s->editing_)
                *s->editing_ =
                    lv_textarea_get_text(static_cast<lv_obj_t *>(lv_event_get_target(e)));
        },
        LV_EVENT_VALUE_CHANGED, this);
    if (secret_) {
        int y = 158;
        binarySwitch(root_, y, tr("Показать пароль", "Show password"), showSecret_,
                     tr("Нет", "No"), tr("Да", "Yes"), [this](bool value) {
                         showSecret_ = value;
                         lv_textarea_set_password_mode(textarea_, !value);
                     }, true, false);
    }
    auto *kb = formKeyboard(root_, textarea_, numeric_);
    lv_obj_add_event_cb(
        kb, [](lv_event_t *e) { static_cast<SetupView *>(lv_event_get_user_data(e))->action(100); },
        LV_EVENT_READY, this);
    lv_obj_add_event_cb(
        kb, [](lv_event_t *e) { static_cast<SetupView *>(lv_event_get_user_data(e))->action(100); },
        LV_EVENT_CANCEL, this);
}
} // namespace usc
