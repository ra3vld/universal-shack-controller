// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/usb_protocol.hpp"
#include <cassert>
#include <iostream>
using namespace usc;
int main() {
    auto response = encodeUsbResponse("test", 200, "{\"ok\":true}", 8, std::string(64, 'a'));
    assert(response.starts_with("@USC ") && response.ends_with("\n"));
    JsonDocument reply; assert(!deserializeJson(reply, response.substr(5)));
    assert(reply["id"] == "test" && reply["body"]["ok"] == true && reply["bytes"] == 8);
    auto malformed = encodeUsbResponse({}, 400, "{\"error\":\"invalid_usb_request\"}");
    assert(!deserializeJson(reply, malformed.substr(5)));
    assert(reply["id"].is<const char *>() && reply["id"] == "");
    UsbRequest request; std::string error;
    auto decode=[&](std::string json) { return decodeUsbRequest("@USC "+json,request,error); };
    assert(decode(R"({"v":1,"id":"get","method":"GET","path":"/api/v1/config"})"));
    assert(request.body.empty() && !request.bytes);
    assert(decode(R"({"v":1,"id":"put","method":"POST","path":"/api/v1/config/stage","body":{"expectedRevision":9,"config":{"network":{"wifiPassword":"secret"}}}})"));
    JsonDocument body; assert(!deserializeJson(body,request.body));
    assert(body["expectedRevision"] == 9 && body["config"]["network"]["wifiPassword"] == "secret");
    for (const char *bad : {
        R"({"v":2,"id":"x","method":"GET","path":"/api/v1/state"})",
        R"({"v":1,"id":"","method":"GET","path":"/api/v1/state"})",
        R"({"v":1,"id":"x","method":"DELETE","path":"/api/v1/state"})",
        R"({"v":1,"id":"x","method":"GET","path":"/other"})",
        R"({"v":1,"id":"x","method":"POST","path":"/api/v1/ota","bytes":-1})",
        R"({"v":1,"id":"x","method":"POST","path":"/api/v1/ota","bytes":16777217})",
        R"({"v":1,"id":"x","method":"POST","path":"/api/v1/ota","bytes":4096})",
        R"({"v":1,"id":"x","method":"POST","path":"/api/v1/command","bytes":1024})",
        R"({"v":1,"id":"x","method":"POST","path":"/api/v1/ota","bytes":4096,"sha256":"x"})"}) assert(!decode(bad));
    JsonDocument large;
    large["v"]=1; large["id"]="large"; large["method"]="POST"; large["path"]="/api/v1/operation";
    for(unsigned i=0;i<100;++i) large["body"]["padding"].add(std::string(1000,'x')+std::to_string(i));
    std::string wire; serializeJson(large,wire); wire.insert(0,"@USC ");
    assert(decodeUsbRequest(wire,request,error));
    JsonDocument roundTrip; assert(!deserializeJson(roundTrip,request.body));
    assert(roundTrip["padding"].size()==100 && roundTrip["padding"][99].as<std::string>()==std::string(1000,'x')+"99");
    // The application library bounds individual strings independently of document size.
    assert(!decodeUsbRequest("@USC {\"v\":1,\"id\":\"bad-string\",\"method\":\"POST\",\"path\":\"/api/v1/operation\",\"body\":{\"padding\":\""+std::string(100000,'x')+"\"}}",request,error));
    std::string ota=R"({"v":1,"id":"ota","method":"POST","path":"/api/v1/ota","bytes":4096,"sha256":")"+std::string(64,'a')+"\"}";
    assert(decode(ota) && request.bytes==4096);
    UsbLineReader line;
    for (char c : std::string("@USC ")+ota) assert(!line.push(c));
    assert(line.push('\n') && !line.overflow()); assert(decodeUsbRequest(line.line(),request,error));line.reset();
    for (size_t i=0;i<=UsbHeaderLimit;++i) assert(!line.push('x'));
    assert(line.overflow() && line.line().empty());assert(line.push('\n'));line.reset();
    for(char c:std::string("@USC ")+ota)line.push(c);
    assert(line.push('\n') && decodeUsbRequest(line.line(),request,error));
    assert(!decodeUsbRequest(std::string(UsbHeaderLimit+1,'x'),request,error));
    std::cout << "Bounded USB framing, schema, binary limits and recovery passed\n";
}
