#include "usc/screen.hpp"
#include "usc/frame.hpp"
#include "wifi.hpp"
#include "setup.hpp"
#include <chrono>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <unistd.h>
using namespace usc;
namespace {
class Files final : public ConfigStorage {
    std::filesystem::path path_;

  public:
    explicit Files(std::string path) : path_(std::move(path)) {
        std::filesystem::create_directories(path_);
    }
    bool read(std::string_view key, std::string &data) override {
        std::ifstream f(path_ / key);
        if (!f)
            return false;
        data.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    }
    bool write(std::string_view key, std::string_view data) override {
        auto tmp = path_ / (std::string(key) + ".tmp");
        std::ofstream f(tmp);
        f << data;
        f.close();
        if (!f)
            return false;
        std::filesystem::rename(tmp, path_ / key);
        return true;
    }
    bool remove(std::string_view key) override {
        std::error_code e;
        std::filesystem::remove(path_ / key, e);
        return !e;
    }
};
} // namespace
int main(int argc, char **argv) {
    Files storage(argc > 1 ? argv[1] : "build-host/state");
    std::string bytes, error;
    if (!storage.read("good", bytes)) {
        auto initial = demoConfiguration();
        if (argc > 2 && std::string_view(argv[2]) == "--onboarding") {
            initial.devices.to<JsonArray>();
            initial.layout.pages[0].widgets.clear();
        }
        storage.write("good", encodeConfig(initial));
    }
    SetupPreviewFactory factory;
    uint64_t boot = uint64_t(std::chrono::system_clock::now().time_since_epoch().count());
    Application app(storage, factory, boot);
    if (!app.begin(0, error)) {
        std::cerr << error << '\n';
        return 1;
    }
    Screen screen(app);
    PreviewWifi wifi(decodeWifi(app.config().network));
    screen.attachWifi(wifi);
    PreviewMqtt mqtt(decodeMqtt(app.config().network));
    PreviewDiscovery discovery;
    screen.attachSetup(mqtt, discovery);
    auto start = std::chrono::steady_clock::now();
    Millis rendered = 0;
    uint32_t frameSequence = 0;
    FrameStream frames;
    std::string input;
    for (;;) {
        auto now = Millis(std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() - start)
                              .count());
        app.tick(now);
        wifi.tick(now);
        mqtt.tick(now);
        discovery.tick(now);
        if (elapsed(now, rendered, 40)) {
            screen.render(now);
            rendered = now;
        }
        pollfd p{STDIN_FILENO, POLLIN, 0};
        if (poll(&p, 1, 10) <= 0)
            continue;
        char buffer[8192];
        auto n = read(STDIN_FILENO, buffer, sizeof buffer);
        if (n <= 0)
            break;
        input.append(buffer, n);
        if (input.size() > 262144)
            return 2;
        size_t end;
        while ((end = input.find('\n')) != input.npos) {
            std::string line = input.substr(0, end);
            input.erase(0, end + 1);
            JsonDocument request, response;
            if (deserializeJson(request, line)) {
                response["status"] = 400;
                response["body"] = "{}";
            } else {
                std::string method = request["method"] | "GET", path = request["path"] | "";
                std::string query;
                if (auto separator = path.find('?'); separator != path.npos) {
                    query = path.substr(separator + 1);
                    path.resize(separator);
                }
                if (path == "/api/v1/wifi" && method == "GET") {
                    auto s = wifi.status();
                    JsonDocument d;
                    d["connected"] = s.connected;
                    d["connecting"] = s.connecting;
                    d["scanning"] = s.scanning;
                    d["trial"] = s.trial;
                    d["ssid"] = s.ssid;
                    d["ip"] = s.ip;
                    d["error"] = s.error;
                    std::string out;
                    serializeJson(d, out);
                    response["status"] = 200;
                    response["body"] = out;
                } else if ((path == "/api/v1/screen" || path == "/api/v1/frame") && method == "GET") {
                    screen.render(now);
                    std::vector<uint8_t> bytes;
                    if (path == "/api/v1/frame") {
                        auto published = frames.publish(screen.pixels(), 800, 480, ++frameSequence, now);
                        if (query.starts_with("base=")) {
                            uint32_t base = 0;
                            auto parsed = std::from_chars(query.data() + 5, query.data() + query.size(), base);
                            if (parsed.ec != std::errc{} || parsed.ptr != query.data() + query.size()) {
                                std::cout << "{\"status\":400,\"body\":\"{}\"}" << std::endl;
                                continue;
                            }
                            bytes = *published->packet(base);
                        } else bytes = encodeFrame(screen.pixels(), 800, 480, frameSequence, now);
                    }
                    else for (auto pixel : screen.pixels()) {
                        bytes.push_back(pixel & 255);
                        bytes.push_back(pixel >> 8);
                    }
                    static constexpr char digits[] = "0123456789abcdef";
                    std::string hex;
                    hex.reserve(bytes.size() * 2);
                    for (auto byte : bytes) {
                        hex += digits[byte >> 4];
                        hex += digits[byte & 15];
                    }
                    std::cout << "{\"status\":200,\"hex\":\"" << hex << "\"}" << std::endl;
                    continue;
                } else if (path == "/api/v1/touch" && method == "POST") {
                    JsonDocument body;
                    deserializeJson(body, request["body"].as<std::string>());
                    screen.touch({body["healthy"] | true,
                                  body["down"] | false,
                                  {body["x"] | 0., body["y"] | 0.},
                                  now,
                                  0});
                    response["status"] = 200;
                    response["body"] = "{}";
                } else if (path == "/api/v1/page" && method == "POST") {
                    JsonDocument body;
                    deserializeJson(body, request["body"].as<std::string>());
                    screen.page(body["index"] | 0u, now);
                    response["status"] = 200;
                    response["body"] = "{}";
                } else {
                    auto result = app.request(method, path, request["body"] | "", now);
                    response["status"] = result.status;
                    response["body"] = result.body;
                }
            }
            std::string encoded;
            serializeJson(response, encoded);
            std::cout << encoded << std::endl;
        }
    }
    app.runtime().shutdown(0);
}
