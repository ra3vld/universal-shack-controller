// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/wifi_view.hpp"
#include "usc/native_form.hpp"
#include "usc/setup.hpp"
#include <algorithm>
#include <cstring>
LV_FONT_DECLARE(panel_font_18)
LV_FONT_DECLARE(crowpanel_font_22)
LV_FONT_DECLARE(panel_font_28)
LV_FONT_DECLARE(usc_setup_font_36)
namespace usc {
namespace {
lv_font_t font22, font28, font36;
constexpr uint32_t muted = 0x8ea5b8, accent = 0x60debd;
std::string message(std::string_view error, bool ru) {
    struct Text {
        const char *code, *ru, *en;
    };
    for (const auto &t :
         {Text{"wifi_ssid", "Введите имя сети (до 32 байт)",
               "Enter a network name (up to 32 bytes)"},
          Text{"wifi_password", "Пароль: 8–63 символа, либо пусто для открытой сети.",
               "Password: 8–63 characters, or empty for an open network."},
          Text{"wifi_ip", "Проверьте IP-адрес", "Check the IP address"},
          Text{"wifi_ip_host", "Этот адрес занят адресом сети или broadcast",
               "Use a host address, not network or broadcast"},
          Text{"wifi_netmask", "Проверьте маску подсети", "Check the subnet mask"},
          Text{"wifi_gateway", "Шлюз должен быть в той же подсети",
               "The gateway must be in the same subnet"},
          Text{"wifi_dns", "Проверьте адрес DNS", "Check the DNS address"},
          Text{"wifi_ap_subnet", "Выберите подсеть, отличную от 192.168.4.x",
               "Use a subnet other than the fallback AP subnet"},
          Text{"wifi_auth", "Сеть отклонила пароль. Проверьте его и повторите.",
               "Authentication failed. Check the password and try again."},
          Text{"wifi_not_found", "Сеть не найдена. Обновите список или введите имя вручную.",
               "Network not found. Scan again or enter its name."},
          Text{"wifi_timeout", "Не удалось получить адрес. Проверьте пароль и настройки IP.",
               "No address received. Check password and IP settings."},
          Text{"wifi_scan", "Не удалось найти сети. Попробуйте обновить список.",
               "Scan failed. Try refreshing the network list."},
          Text{"wifi_unavailable", "Wi-Fi временно недоступен", "Wi-Fi is unavailable"},
          Text{"wifi_not_connected", "Связь потеряна. Подключитесь ещё раз.",
               "Connection lost. Connect again."},
          Text{"config_conflict", "Настройки изменились. Закройте мастер и откройте снова.",
               "Configuration changed. Close setup and reopen it."},
          Text{"storage_verify", "Не удалось сохранить настройки. Повторите попытку.",
               "Could not save settings. Please try again."},
          Text{"wifi_busy", "Дождитесь завершения текущей операции",
               "Wait for the current operation"}})
        if (error == t.code)
            return ru ? t.ru : t.en;
    return ru ? "Не удалось применить настройки. Повторите попытку."
              : "Could not apply settings. Try again.";
}
} // namespace
const char *WifiView::tr(const char *ru, const char *en) const {
    return language_ == "ru" ? ru : en;
}
bool WifiView::hasWidgets() const {
    const auto &pages = app_.config().layout.pages;
    return std::any_of(pages.begin(), pages.end(),
                       [](const auto &p) { return !p.widgets.empty(); });
}
WifiView::WifiView(Application &app, WifiService &service, bool welcome)
    : app_(app), service_(service), page_(welcome ? Page::Home : Page::Hidden), pixels_(800 * 480) {
    font22 = crowpanel_font_22;
    font22.fallback = &lv_font_montserrat_22;
    font28 = panel_font_28;
    font28.fallback = &lv_font_montserrat_28;
    font36 = usc_setup_font_36;
    font36.fallback = &lv_font_montserrat_28;
    display_ = lv_display_create(800, 480);
    lv_display_set_color_format(display_, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display_, pixels_.data(), nullptr, pixels_.size() * 2,
                           LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(
        display_, [](lv_display_t *d, const lv_area_t *, uint8_t *) { lv_display_flush_ready(d); });
    lv_display_set_default(display_);
    root_ = lv_display_get_screen_active(display_);
    pointer_ = lv_indev_create();
    lv_indev_set_type(pointer_, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer_, display_);
    lv_indev_set_mode(pointer_, LV_INDEV_MODE_EVENT);
    lv_indev_set_user_data(pointer_, this);
    lv_indev_set_read_cb(pointer_, [](lv_indev_t *indev, lv_indev_data_t *data) {
        auto &s = *static_cast<WifiView *>(lv_indev_get_user_data(indev));
        data->point = {int32_t(s.point_.x), int32_t(s.point_.y)};
        data->state = s.down_ ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    });
    draft_ = decodeWifi(app.config().network);
    language_ = app.config().setup["language"] | "ru";
    revision_ = app.config().revision;
    layoutRevision_ = app.config().layout.revision;
    status_ = service_.status();
}
WifiView::~WifiView() {
    lv_indev_delete(pointer_);
    lv_display_delete(display_);
}
void WifiView::setPage(Page page) {
    page_ = page;
    dirty_ = true;
}
void WifiView::open() {
    draft_ = decodeWifi(app_.config().network);
    revision_ = app_.config().revision;
    error_.clear();
    setPage(Page::Home);
}
void WifiView::cancelInput() {
    down_ = false;
    pendingRelease_ = true;
    lv_indev_reset(pointer_, nullptr);
}
void WifiView::touch(const Touch &touch) {
    now_ = touch.at;
    lastInput_ = touch.at;
    if (!touch.healthy) {
        cancelInput();
        return;
    }
    if (pendingRelease_) {
        down_ = false;
        lv_indev_read(pointer_);
        pendingRelease_ = false;
    }
    point_ = touch.point;
    down_ = touch.down;
    lv_indev_read(pointer_);
}
lv_obj_t *WifiView::label(lv_obj_t *parent, int x, int y, int w, const std::string &text, int size,
                          uint32_t color) {
    auto *o = lv_label_create(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_width(o, w);
    lv_label_set_text(o, text.c_str());
    lv_obj_set_style_text_font(o,
                               size >= 36   ? &font36
                               : size >= 28 ? &font28
                               : size <= 18 ? &panel_font_18
                                            : &font22,
                               0);
    lv_obj_set_style_text_color(o, lv_color_hex(color), 0);
    lv_label_set_long_mode(o, LV_LABEL_LONG_WRAP);
    return o;
}
lv_obj_t *WifiView::box(int x, int y, int w, int h, uint32_t color) {
    auto *o = lv_obj_create(root_);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 18, 0);
    return o;
}
lv_obj_t *WifiView::button(lv_obj_t *parent, int x, int y, int w, int h, const std::string &text,
                           int id, bool primary) {
    auto *o = lv_button_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, 12, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(primary ? accent : 0x21394b), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(primary ? 0x42b99c : 0x34566b), LV_STATE_PRESSED);
    auto *title = label(o, 10, 0, w - 20, text, 22, primary ? 0x09231f : 0xe7eef5);
    if (id >= 100)
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);
    auto action = std::make_unique<Action>(Action{this, id});
    lv_obj_add_event_cb(
        o,
        [](lv_event_t *e) {
            auto *a = static_cast<Action *>(lv_event_get_user_data(e));
            a->self->action(a->id);
        },
        LV_EVENT_CLICKED, action.get());
    actions_.push_back(std::move(action));
    return o;
}
void WifiView::heading(const std::string &title, const std::string &subtitle) {
    label(root_, 30, 20, 100, "USC", 28, accent);
    auto *caption = label(root_, 142, 22, 480, title, 28);
    lv_label_set_long_mode(caption, LV_LABEL_LONG_DOT);
    label(root_, 30, 67, 740, subtitle, 22, muted);
}
void WifiView::edit(unsigned field, Page back) {
    field_ = field;
    keyboardReturn_ = back;
    reveal_ = false;
    setPage(Page::Keyboard);
}
std::string &WifiView::field() {
    switch (field_) {
    case 0:
        return draft_.ssid;
    case 1:
        return draft_.password;
    case 2:
        return draft_.ip;
    case 3:
        return draft_.netmask;
    case 4:
        return draft_.gateway;
    default:
        return draft_.dns;
    }
}
void WifiView::action(int id) {
    error_.clear();
    if (id >= 100) {
        auto i = unsigned(id - 100);
        if (i < status_.networks.size() && status_.networks[i].supported) {
            if (draft_.ssid != status_.networks[i].ssid)
                draft_.password.clear();
            draft_.ssid = status_.networks[i].ssid;
            setPage(Page::Credentials);
        }
        return;
    }
    switch (id) {
    case 1:
        if (service_.scan(error_))
            setPage(Page::Networks);
        else
            dirty_ = true;
        break;
    case 2:
        service_.cancel();
        setPage(Page::Home);
        break;
    case 3:
        draft_.ssid.clear();
        draft_.password.clear();
        setPage(Page::Credentials);
        edit(0, Page::Credentials);
        break;
    case 4:
        edit(0, Page::Credentials);
        break;
    case 5:
        edit(1, Page::Credentials);
        break;
    case 6:
        if (auto e = validateWifi(WifiSettings{draft_.ssid, draft_.password}); !e.empty()) {
            error_ = e;
            dirty_ = true;
        } else
            setPage(Page::Address);
        break;
    case 7:
        draft_.dhcp = true;
        dirty_ = true;
        break;
    case 8:
        draft_.dhcp = false;
        dirty_ = true;
        break;
    case 9:
        edit(2, Page::Address);
        break;
    case 10:
        edit(3, Page::Address);
        break;
    case 11:
        edit(4, Page::Address);
        break;
    case 12:
        edit(5, Page::Address);
        break;
    case 13:
        if (service_.connect(draft_, error_))
            setPage(Page::Connecting);
        else
            dirty_ = true;
        break;
    case 14:
        service_.cancel();
        setPage(Page::Address);
        break;
    case 15:
        if (service_.keep(
                [&](std::string &error) { return app_.saveWifi(draft_, revision_, now_, error); },
                error_)) {
            revision_ = app_.config().revision;
            setPage(Page::Home);
            if (saved_)
                saved_();
        } else
            dirty_ = true;
        break;
    case 16:
        setPage(Page::Credentials);
        break;
    case 17:
        reveal_ = !reveal_;
        if (textarea_)
            lv_textarea_set_password_mode(textarea_, !reveal_);
        break;
    case 18:
        setPage(keyboardReturn_);
        break;
    case 21:
    case 22: {
        const bool ru = id == 21;
        if (!app_.saveLanguage(ru ? "ru" : "en", revision_, error_)) {
            dirty_ = true;
            break;
        }
        revision_ = app_.config().revision;
        language(ru);
        if (languageChanged_)
            languageChanged_(ru);
        dirty_ = true;
        break;
    }
    case 20:
        if (hasWidgets() || (closed_ && setupCompleted(app_.config()))) {
            hide();
            if (closed_)
                closed_();
            break;
        }
        setPage(Page::Guide);
        break;
    default:
        break;
    }
}
void WifiView::build() {
    lv_display_set_default(display_);
    lv_indev_reset(pointer_, nullptr);
    down_ = false;
    lv_obj_clean(root_);
    actions_.clear();
    textarea_ = nullptr;
    lv_obj_remove_style_all(root_);
    lv_obj_set_style_bg_color(root_, lv_color_hex(0x09131e), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_obj_set_style_text_font(root_, &font22, 0);
    lv_obj_set_scrollable(root_, false);
    if (page_ == Page::Hidden) {
        auto *rail = box(0, 456, 800, 24, 0x162b39);
        lv_obj_set_style_radius(rail, 0, 0);
        auto *l = label(rail, 12, 0, 100, "<", 22, muted);
        (void)l;
        l = label(rail, 305, 0, 190, settingsNavigation_ ? tr("Настройки", "Settings") : "Wi-Fi",
                  22, accent);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        l = label(rail, 690, 0, 96, ">", 22, muted);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
        return;
    }
    if (page_ == Page::Home || page_ == Page::Guide) {
        label(root_, 32, 22, 180, "USC", 36, accent);
        auto *card = box(520, 112, 248, 300);
        label(card, 20, 20, 210, tr("Точка доступа", "Access point"), 22, accent);
        label(card, 20, 66, 210, status_.apSsid.empty() ? "USC" : status_.apSsid, 22);
        label(card, 20, 110, 210, tr("Пароль", "Password"), 22, muted);
        label(card, 20, 150, 220, status_.apPassword, 36);
        label(card, 20, 222, 210, "192.168.4.1", 28);
        label(card, 20, 264, 210, tr("Браузер / Wi-Fi", "Browser / Wi-Fi"), 22, muted);
        bool work = hasWidgets();
        bool guide = page_ == Page::Guide && !work;
        label(root_, 32, 123, 455,
              work    ? tr("Всё готово\nк работе", "Ready to\noperate")
              : guide ? tr("Добавьте ваши\nустройства", "Add your\ndevices")
              : status_.connected
                  ? tr("Вы в сети.", "You're connected.")
                  : tr("Соберём ваш\nцентр управления", "Build your\ncontrol center"),
              36);
        std::string caption =
            guide ? tr("Откройте адрес в браузере, добавьте устройства и расставьте виджеты.",
                       "Open the address in your browser, add devices and arrange widgets.")
            : status_.connected ? status_.ssid + "\nhttp://" + status_.ip
            : work              ? tr("Устройства и виджеты готовы. Откройте рабочую панель.",
                                     "Your devices and widgets are ready. Open the workspace.")
                                : tr("Подключитесь к домашней сети прямо с этого экрана.",
                                     "Join your Wi-Fi network right from this screen.");
        if (!error_.empty())
            caption = message(error_, language_ == "ru");
        label(root_, 32, 235, 450, caption, 22, error_.empty() ? muted : 0xf3b16a);
        bool dashboard = closed_ && setupCompleted(app_.config());
        const char *destination = work        ? tr("К работе", "Start operating")
                                  : dashboard ? tr("Основной экран", "Dashboard")
                                              : tr("Как добавить устройства", "How to add devices");
        if (work || status_.connected) {
            button(root_, 32, 335, 450, 58, destination, 20, true);
            button(root_, 32, 408, 450, 44,
                   status_.connected ? tr("Настройки сети", "Network settings")
                                     : tr("Подключить Wi-Fi", "Connect Wi-Fi"),
                   1);
        } else {
            button(root_, 32, 335, 450, 58, tr("Подключить Wi-Fi", "Connect Wi-Fi"), 1, true);
            button(root_, 32, 408, 450, 44, destination, 20);
        }
        if (status_.simulated)
            label(root_, 528, 434, 250, "SIM / preview", 22, muted);
    } else if (page_ == Page::Networks) {
        heading(tr("Выберите сеть", "Choose a network"),
                tr("Сети Wi-Fi 2.4 ГГц рядом с устройством", "Nearby 2.4 GHz Wi-Fi networks"));
        auto *list = box(30, 108, 740, 258, 0x101f2d);
        lv_obj_set_scrollable(list, true);
        lv_obj_set_scroll_dir(list, LV_DIR_VER);
        if (status_.scanning)
            label(list, 20, 25, 680, tr("Поиск сетей...", "Scanning..."), 28, accent);
        else if (status_.networks.empty())
            label(list, 20, 25, 680,
                  tr("Сети не найдены. Обновите список или введите имя вручную.",
                     "No networks found. Refresh or enter a network name."),
                  22, muted);
        else
            for (unsigned i = 0; i < status_.networks.size(); ++i) {
                const auto &n = status_.networks[i];
                auto text = n.ssid + "   " + std::to_string(n.rssi) + " dBm  " +
                            (n.secure ? "WPA" : "OPEN");
                auto *b = button(list, 10, 10 + i * 56, 720, 48, text, 100 + i);
                if (!n.supported)
                    lv_obj_add_state(b, LV_STATE_DISABLED);
            }
        button(root_, 30, 405, 130, 48, tr("Назад", "Back"), 2);
        button(root_, 175, 405, 230, 48, tr("Обновить", "Refresh"), 1);
        button(root_, 420, 405, 350, 48, tr("Скрытая сеть / вручную", "Hidden network / manual"), 3,
               true);
    } else if (page_ == Page::Credentials) {
        heading(tr("Пароль сети", "Network password"),
                tr("Проверьте имя сети и введите пароль",
                   "Check the network name and enter its password"));
        auto *card = box(30, 112, 740, 230);
        label(card, 20, 18, 690, tr("Сеть Wi-Fi", "Wi-Fi network"), 22, muted);
        button(card, 18, 55, 704, 58,
               draft_.ssid.empty() ? tr("Введите имя сети", "Enter network name") : draft_.ssid, 4);
        label(card, 20, 127, 690, tr("Пароль", "Password"), 22, muted);
        button(card, 18, 164, 704, 52,
               draft_.password.empty()
                   ? tr("Нажмите для ввода / открытая сеть", "Tap to enter / open network")
                   : std::string(draft_.password.size(), '*'),
               5);
        button(root_, 30, 405, 170, 48, tr("Назад", "Back"), 1);
        button(root_, 525, 405, 245, 48, tr("Далее: IP-адрес", "Next: IP address"), 6, true);
    } else if (page_ == Page::Address) {
        heading(tr("Адрес в сети", "Network address"), draft_.ssid);
        button(root_, 30, 105, 355, 48, tr("Автоматически (DHCP)", "Automatic (DHCP)"), 7,
               draft_.dhcp);
        button(root_, 400, 105, 370, 48, tr("Статический IP", "Static IP"), 8, !draft_.dhcp);
        if (draft_.dhcp)
            label(root_, 46, 200, 700,
                  tr("Роутер назначит IP-адрес, шлюз и DNS автоматически.",
                     "Your router will assign the IP address, gateway and DNS."),
                  28, muted);
        else {
            const char *ru[] = {"IP-адрес", "Маска подсети", "Шлюз", "DNS (пусто = шлюз)"};
            const char *en[] = {"IP address", "Subnet mask", "Gateway", "DNS (empty = gateway)"};
            const std::string *values[] = {&draft_.ip, &draft_.netmask, &draft_.gateway,
                                           &draft_.dns};
            for (unsigned i = 0; i < 4; ++i) {
                int x = i % 2 ? 410 : 30, y = i < 2 ? 168 : 264;
                label(root_, x, y, 350, language_ == "ru" ? ru[i] : en[i], 22, muted);
                button(root_, x, y + 33, 360, 52, values[i]->empty() ? "..." : *values[i], 9 + i);
            }
        }
        button(root_, 30, 414, 170, 48, tr("Назад", "Back"), 16);
        button(root_, 510, 414, 260, 48, tr("Подключиться", "Connect"), 13, true);
    } else if (page_ == Page::Keyboard) {
        const char *ru[] = {"Имя сети", "Пароль Wi-Fi", "IP-адрес", "Маска подсети", "Шлюз", "DNS"};
        const char *en[] = {"Network name", "Wi-Fi password", "IP address",
                            "Subnet mask",  "Gateway",        "DNS"};
        label(root_, 30, 16, 480, language_ == "ru" ? ru[field_] : en[field_], 28);
        button(root_, 528, 12, 100, 44, tr("Готово", "Done"), 18, true);
        textarea_ =
            formTextArea(root_, &font28, 30, 76, 740,
                         field_ == 0   ? 32
                         : field_ == 1 ? 63
                                       : 15,
                         field(), field_ >= 2 ? "0123456789." : nullptr, field_ == 1 && !reveal_);
        lv_obj_add_event_cb(
            textarea_,
            [](lv_event_t *e) {
                auto *s = static_cast<WifiView *>(lv_event_get_user_data(e));
                s->field() = lv_textarea_get_text(static_cast<lv_obj_t *>(lv_event_get_target(e)));
            },
            LV_EVENT_VALUE_CHANGED, this);
        if (field_ == 1)
            button(root_, 30, 155, 300, 42, tr("Показать / скрыть", "Show / hide"), 17);
        auto *keyboard = formKeyboard(root_, textarea_, field_ >= 2);
        lv_obj_add_event_cb(
            keyboard,
            [](lv_event_t *e) { static_cast<WifiView *>(lv_event_get_user_data(e))->action(18); },
            LV_EVENT_READY, this);
        lv_obj_add_event_cb(
            keyboard,
            [](lv_event_t *e) { static_cast<WifiView *>(lv_event_get_user_data(e))->action(18); },
            LV_EVENT_CANCEL, this);
    } else if (page_ == Page::Connecting) {
        heading(tr("Подключение", "Connecting"), draft_.ssid);
        auto *card = box(30, 116, 740, 250);
        label(card, 28, 28, 680,
              error_.empty() ? tr("Устанавливаем связь...", "Joining your network...")
                             : message(error_, language_ == "ru"),
              28, error_.empty() ? accent : 0xf3b16a);
        label(card, 28, 126, 680,
              tr("Настройки сохранятся после подключения и вашего подтверждения.",
                 "Settings will be saved after connection and your confirmation."),
              22, muted);
        button(root_, 30, 405, 300, 48, tr("Назад к настройкам", "Back to settings"), 14);
    } else if (page_ == Page::Connected) {
        heading(tr("Соединение установлено", "Connection established"), draft_.ssid);
        auto *card = box(30, 116, 740, 250);
        label(card, 28, 24, 680, tr("Готово. Ваш адрес:", "Ready. Your address:"), 28, accent);
        label(card, 28, 83, 680, "http://" + status_.ip, 36);
        label(card, 28, 165, 680,
              tr("Сохраните подключение. Без подтверждения вернутся прежние настройки.",
                 "Keep this connection. Without confirmation the previous settings will return."),
              22, muted);
        button(root_, 30, 405, 250, 48, tr("Вернуться", "Go back"), 14);
        button(root_, 385, 405, 385, 48, tr("Сохранить подключение", "Keep connection"), 15, true);
    }
    button(root_, 640, 12, 62, 46, "RU", 21, russian());
    button(root_, 714, 12, 62, 46, "EN", 22, !russian());
    if (!error_.empty() && page_ != Page::Connecting && page_ != Page::Home && page_ != Page::Guide)
        label(root_, 30, 370, 740, message(error_, language_ == "ru"), 18, 0xf3b16a);
}
void WifiView::render(Millis now) {
    now_ = now;
    if (layoutRevision_ != app_.config().layout.revision) {
        layoutRevision_ = app_.config().layout.revision;
        if (page_ == Page::Home || page_ == Page::Guide) {
            revision_ = app_.config().revision;
            dirty_ = true;
        }
    }
    if (down_ && elapsed(now, lastInput_, 150))
        cancelInput();
    if (pendingRelease_) {
        lv_indev_read(pointer_);
        pendingRelease_ = false;
    }
    auto next = service_.status();
    if (page_ == Page::Networks &&
        (next.scanning != status_.scanning || next.scanRevision != status_.scanRevision))
        dirty_ = true;
    if (page_ == Page::Networks && !next.error.empty() && next.error != status_.error) {
        error_ = next.error;
        dirty_ = true;
    }
    if (page_ == Page::Connecting) {
        if (next.trial && next.connected) {
            setPage(Page::Connected);
            error_.clear();
        } else if (!next.connecting && !next.trial && !next.error.empty() && error_ != next.error) {
            error_ = next.error;
            dirty_ = true;
        }
    }
    if (page_ == Page::Connected && (!next.trial || !next.connected)) {
        error_ = next.error.empty() ? "wifi_not_connected" : next.error;
        setPage(Page::Connecting);
    }
    if ((page_ == Page::Home || page_ == Page::Guide) &&
        (next.connected != status_.connected || next.ip != status_.ip))
        dirty_ = true;
    status_ = std::move(next);
    if (dirty_) {
        build();
        dirty_ = false;
    }
    if (visible())
        lv_timer_handler();
    lv_refr_now(display_);
}
void WifiView::navigation(std::vector<uint16_t> &out, unsigned width, unsigned height) {
    if (width == 800 && height >= 24) {
        std::copy_n(pixels_.data() + 456 * 800, 24 * 800, out.data() + (height - 24) * width);
        return;
    }
    for (unsigned y = 0; y < 24 && y < height; ++y)
        for (unsigned x = 0; x < width; ++x) {
            unsigned sx = x * 800 / width;
            out[(height - 24 + y) * width + x] = pixels_[(456 + y) * 800 + sx];
        }
}
} // namespace usc
