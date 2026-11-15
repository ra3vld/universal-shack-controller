#include "usc/screen.hpp"
#include "usc/wifi_view.hpp"
#include "usc/setup_view.hpp"
#include "wifi.hpp"
#include "setup.hpp"
#include "src/widgets/buttonmatrix/lv_buttonmatrix_private.h"
#include <cassert>
#include <cstring>
#include <iostream>
#include <fstream>
#include <filesystem>
#include <cstdlib>
#include <map>
using namespace usc;
struct Store : ConfigStorage {
    std::map<std::string, std::string> records;
    bool fail = false;
    bool read(std::string_view key, std::string &s) override {
        auto i = records.find(std::string(key));
        if (i == records.end())
            return false;
        s = i->second;
        return true;
    }
    bool write(std::string_view key, std::string_view value) override {
        if (fail)
            return false;
        records[std::string(key)] = value;
        return true;
    }
    bool remove(std::string_view key) override {
        records.erase(std::string(key));
        return true;
    }
};
static void validation() {
    for (uint32_t i : {0u, 1u, 42u, 99999999u, UINT32_MAX})
        assert(initialPasswordValid(initialPassword(i)));
    assert(initialPassword(42) == "00000042");
    assert(!initialPasswordValid("9a55fc0010eef112"));
    assert(!initialPasswordValid("1234567"));
    uint32_t value;
    assert(parseIpv4("192.168.1.20", value) && value == 0xc0a80114);
    for (auto bad : {"1.2.3", "256.1.1.1", "1.2.3.4.5", "1..2.3", " 1.2.3.4", "1.2.3.4x"})
        assert(!parseIpv4(bad, value));
    WifiSettings w{"Test",          "password",    false,    "192.168.1.20",
                   "255.255.255.0", "192.168.1.1", "1.1.1.1"};
    assert(validateWifi(w).empty());
    auto test = w;
    test.ip = "192.168.1.0";
    assert(validateWifi(test) == "wifi_ip_host");
    test = w;
    test.netmask = "255.0.255.0";
    assert(validateWifi(test) == "wifi_netmask");
    test = w;
    test.gateway = "192.168.2.1";
    assert(validateWifi(test) == "wifi_gateway");
    test = w;
    test.dns = "300.1.1.1";
    assert(validateWifi(test) == "wifi_dns");
    test = w;
    test.password = "short";
    assert(validateWifi(test) == "wifi_password");
    test = w;
    test.ip = "192.168.4.20";
    test.gateway = "192.168.4.1";
    assert(validateWifi(test) == "wifi_ap_subnet");
}
static lv_obj_t *find(lv_obj_t *o, const std::function<bool(lv_obj_t *)> &predicate) {
    if (predicate(o))
        return o;
    for (unsigned i = 0; i < lv_obj_get_child_count(o); ++i)
        if (auto *found = find(lv_obj_get_child(o, i), predicate))
            return found;
    return nullptr;
}
struct Ui {
    Store storage;
    SimulationFactory factory;
    Application app{storage, factory, 0x1234567800000000};
    PreviewWifi wifi{WifiSettings{}};
    std::unique_ptr<Screen> screen;
    Millis now = 1;
    static Configuration initial() {
        auto config = demoConfiguration();
        config.devices.to<JsonArray>();
        config.layout.pages[0].widgets.clear();
        config.network["mqttUri"] = "mqtts://example.test";
        config.network["mqttPassword"] = "preserve-secret";
        return config;
    }
    explicit Ui(Configuration config = initial()) : wifi(decodeWifi(config.network)) {
        storage.write("good", encodeConfig(config));
        std::string error;
        assert(app.begin(0, error));
        screen = std::make_unique<Screen>(app);
        screen->attachWifi(wifi);
        render();
    }
    WifiView &view() {
        return *screen->wifiView();
    }
    void render() {
        wifi.tick(now);
        app.tick(now);
        screen->render(now);
    }
    void capture(const char *name) {
        const char *directory = std::getenv("USC_SCREENSHOTS");
        if (!directory)
            return;
        std::filesystem::create_directories(directory);
        std::ofstream file(std::filesystem::path(directory) / (std::string(name) + ".ppm"),
                           std::ios::binary);
        file << "P6\n800 480\n255\n";
        for (uint16_t p : screen->pixels())
            for (unsigned char v : {static_cast<unsigned char>((p >> 11) * 255 / 31),
                                    static_cast<unsigned char>((p >> 5 & 63) * 255 / 63),
                                    static_cast<unsigned char>((p & 31) * 255 / 31)})
                file.put(char(v));
    }
    void advance(unsigned ms) {
        now += ms;
        render();
    }
    void point(double x, double y) {
        now += 30;
        screen->touch({true, true, {x, y}, now, 0});
        now += 30;
        screen->touch({true, false, {x, y}, now, 0});
        render();
    }
    void click(const char *text) {
        auto *o = find(view().root(), [&](auto *o) {
            return lv_obj_check_type(o, &lv_label_class) &&
                   std::string_view(lv_label_get_text(o)) == text;
        });
        if (!o) {
            std::cerr << "Missing label: " << text << "\n";
            assert(o);
        }
        lv_area_t a;
        lv_obj_get_coords(o, &a);
        point((a.x1 + a.x2) / 2., (a.y1 + a.y2) / 2.);
    }
    lv_obj_t *text(const char *text) {
        return find(view().root(), [&](auto *o) {
            return lv_obj_check_type(o, &lv_label_class) &&
                   std::string_view(lv_label_get_text(o)) == text;
        });
    }
    void key(const char *text) {
        auto *o =
            find(view().root(), [](auto *o) { return lv_obj_check_type(o, &lv_keyboard_class); });
        assert(o);
        auto *matrix = reinterpret_cast<lv_buttonmatrix_t *>(o);
        for (unsigned i = 0; i < matrix->btn_cnt; ++i)
            if (std::string_view(lv_buttonmatrix_get_button_text(o, i)) == text) {
                auto a = matrix->button_areas[i];
                lv_area_t p;
                lv_obj_get_coords(o, &p);
                point(p.x1 + (a.x1 + a.x2) / 2., p.y1 + (a.y1 + a.y2) / 2.);
                return;
            }
        assert(false);
    }
    void edit(const char *button, const char *value) {
        click(button);
        assert(view().page() == WifiView::Page::Keyboard);
        auto *o =
            find(view().root(), [](auto *o) { return lv_obj_check_type(o, &lv_textarea_class); });
        assert(o);
        lv_textarea_set_text(o, value);
        click("Готово");
    }
};
static void flow() {
    Ui ui;
    assert(ui.view().page() == WifiView::Page::Home);
    ui.capture("01-home");
    ui.click("EN");
    ui.capture("01-home-en");
    ui.click("RU");
    ui.screen->touch({true, true, {720, 45}, ui.now + 1, 1});
    ui.advance(201); // Lost browser contact must not block a physical touch.
    ui.click("Подключить Wi-Fi");
    assert(ui.view().page() == WifiView::Page::Networks);
    ui.advance(800);
    ui.capture("02-networks");
    ui.click("RA3VLD Shack   -42 dBm  WPA");
    assert(ui.view().page() == WifiView::Page::Credentials);
    ui.capture("03-password");
    ui.click("Нажмите для ввода / открытая сеть");
    assert(ui.view().page() == WifiView::Page::Keyboard);
    ui.capture("04-keyboard");
    for (auto key : {"p", "a", "s", "s", "w", "o", "r", "d"})
        ui.key(key);
    assert(ui.view().draft().password == "password");
    ui.click("EN");
    assert(ui.view().draft().password == "password");
    assert(ui.view().page() == WifiView::Page::Keyboard);
    ui.capture("04-keyboard-en");
    ui.click("RU");
    auto *ta =
        find(ui.view().root(), [](auto *o) { return lv_obj_check_type(o, &lv_textarea_class); });
    assert(lv_textarea_get_password_mode(ta));
    ui.advance(1600);
    assert(std::strchr(lv_label_get_text(lv_textarea_get_label(ta)), 'd') == nullptr);
    ui.click("Показать / скрыть");
    assert(!lv_textarea_get_password_mode(ta));
    ui.click("Готово");
    ui.click("Далее: IP-адрес");
    ui.capture("05-dhcp");
    ui.click("Статический IP");
    ui.click("...");
    for (char c : std::string("192.168.1.50")) {
        char key[2]{c, 0};
        ui.key(key);
    }
    assert(ui.view().draft().ip == "192.168.1.50");
    ui.click("Готово");
    ui.edit("...", "192.168.1.1");
    ui.capture("06-static");
    const auto beforeConnection = ui.app.config().revision;
    ui.click("Подключиться");
    assert(ui.view().page() == WifiView::Page::Connecting);
    ui.capture("07-connecting");
    assert(ui.app.config().revision == beforeConnection);
    ui.advance(1200);
    assert(ui.view().page() == WifiView::Page::Connected);
    ui.capture("08-connected");
    ui.click("Сохранить подключение");
    assert(ui.app.config().revision == beforeConnection + 1);
    auto saved = decodeWifi(ui.app.config().network);
    assert(saved.ip == "192.168.1.50" && !saved.dhcp && saved.password == "password");
    assert(std::string_view(ui.app.config().network["mqttPassword"] | "") == "preserve-secret");
    SimulationFactory other;
    Application reboot(ui.storage, other, 99);
    std::string error;
    assert(reboot.begin(0, error));
    assert(decodeWifi(reboot.config().network) == saved);
    // A second attempt can be cancelled without changing confirmed credentials.
    ui.click("Настройки сети");
    ui.advance(800);
    ui.click("RA3VLD Shack   -42 dBm  WPA");
    ui.edit("********", "wrongpass");
    ui.click("Далее: IP-адрес");
    ui.click("Подключиться");
    ui.advance(1200);
    assert(ui.view().draft().password == "wrongpass");
    assert(decodeWifi(ui.app.config().network) == saved);
    assert(ui.wifi.status().error == "wifi_auth");
    ui.click("Назад к настройкам");
    assert(ui.view().page() == WifiView::Page::Address);
    // Concurrent configuration changes cannot be overwritten by a stale local form.
    assert(!ui.app.saveWifi(saved, 0, ui.now, error) && error == "config_conflict");
    // DHCP path, IP failure and cancellation retain the original good record.
    ui.click("Автоматически (DHCP)");
    ui.click("Назад");
    ui.edit("*********", "password");
    ui.click("Далее: IP-адрес");
    ui.click("Подключиться");
    ui.advance(1200);
    assert(ui.view().page() == WifiView::Page::Connected);
    ui.storage.fail = true;
    ui.click("Сохранить подключение");
    assert(decodeWifi(ui.app.config().network) == saved);
    ui.storage.fail = false;
    ui.click("Вернуться");
    assert(!ui.wifi.status().trial);
    assert(ui.wifi.status().ip == saved.ip);
}
static void manualAndTimeout() {
    Ui ui;
    ui.click("Подключить Wi-Fi");
    ui.click("Скрытая сеть / вручную");
    assert(ui.view().page() == WifiView::Page::Keyboard);
    for (auto key : {"s", "h", "a", "c", "k"})
        ui.key(key);
    ui.click("Готово");
    assert(ui.view().draft().ssid == "shack");
    // An open network uses no password; an unconfirmed connection must expire.
    ui.click("Далее: IP-адрес");
    ui.click("Подключиться");
    ui.advance(1200);
    assert(ui.view().page() == WifiView::Page::Connected);
    ui.advance(60001);
    assert(!ui.wifi.status().trial && !ui.wifi.status().connected);
    assert(ui.view().page() == WifiView::Page::Connecting);
    assert(ui.wifi.status().error == "wifi_timeout");
    assert(decodeWifi(ui.app.config().network).ssid.empty());
}
static void workspaceNavigation() {
    auto config = Ui::initial();
    config.network["wifiSsid"] = "Shack";
    Ui ui(config);
    assert(ui.view().visible());
    // Real config API must refresh an already visible welcome/guide page.
    // Настоящий API раскладки должен обновить уже открытый экран приветствия.
    ui.click("Как добавить устройства");
    auto next = demoConfiguration();
    next.setup["completed"] = false;
    next.network.set(config.network);
    next.layout.pages.insert(next.layout.pages.begin(), config.layout.pages[0]);
    next.layout.pages[1].id = "work";
    JsonDocument body;
    body["expectedRevision"] = ui.app.config().revision;
    deserializeJson(body["config"], encodeConfig(next));
    std::string bytes;
    serializeJson(body, bytes);
    assert(ui.app.request("POST", "/api/v1/config/stage", bytes, ui.now).status == 200);
    assert(ui.app.request("POST", "/api/v1/config/confirm",
                          "{\"revision\":" + std::to_string(ui.app.config().revision) + "}",
                          ui.now).status == 200);
    ui.advance(1);
    auto *work = ui.text("К работе");
    assert(work);
    assert(!ui.text("Как добавить устройства"));
    assert(!ui.text("Подключить Wi-Fi") && !ui.text("Настроить Wi-Fi"));
    assert(ui.text("Настройки сети"));
    assert(lv_color_to_u32(lv_obj_get_style_bg_color(lv_obj_get_parent(work), LV_PART_MAIN)) ==
           lv_color_to_u32(lv_color_hex(0x60debd)));
    ui.capture("09-ready-ru");
    ui.click("EN");
    assert(ui.text("Start operating"));
    ui.capture("10-ready-en");
    ui.click("RU");
    ui.click("К работе");
    assert(!ui.view().visible());
    assert(ui.screen->pageIndex() == 1);
    ui.capture("11-workspace");
    for (const auto &s : ui.app.runtime().snapshots(ui.now))
        assert(!s.busy);
    // Opening settings still permits a deliberate change of the connected network.
    // Настройки сети доступны и после перехода к работе.
    ui.point(720, 468);
    assert(ui.view().visible());
    ui.click("Настройки сети");
    assert(ui.view().page() == WifiView::Page::Networks);

    for (bool connected : {false, true}) {
        auto startup = next;
        if (!connected)
            startup.network["wifiSsid"] = "";
        Ui boot(startup);
        PreviewMqtt mqtt;
        PreviewDiscovery discovery;
        boot.screen->attachSetup(mqtt, discovery);
        boot.render();
        assert(!boot.view().visible());
        assert(!boot.screen->setupView()->visible());
        assert(boot.screen->pageIndex() == 1);
        assert(!setupCompleted(boot.app.config()));
        for (const auto &s : boot.app.runtime().snapshots(boot.now))
            assert(!s.busy);
        auto empty = boot.app.config();
        std::string error;
        while (empty.devices.size()) {
            std::string id = empty.devices[0]["id"] | "";
            assert(removeDevice(empty, id, error));
        }
        JsonDocument request;
        request["expectedRevision"] = boot.app.config().revision;
        deserializeJson(request["config"], encodeConfig(empty));
        std::string body; serializeJson(request, body);
        assert(boot.app.request("POST", "/api/v1/config/stage", body, boot.now).status == 200);
        boot.render();
        assert(boot.screen->setupView()->currentPage() == SetupView::Page::Dashboard);
        assert(!boot.app.setupEditing());
    }
}
int main() {
    workspaceNavigation();
    validation();
    flow();
    manualAndTimeout();
    std::cout << "Wi-Fi validation, native keyboard, static/DHCP, persistence, rollback and "
                 "conflicts passed\n";
}
