// SPDX-License-Identifier: GPL-3.0-or-later
#include "remote_api.hpp"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_random.h"
#include "shack_wire.hpp"
#include <cstdio>
namespace usc::idf {
namespace {
std::string escaped(std::string_view s) {
    std::string out;
    const char hex[] = "0123456789ABCDEF";
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') out += c;
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}
}
HttpResponse remoteRequest(const Configuration &c, std::string_view body) {
    JsonDocument d;
    if (deserializeJson(d,body)) return {400,"{\"error\":\"invalid_json\"}"};
    const std::string method=d["method"]|"GET",path=d["path"]|"/api/status";
    const bool shackRead = method == "GET" && path == shack::tunerPath("tuner");
    if ((method != "GET" && method != "POST") || (!shackRead && !path.starts_with("/api/")) ||
        path.find_first_of("?#\\\r\n") != path.npos || path.find("..") != path.npos)
        return {400,"{\"error\":\"remote_path\"}"};
    if (method == "POST" && (!d["expectedRevision"].is<uint32_t>() || d["expectedRevision"].as<uint32_t>() != c.revision))
        return {409,"{\"error\":\"config_conflict\"}"};
    // Fixed device bindings are the only destination; no arbitrary proxy URLs.
    std::string peer;
    for (auto device:c.devices.as<JsonArrayConst>())
        if (std::string_view(device["id"]|"")==std::string_view(d["device"]|"")) {
            auto driver=std::string_view(device["driver"]|"");
            if (driver!="g5500_hud" && driver!="ldg_http") return {400,"{\"error\":\"remote_http_unavailable\"}"};
            if (shackRead && driver != "ldg_http") return {400,"{\"error\":\"shack_tuner_required\"}"};
            peer=device["peer"]|"";
        }
    std::string base,user,password;
    for (auto p:c.network["peers"].as<JsonArrayConst>()) if (peer==(p["id"]|"")) {
        base=p["url"]|"";
        if (base.empty() && p["host"].is<const char *>()) base="http://"+p["host"].as<std::string>();
        user=p["username"]|""; password=p["password"]|"";
    }
    if (peer.empty() || base.empty()) return {404,"{\"error\":\"remote_device_missing\"}"};
    while(base.ends_with('/'))base.pop_back();
    const std::string url=base+path;
    std::string form;
    for (auto pair:d["form"].as<JsonObjectConst>()) {
        if (!form.empty())form+='&';
        form+=escaped(pair.key().c_str())+'='+escaped(pair.value().as<std::string>());
    }
    esp_http_client_config_t cfg{};
    cfg.url=url.c_str();cfg.timeout_ms=3000;cfg.buffer_size=1024;
    cfg.username=user.c_str();cfg.password=password.c_str();cfg.auth_type=HTTP_AUTH_TYPE_BASIC;
    cfg.crt_bundle_attach=esp_crt_bundle_attach;cfg.disable_auto_redirect=true;
    auto client=esp_http_client_init(&cfg);
    if (!client)return {503,"{\"error\":\"remote_memory\"}"};
    char requestId[shack::MaxId + 1]{};
    if (shackRead) {
        char version[16];
        snprintf(version, sizeof version, "%u.%u", shack::Major, shack::Minor);
        snprintf(requestId, sizeof requestId, "usc-%08lx%08lx", (unsigned long)esp_random(),
                 (unsigned long)esp_random());
        esp_http_client_set_header(client, shack::VersionHeader, version);
        esp_http_client_set_header(client, shack::IdHeader, requestId);
        esp_http_client_set_header(client, "Accept", "application/json");
    }
    if (method=="POST") {
        esp_http_client_set_method(client,HTTP_METHOD_POST);
        esp_http_client_set_header(client,"Content-Type","application/x-www-form-urlencoded");
        esp_http_client_set_header(client,"X-Requested-With","XMLHttpRequest");
    }
    auto result=esp_http_client_open(client,method=="POST"?form.size():0);
    if (result==ESP_OK && method=="POST" && !form.empty() && esp_http_client_write(client,form.data(),form.size())!=int(form.size()))result=ESP_FAIL;
    if (result==ESP_OK)esp_http_client_fetch_headers(client);
    const int status=esp_http_client_get_status_code(client);
    const size_t limit = shackRead ? shack::MaxPacket : 65535;
    std::string response; char chunk[1024];
    while (result == ESP_OK && response.size() <= limit) {
        const int n=esp_http_client_read(client,chunk,sizeof chunk);
        if(n<0){result=ESP_FAIL;break;}if(!n)break;response.append(chunk,n);
    }
    const bool complete = esp_http_client_is_complete_data_received(client);
    esp_http_client_cleanup(client);
    if (shackRead && (!complete || (status == 200 && !shack::matchesState(response, requestId, "tuner"))))
        return {502,"{\"error\":\"shack_response\"}"};
    JsonDocument check;
    if(result!=ESP_OK || response.size()>limit || deserializeJson(check,response))
        return {502,"{\"error\":\"remote_response\"}"};
    return {status,std::move(response)};
}
}
