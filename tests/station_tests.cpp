// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/application.hpp"
#include "usc/settings.hpp"
#include "usc/drivers.hpp"
#include "usc/setup.hpp"
#include "panel_presentation.hpp"
#include <cassert>
#include <iostream>
#include <map>
using namespace usc;
struct Storage final:ConfigStorage {
    std::map<std::string,std::string> values;
    bool fail=false;
    bool read(std::string_view key,std::string &out) override {auto i=values.find(std::string(key));if(i==values.end())return false;out=i->second;return true;}
    bool write(std::string_view key,std::string_view value) override {if(fail)return false;values[std::string(key)]=value;return true;}
    bool remove(std::string_view key) override {values.erase(std::string(key));return true;}
};
HttpResponse request(Application &app,std::string_view path,JsonDocument &d,Millis now=100) {
    std::string body;serializeJson(d,body);return app.request("POST",path,body,now);
}
void settingsAndPersistence() {
    Storage storage;SimulationFactory factory;auto initial=demoConfiguration();
    storage.values["good"]=encodeConfig(initial);Application app(storage,factory,123);std::string error;
    assert(app.begin(0,error));app.tick(100);
    JsonDocument catalog;assert(!deserializeJson(catalog,app.request("GET","/api/v1/settings-catalog","",100).body));
    assert(catalog["rotor"].size()>60 && catalog["tuner"].size()>15);
    JsonDocument d;d["device"]="rotor";d["expectedRevision"]=app.config().revision;
    d["changes"]["settings.azSpeedPercent"]=48;
    assert(request(app,"/api/v1/device-settings",d).status==200);
    assert((app.config().devices[0]["settings"]["azSpeedPercent"]|0)==48);
    assert(request(app,"/api/v1/device-settings",d).status==409);
    const auto good=encodeConfig(app.config());
    d["expectedRevision"]=app.config().revision;d["changes"]["settings.azSpeedPercent"]=1000;
    assert(request(app,"/api/v1/device-settings",d).status==400);
    assert(encodeConfig(app.config())==good);
    d["changes"]["settings.azSpeedPercent"]=48.5;
    assert(request(app,"/api/v1/device-settings",d).status==400);
    d["changes"].clear();d["changes"]["settings.externalAzMode"]="wrong";
    assert(request(app,"/api/v1/device-settings",d).status==400);
    d["changes"].clear();d["changes"]["settings.azSpeedPercent"]=51;storage.fail=true;
    assert(request(app,"/api/v1/device-settings",d).status==400);storage.fail=false;
    assert(encodeConfig(app.config())==good);
    JsonDocument t;t["device"]="tuner";t["expectedRevision"]=app.config().revision;
    t["changes"]["tuningSettings.swr_threshold"]=1.8;t["changes"]["antennaSettings.bands.5"]=2;
    assert(request(app,"/api/v1/device-settings",t).status==200);
    assert(app.config().devices[1]["antennaSettings"]["bands"].size()==11);
    assert((app.config().devices[1]["tuningSettings"]["auto_fallback"]|true)==false);
    SimulationFactory other;Application reboot(storage,other,456);assert(reboot.begin(200,error));
    assert(reboot.config().devices==app.config().devices);
    auto invalid=app.config();auto widget=invalid.setup["webWidgets"].add<JsonObject>();
    widget["id"]="web";widget["device"]="missing";widget["type"]="rotator.full";
    assert(validateConfiguration(invalid)=="web_widget_identity");
    auto removal=app.config();auto panel=removal.setup["webWidgets"].add<JsonObject>();
    panel["id"]="tuner-web";panel["device"]="tuner";panel["type"]="tuner.full";
    assert(removeDevice(removal,"tuner",error));assert(removal.setup["webWidgets"].size()==0);
    const auto epoch=app.runtime().find("rotor")->snapshot(100).epoch;
    assert(app.saveBrightness(35,app.config().revision,error));
    assert(app.runtime().find("rotor")->snapshot(100).epoch==epoch);
    assert(!app.saveBrightness(0,app.config().revision,error));
    SimulationFactory brightFactory;Application brightReboot(storage,brightFactory,800);
    assert(brightReboot.begin(0,error));assert((brightReboot.config().setup["brightness"]|0)==35);
    JsonDocument native;
    native["epoch"]=std::to_string(epoch);native["expectedRevision"]=app.config().revision;
    native["form"]["azSpeedPercent"]="51";
    assert(request(app,"/api/v1/rotator/rotor/settings",native).status==200);
    assert(app.config().devices[0]["settings"]["azSpeedPercent"].as<double>()==51);
    assert(request(app,"/api/v1/rotator/rotor/settings",native).status==409);
}
void presets() {
    Storage storage;SimulationFactory factory;storage.values["good"]=encodeConfig(demoConfiguration());
    Application app(storage,factory,3);std::string error;assert(app.begin(0,error));app.tick(10);
    JsonDocument command;command["device"]="rotor";command["request"]="save-1";command["owner"]="test";
    command["epoch"]=std::to_string(app.runtime().find("rotor")->snapshot(10).epoch);
    command["expires"]=1000;command["op"]="save_preset";command["index"]=0;command["a"]=45;command["b"]=30;command["label"]="Test preset";
    assert(request(app,"/api/v1/command",command,10).status==200);
    const auto originalSecond=app.runtime().find("rotor")->localRotator()->core().presets[1];
    command["request"]="save-failed";command["index"]=1;command["label"]="Second";
    storage.fail=true;assert(request(app,"/api/v1/command",command,20).status==503);storage.fail=false;
    const auto &restored=app.runtime().find("rotor")->localRotator()->core().presets[1];
    assert(restored.label==originalSecond.label && restored.target.az==originalSecond.target.az && restored.target.el==originalSecond.target.el);
    assert(request(app,"/api/v1/command",command,30).status==503);
    assert(app.runtime().operation("rotor","save-failed").result==Result::Unavailable);
    command["request"]="save-retry";assert(request(app,"/api/v1/command",command,40).status==200);
    SimulationFactory other;Application reboot(storage,other,4);assert(reboot.begin(0,error));
    auto *rotor=reboot.runtime().find("rotor")->localRotator();
    assert(rotor);assert(rotor->core().presets[0].label=="Test preset");
    assert(rotor->core().presets[0].target.az==45 && rotor->core().presets[0].target.el==30);
}
void tunerSimulation() {
    SimulatedTuner tuner("t","T",1);
    tuner.tick(100);const auto first=tuner.snapshot(100);tuner.tick(700);const auto second=tuner.snapshot(700);
    assert(first.forward!=second.forward && second.reflected>0 && second.simulated);
    Command c;c.op=Op::TuneFull;
    assert(tuner.command(c,1000).result==Result::Success);
    tuner.tick(1100);auto tuning=tuner.snapshot(1100);assert(tuning.busy && tuning.forward<20);
    tuner.tick(4000);auto done=tuner.snapshot(4000);assert(!done.busy && done.swr<1.2);
}
struct SensorBus:PeripheralBus {
    bool good=true;uint8_t status=0x20;std::map<unsigned,std::vector<uint8_t>> bytes;
    bool transmit(unsigned,std::span<const uint8_t>) override {return false;}
    bool receive(unsigned,std::span<uint8_t>) override {return false;}
    bool readRegister(unsigned,uint8_t reg,std::span<uint8_t> out) override {
        if(!good)return false;
        if(reg==0x0b){out[0]=status;return true;}
        auto i=bytes.find(reg);if(i==bytes.end()||i->second.size()!=out.size())return false;
        std::copy(i->second.begin(),i->second.end(),out.begin());return true;
    }
};
void sensors() {
    SensorBus bus;double value;
    bus.bytes[0x0c]={0x08,0x00};MagneticAngle as("as",bus,0x36,false);
    assert(as.read(0,value)&&value>.49&&value<.51);
    bus.status=0;assert(!as.read(0,value));bus.status=0x20;bus.bytes[0x0c]={0xf8,0};assert(!as.read(0,value));
    bus.bytes[0x03]={0x80};bus.bytes[0x04]={0};MagneticAngle mt("mt",bus,0x06,true);
    assert(mt.read(0,value)&&value>.49&&value<.51);bus.good=false;assert(!mt.read(0,value));
    assert(!mt.write(0,1));
}
void presentation() {
    forkrot::panel::Presentation first,second;
    forkrot::PanelView a,b;a.sourceId=1;a.feedback=true;a.current=10;b=a;b.sourceId=2;b.current=200;
    assert(first.update(a,0).current.position==10);assert(second.update(b,0).current.position==200);
    first.update(a,4999);second.update(b,4999);a.current=20;b.current=210;
    const auto one=first.update(a,5099),two=second.update(b,5099);
    assert(one.current.position>10 && one.current.position<11);
    assert(two.current.position>200 && two.current.position<201);
    // Repeated constant samples must continue converging while stationary.
    assert(first.update(a,6099).current.position>one.current.position+3);
    a.movingNow=true;a.current=30;assert(first.update(a,6199).current.position==30);
    a.movingNow=false;a.current=31;assert(first.update(a,6299).current.position==31);
}
void settingsContract() {
    auto config=demoConfiguration();
    auto rotor=config.devices[0];rotor["axes"][0]["minimum"]=0;
    rotor["axes"][0]["positive"]["device"]="out";
    rotor["axes"][0]["feedback"]["device"]="adc";
    rotor["axes"][0]["points"][0]["raw"]=0;
    rotor["outputs"][0]["device"]="out";
    for(auto device:config.devices.as<JsonArrayConst>())for(const auto &field:deviceSettingFields(device,true)) {
        const auto rule=deviceSettingRule(device,field.path,true);assert(rule);
        if(field.type=="number")assert(rule->type==SettingType::Number&&rule->minimum==field.minimum&&rule->maximum==field.maximum);
        if(field.type=="bool")assert(rule->type==SettingType::Boolean);
        if(field.type=="text")assert(rule->type==SettingType::Text);
        if(field.type=="select")assert(rule->type==SettingType::Choice&&rule->choices==field.choices);
    }
    assert(!deviceSettingRule(rotor,"axes.00.positive.channel"));
    assert(!deviceSettingRule(rotor,"settings.unknown"));
}
void legacyProtocol() {
    Storage storage;SimulationFactory factory;storage.values["good"]=encodeConfig(demoConfiguration());
    Application app(storage,factory,1);std::string error;assert(app.begin(0,error));app.tick(10);
    JsonDocument d;d["device"]="rotor";d["input"]="C2";d["expires"]=1000;
    auto r=request(app,"/api/v1/legacy",d,10);assert(r.status==200);
    JsonDocument reply;assert(!deserializeJson(reply,r.body));assert(reply["matched"]|false);
    assert(!reply["reply"].as<std::string>().empty());
    app.setupEditing(true);assert(request(app,"/api/v1/legacy",d,10).status==423);app.setupEditing(false);
    assert(request(app,"/api/v1/legacy",d,1000).status==400);
    auto next=app.config();next.network["legacyDevice"]="rotor";next.network["n1mmPort"]=4535;
    assert(validateConfiguration(next)=="legacy_port_conflict");
}
int main() {
    settingsAndPersistence();presets();tunerSimulation();sensors();presentation();settingsContract();legacyProtocol();
    std::cout<<"Settings, persistence, presets, simulation, magnetic feedback and legacy ingress passed\n";
}
