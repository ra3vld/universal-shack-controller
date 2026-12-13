// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/setup.hpp"
#include "usc/inputs.hpp"
#include <algorithm>
namespace usc {
namespace {
unsigned users(JsonVariantConst v, const Channel &c) {
    unsigned n = 0;
    if (v.is<JsonObjectConst>()) {
        n = c.device == (v["device"] | "") && c.channel == (v["channel"] | 999u);
        for (auto p : v.as<JsonObjectConst>()) n += users(p.value(), c);
    } else for (auto x : v.as<JsonArrayConst>()) n += users(x, c);
    return n;
}
void renumber(JsonVariant v, const Channel &c) {
    if (v.is<JsonObject>()) {
        if (c.device == (v["device"] | "") && (v["channel"] | 0u) > c.channel)
            v["channel"] = v["channel"].as<unsigned>() - 1;
        for (auto p : v.as<JsonObject>()) renumber(p.value(), c);
    } else for (auto x : v.as<JsonArray>()) renumber(x, c);
}
JsonObject ioById(Configuration &c, std::string_view id) {
    for (auto io : c.hardware["io"].as<JsonArray>())
        if (id == (io["id"] | "")) return io.as<JsonObject>();
    return {};
}
std::string freshId(const Configuration &c, const char *prefix) {
    for (unsigned n = 1;; ++n) {
        std::string id = prefix + std::to_string(n); bool found = false;
        for (auto list : {c.hardware["io"].as<JsonArrayConst>(), c.controls.as<JsonArrayConst>()})
            for (auto x : list) if (id == (x["id"] | "")) found = true;
        if (!found) return id;
    }
}
}
unsigned digitalUsers(const Configuration &c, const Channel &ch) {
    return users(c.devices, ch) + users(c.controls, ch) + users(c.setup, ch);
}
std::vector<DigitalChoice> digitalChoices(const Configuration &c, bool input,
                                         const Channel &current, const BoardProfile &board) {
    std::vector<DigitalChoice> out;
    for (auto io : c.hardware["io"].as<JsonArrayConst>()) {
        const std::string driver = io["driver"] | "", id = io["id"] | "";
        if (driver != "gpio" && driver != "pcf8575" &&
            (input || (driver != "pca9685" && driver != "74hc595"))) continue;
        const unsigned count = driver == "gpio" ? io["pins"].size() : (io["channels"] | 16u);
        for (unsigned ch = 0; ch < count; ++ch) {
            Channel binding{id, ch, current.inverted};
            const bool selected = current.device == id && current.channel == ch;
            std::string label = driver == "gpio" ? "GPIO " + std::to_string(io["pins"][ch].as<int>())
                                                 : id + " / CH " + std::to_string(ch);
            out.push_back({binding, label, digitalUsers(c, binding) > unsigned(selected)});
        }
    }
    for (int pin : freePins(board, c, PinRole::Digital))
        out.push_back({{"@gpio", unsigned(pin), current.inverted}, "GPIO " + std::to_string(pin), false});
    return out;
}
std::string addButtonExpander(Configuration &c, std::string &error) {
    std::string bus;
    for (auto b : c.hardware["buses"].as<JsonArrayConst>())
        if ((b["port"] | 99u) == 0 && (b["sda"] | -1) == 7 && (b["scl"] | -1) == 8)
            bus = b["id"].as<std::string>();
    if (bus.empty()) {
        bus = "panel_i2c";
        for (auto b : c.hardware["buses"].as<JsonArrayConst>())
            if (bus == (b["id"] | "") || (b["port"] | 99u) == 0) { error = "bus_identity"; return {}; }
    }
    unsigned address = 0x20;
    for (; address <= 0x27; ++address) {
        bool used = false;
        for (auto io : c.hardware["io"].as<JsonArrayConst>())
            if (bus == (io["bus"] | "") && address == (io["address"] | 0u)) used = true;
        if (!used) break;
    }
    if (address > 0x27) { error = "pcf_address"; return {}; }
    bool exists = false;
    for (auto b : c.hardware["buses"].as<JsonArrayConst>()) if (bus == (b["id"] | "")) exists = true;
    if (!exists) { auto b = c.hardware["buses"].add<JsonObject>(); b["id"]=bus; b["port"]=0; b["sda"]=7; b["scl"]=8; }
    const auto id = freshId(c, "pcf"); auto io = c.hardware["io"].add<JsonObject>();
    io["id"]=id; io["driver"]="pcf8575"; io["bus"]=bus; io["address"]=address; io["channels"]=16;
    for (unsigned ch=0; ch<16; ++ch) { io["outputs"].add(false); io["safe"].add(true); }
    return id;
}
void releaseDigital(Configuration &c, const Channel &old) {
    if (old.device.empty() || digitalUsers(c, old)) return;
    auto io = ioById(c, old.device); if (io.isNull()) return;
    const std::string driver = io["driver"] | "";
    if (driver == "gpio") {
        for (const char *key : {"pins", "outputs", "safe", "pullups"}) io[key].as<JsonArray>().remove(old.channel);
        renumber(c.devices, old); renumber(c.controls, old); renumber(c.setup, old);
        if (io["pins"].size() == 0) {
            auto list = c.hardware["io"].as<JsonArray>();
            for (unsigned i=0; i<list.size(); ++i) if (old.device == (list[i]["id"] | "")) { list.remove(i); break; }
        }
    } else if (driver == "pcf8575") { io["outputs"][old.channel]=false; io["safe"][old.channel]=true; }
}
bool assignDigital(Configuration &c, JsonVariant binding, Channel selected, bool input,
                   bool asserted, const BoardProfile &board, std::string &error) {
    const Channel old = decodeChannel(binding);
    const auto choices = digitalChoices(c, input, old, board);
    auto choice = std::find_if(choices.begin(), choices.end(), [&](const auto &v) {
        return v.channel.device == selected.device && v.channel.channel == selected.channel && !v.used;
    });
    if (choice == choices.end()) { error = "channel_in_use_or_unsupported"; return false; }
    if (selected.device == "@gpio") {
        const unsigned pin = selected.channel; selected.device = freshId(c, "digital"); selected.channel = 0;
        auto io = c.hardware["io"].add<JsonObject>(); io["id"]=selected.device; io["driver"]="gpio";
        io["pins"].add(pin); io["outputs"].add(!input); io["pullups"].add(input); io["safe"].add(true);
    }
    auto io = ioById(c, selected.device);
    const std::string driver=io["driver"] | "";
    if (driver == "gpio" || driver == "pcf8575") {
        io["outputs"][selected.channel]=!input;
        if (driver == "gpio") io["pullups"][selected.channel]=input;
    }
    const bool rawSafe=input || (asserted != selected.inverted);
    if (driver == "pca9685") io["safe"][selected.channel]=double(rawSafe);
    else io["safe"][selected.channel]=rawSafe;
    binding["device"]=selected.device; binding["channel"]=selected.channel; binding["inverted"]=selected.inverted;
    if (old.device != selected.device || old.channel != selected.channel) releaseDigital(c, old);
    return true;
}
std::string addControlButton(Configuration &c, std::string_view target, const BoardProfile &board,
                             std::string &error) {
    std::string kind;
    for (auto d : c.devices.as<JsonArrayConst>()) if (target == (d["id"] | "")) kind=d["kind"] | "";
    if (kind.empty()) { error="input_target"; return {}; }
    auto choices=digitalChoices(c,true,{},board);
    auto choice=std::find_if(choices.begin(),choices.end(),[](const auto &v){return !v.used;});
    if(choice==choices.end()){error="no_free_input_channel";return {};}
    JsonObject profile;
    for(auto p:c.controls.as<JsonArray>())
        if(target==(p["target"]|"") && p["joystick"].isNull() && p["encoder"].isNull() && p["buttons"].size()<24) {profile=p.as<JsonObject>();break;}
    if(profile.isNull()) {
        if(c.controls.size()>=16){error="controls_schema";return {};}
        const auto id=freshId(c,"input");profile=c.controls.add<JsonObject>();profile["id"]=id;profile["target"]=target;profile["kind"]="local";
    }
    auto b=profile["buttons"].add<JsonObject>(); b["action"]=kind=="rotator"?"stop":kind=="matrix"?"disconnect":"memory_tune";
    auto binding=b["channel"].to<JsonVariant>(); auto selected=choice->channel; selected.inverted=true;
    if(!assignDigital(c,binding,selected,true,false,board,error))return {};
    return profile["id"].as<std::string>();
}
JsonVariant digitalBinding(Configuration &c, JsonVariantConst locator) {
    const std::string profile=locator["profile"]|"", id=locator["device"]|"", signal=locator["signal"]|"";
    const unsigned index=locator["index"]|0u;
    if(!profile.empty()) for(auto p:c.controls.as<JsonArray>()) if(profile==(p["id"]|"") && index<p["buttons"].size())
        return p["buttons"][index]["channel"].as<JsonVariant>();
    if(signal=="ptt" || signal=="inhibit") for(auto d:c.devices.as<JsonArray>())
        if(id==(d["id"]|"") && index<d[signal].size()) return d[signal][index].as<JsonVariant>();
    return {};
}
std::string moveControlButton(Configuration &c,std::string_view id,unsigned index,std::string_view target,std::string &error) {
    JsonObject from;
    for(auto p:c.controls.as<JsonArray>())if(id==(p["id"]|""))from=p.as<JsonObject>();
    auto actions=buttonActions(c,target);
    if(from.isNull() || index>=from["buttons"].size() || actions.empty()){error="control_target";return {};}
    if(target==(from["target"]|""))return std::string(id);
    JsonDocument copy;copy.set(from["buttons"][index]);JsonObject to;
    for(auto p:c.controls.as<JsonArray>())if(target==(p["target"]|"") && p["joystick"].isNull() && p["encoder"].isNull() && p["buttons"].size()<24)to=p.as<JsonObject>();
    if(to.isNull()) {
        if(c.controls.size()>=16){error="controls_schema";return {};}
        const auto name=freshId(c,"input");to=c.controls.add<JsonObject>();to["id"]=name;to["target"]=target;to["kind"]="local";
    }
    const std::string action=copy["action"]|"";
    if(std::find(actions.begin(),actions.end(),action)==actions.end())copy["action"]=actions.front();
    copy["index"]=0;copy["input"]=0;to["buttons"].add(copy.as<JsonVariantConst>());
    from["buttons"].as<JsonArray>().remove(index);return to["id"].as<std::string>();
}
HttpResponse Application::digitalRequest(JsonVariantConst d) {
    auto fail=[](int status,const std::string &why){JsonDocument out;out["error"]=why;std::string body;serializeJson(out,body);return HttpResponse{status,body};};
    if(!d["expectedRevision"].is<uint32_t>() || d["expectedRevision"].as<uint32_t>()!=config().revision)return fail(409,"config_conflict");
    Configuration next=config();std::string why;
    if(!d["config"].isNull()) {std::string raw;serializeJson(d["config"],raw);if(!decodeConfig(raw,next,why))return fail(400,why);}
    if(next.revision!=config().revision)return fail(409,"config_conflict");
    const std::string op=d["op"]|"choices";JsonDocument out;
    if(op=="expander") {out["id"]=addButtonExpander(next,why);}
    else if(op=="button") {
        auto id=addControlButton(next,d["target"]|"",jc4880p4Profile(),why);out["profile"]=id;
        for(auto p:next.controls.as<JsonArrayConst>())if(id==(p["id"]|""))out["index"]=p["buttons"].size()-1;
    } else if(op=="signal") {
        const std::string id=d["device"]|"",signal=d["signal"]|"";const bool input=signal=="ptt";
        if(signal!="ptt" && signal!="inhibit")return fail(400,"pin_binding");
        JsonVariant device;for(auto item:next.devices.as<JsonArray>())if(id==(item["id"]|""))device=item;
        if(device.isNull() || std::string_view(device["kind"]|"")!="matrix" || std::string_view(device["driver"]|"")!="local")return fail(400,"matrix_required");
        const bool enabled=d["enabled"]|false;const char *flag=input?"requirePtt":"useInhibit";
        if(enabled && device[signal].size()==0) {
            const unsigned count=device["matrix"]["inputs"]|1u;
            for(unsigned i=0;i<count;++i) {
                auto choices=digitalChoices(next,input,{},jc4880p4Profile());auto available=std::find_if(choices.begin(),choices.end(),[](const auto &v){return !v.used;});
                if(available==choices.end())return fail(400,"no_free_input_channel");
                auto selection=available->channel;selection.inverted=input;
                if(!assignDigital(next,device[signal].add<JsonObject>(),selection,input,!input,jc4880p4Profile(),why))return fail(400,why);
            }
        } else if(!enabled) {
            std::vector<Channel> old;
            const auto channels = device[signal].as<JsonArrayConst>();
            for (auto ch : channels) old.push_back(decodeChannel(ch));
            device[signal].to<JsonArray>();std::sort(old.begin(),old.end(),[](const auto &a,const auto &b){return a.channel>b.channel;});for(const auto &ch:old)releaseDigital(next,ch);
        }
        device["matrix"][flag]=enabled;
    } else if(op=="move") {
        auto id=moveControlButton(next,d["profile"]|"",d["index"]|0u,d["target"]|"",why);out["profile"]=id;
        for(auto p:next.controls.as<JsonArrayConst>())if(id==(p["id"]|""))out["index"]=p["buttons"].size()-1;
    } else if(op=="bind" || op=="remove") {
        auto binding=digitalBinding(next,d);if(binding.isNull())return fail(400,"pin_binding");
        auto old=decodeChannel(binding);
        if(op=="remove") {
            const std::string id=d["profile"]|"";if(id.empty())return fail(400,"control_button");
            for(auto p:next.controls.as<JsonArray>())if(id==(p["id"]|""))p["buttons"].as<JsonArray>().remove(d["index"]|0u);
            releaseDigital(next,old);
        } else assignDigital(next,binding,decodeChannel(d["binding"]),std::string_view(d["signal"]|"")!="inhibit",
                             std::string_view(d["signal"]|"")=="inhibit",jc4880p4Profile(),why);
    } else if(op!="choices")return fail(400,"digital_operation");
    if(!why.empty())return fail(400,why);
    const auto current=decodeChannel(digitalBinding(next,d));
    for(const auto &v:digitalChoices(next,std::string_view(d["signal"]|"")!="inhibit",current,jc4880p4Profile())) {
        auto o=out["choices"].add<JsonObject>();o["device"]=v.channel.device;o["channel"]=v.channel.channel;o["label"]=v.label;o["used"]=v.used;
    }
    for(const auto &action:buttonActions(next,d["target"]|"")) {
        auto a=out["actions"].add<JsonObject>();a["action"]=action;a["values"]=buttonValues(next,d["target"]|"",action);a["inputs"]=buttonValues(next,d["target"]|"",action,true);
    }
    deserializeJson(out["config"],encodeConfig(next,false));std::string body;serializeJson(out,body);return {200,body};
}
} // namespace usc
