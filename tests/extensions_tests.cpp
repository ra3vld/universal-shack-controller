// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/application.hpp"
#include "usc/inputs.hpp"
#include "usc/setup.hpp"
#include "usc/pinout.hpp"
#include "usc/ha.hpp"
#include "usc/firmware.hpp"
#include "usc/remote.hpp"
#include "usc/matrix.hpp"
#include <cassert>
#include <map>
#include <iostream>
using namespace usc;
struct Memory final:ConfigStorage {
 std::map<std::string,std::string> files;
 bool read(std::string_view k,std::string &v)override{auto i=files.find(std::string(k));if(i==files.end())return false;v=i->second;return true;}
 bool write(std::string_view k,std::string_view v)override{files[std::string(k)]=v;return true;}
 bool remove(std::string_view k)override{files.erase(std::string(k));return true;}
};
static void zoom() {
 Page p;p.viewportCols=8;p.viewportRows=4;p.cols=12;p.rows=8;
 p.widgets={{"a","rotator.full","r",0,0,3,3},{"b","tuner.full","t",3,0,2,2},{"c","value","t",3,2,1,1}};
 Viewport v;v.set(p,800,480);const auto a=v.transform(p.widgets[0]),b=v.transform(p.widgets[1]),c=v.transform(p.widgets[2]);
 assert(std::abs(a.content.x+a.content.w-b.content.x)<.001);
 assert(std::abs(b.content.y+b.content.h-c.content.y)<.001);
 const auto local=Point{100,70};auto screen=b.toScreen(local);auto inverse=b.toLocal(screen);
 assert(std::abs(inverse.x-local.x)<.001&&std::abs(inverse.y-local.y)<.001);
 assert(v.hit(screen)->id=="b");v.scroll(10000,10000);assert(v.offset().x>=0&&v.offset().y>=0);
}
static void pins() {
 auto p=chipPinout("pcf8575");assert(p.pins.size()==24&&p.pins[3].channel==0&&p.pins[12].channel==8&&p.pins[19].channel==15&&p.pins[23].label=="VCC");
 p=chipPinout("pca9685");assert(p.pins.size()==28&&p.pins[5].channel==0&&p.pins[14].channel==8&&p.pins[21].channel==15);
 p=chipPinout("74hc595",2);assert(p.pins[14].channel==16&&p.pins[6].channel==23&&p.pins[8].channel==-1);
}
static void display() {
 auto c=demoConfiguration();c.hardware["io"].clear();auto adc=c.hardware["io"].add<JsonObject>();adc["id"]="light";adc["driver"]="adc";adc["pins"].add(49);
 ldg::BrightnessSettings settings;settings.automatic=true;settings.manual=70;settings.minimum=15;settings.maximum=90;
 JsonDocument d;ldg::writeBrightnessJson(d,settings);c.setup["backlight"].set(d);c.setup["backlight"]["sensor"]["device"]="light";c.setup["backlight"]["sensor"]["channel"]=0;
 assert(validateDisplay(c).empty());DisplayControl control;double raw=3500./4095;
 auto read=[&](const Channel &ch,double &v){assert(ch.device=="light");v=raw;return true;};
 for(unsigned t=0;t<10000;t+=100)control.tick(c,read,t);assert(control.percent()==15);
 raw=300./4095;for(unsigned t=10000;t<20000;t+=100)control.tick(c,read,t);assert(control.percent()==90);
 control.tick(c,[](const Channel &,double &){return false;},20100);assert(control.percent()==70);
 c.setup["backlight"]["bright_adc"]=3500;assert(validateDisplay(c)=="backlight_settings");
 Memory storage;SimulationFactory factory;storage.files["good"]=encodeConfig(demoConfiguration());Application app(storage,factory,1);std::string error;assert(app.begin(0,error));
 auto response=app.request("POST","/api/v1/brightness","{\"brightness\":42}",100);assert(response.status==200);app.tick(100);assert(app.brightness()==42);
 assert(app.request("POST","/api/v1/brightness","{\"brightness\":0}",200).status==400);
 SimulationFactory rebootFactory;Application reboot(storage,rebootFactory,2);assert(reboot.begin(0,error));reboot.tick(0);assert(reboot.brightness()==42);
}
static void encoderAndCalibration() {
 const JoystickCalibration calibrated{.15,.63,.91};assert(calibrated.valid());
 assert(calibrated.normalize(.63)==0&&calibrated.normalize(.15)==-1&&calibrated.normalize(.91)==1);
 assert((!JoystickCalibration{.1,.11,.2}.valid()));Quadrature q;assert(q.sample(0,0)==0);assert(q.sample(0,1)==0);assert(q.sample(1,1)==0);assert(q.sample(1,0)==0);assert(q.sample(0,0)==1);
 // Contact bounce and invalid two-bit jumps cannot invent a full detent.
 assert(q.sample(0,1)==0);assert(q.sample(0,0)==0);assert(q.sample(1,1)==0);assert(q.sample(0,0)==0);
 auto proposal=proposeInputs(demoConfiguration(),"rotor",false,false,true,jc4880p4Profile(),{},true);assert(proposal.error.empty());assert(validateBoardConfiguration(proposal.config,jc4880p4Profile()).empty());
 Memory storage;SimulationFactory factory;storage.files["good"]=encodeConfig(proposal.config);Application app(storage,factory,3);std::string error;assert(app.begin(0,error));
 InputManager inputs;inputs.configure(proposal.config.controls);bool a=false,b=false,pressed=false;
 auto read=[&](const Channel &ch,double &v){v=ch.channel==0?a:ch.channel==1?b:pressed;return true;};
 auto &runtime=app.runtime();app.tick(0);inputs.tick(runtime,read,1);app.tick(50);inputs.tick(runtime,read,50);app.tick(100);inputs.tick(runtime,read,100);
 const auto before=runtime.find("rotor")->snapshot(100);b=true;inputs.tick(runtime,read,110);a=true;inputs.tick(runtime,read,120);b=false;inputs.tick(runtime,read,130);a=false;inputs.tick(runtime,read,140);
 const auto after=runtime.find("rotor")->snapshot(140);assert(std::isfinite(after.targetAz)&&after.targetAz>before.az);
 pressed=true;inputs.tick(runtime,read,160);inputs.tick(runtime,read,210);JsonDocument status;inputs.state(status.to<JsonArray>());assert(status[0]["encoderAxis"]==1);
}
static void bypass() {
 SimulatedTuner tuner("t","T",1);Command c;c.device="t";c.request="bypass";c.op=Op::Mode;c.index=2;tuner.command(c,0);
 c.op=Op::Bypass;tuner.command(c,1);assert(tuner.snapshot(1).mode=="bypass");tuner.command(c,2);assert(tuner.snapshot(2).mode=="controlled");
 tuner.command(c,3);c.op=Op::TuneMemory;tuner.command(c,4);assert(tuner.snapshot(4).mode=="controlled");
}
static void homeAssistant() {
 Memory storage;SimulationFactory factory;auto config=demoConfiguration();storage.files["good"]=encodeConfig(config);Application app(storage,factory,8);std::string error;assert(app.begin(0,error));app.tick(100);
 struct Published {std::string topic,payload;bool retained;};std::vector<Published> messages;
 HomeAssistant ha;ha.configure(config,"panel",[&](std::string_view topic,std::string_view payload,bool retained){messages.push_back({std::string(topic),std::string(payload),retained});return true;});
 for(unsigned now=100;now<1200;now+=20){app.tick(now);ha.tick(app.runtime(),now,true);}
 assert(messages.size()>25);
 bool position=false,preset=false,availability=false;
 for(const auto &message:messages)if(message.topic.ends_with("/config")) {
  JsonDocument d;assert(!deserializeJson(d,message.payload));assert(d["unique_id"].is<const char *>());assert(d["device"]["identifiers"].size()==1);
  assert(std::string_view(d["availability"][1]["value_template"]|"").find("connected")!=std::string_view::npos);availability=true;
  if(message.topic.ends_with("rotor_az/config")){assert(d["state_topic"]=="usc/panel/ha/rotor/state");assert(d["value_template"]=="{{ value_json.az }}");position=true;}
  if(message.topic.ends_with("rotor_preset1/config")){assert(d["payload_press"]=="0");assert(d["command_topic"]=="usc/panel/ha/rotor/set/preset");preset=true;}
 }
 assert(position&&preset&&availability);
 auto &runtime=app.runtime();app.tick(1300);
 assert(ha.receive("usc/panel/ha/rotor/set/az","90",true,1300,runtime,1300));assert(!runtime.find("rotor")->snapshot(1300).pendingAz);
 ha.receive("usc/panel/ha/rotor/set/az","90",false,100,runtime,1300);assert(!runtime.find("rotor")->snapshot(1300).pendingAz);
 ha.receive("usc/panel/ha/rotor/set/az","90",false,1300,runtime,1300);assert(runtime.find("rotor")->snapshot(1300).pendingAz);
 ha.receive("usc/panel/ha/rotor/set/stop","STOP",false,1300,runtime,1301,false);assert(!runtime.find("rotor")->snapshot(1301).busy);
 ha.receive("homeassistant/sensor/usc_panel/removed/config","{}",true,1300,runtime,1301);assert(messages.back().payload.empty()&&messages.back().retained);
 config.network["reportHost"]="192.168.3.10";config.network["reportDevice"]="rotor";assert(validateConfiguration(config).empty());
 config.network["reportIntervalMs"]=1;assert(validateConfiguration(config)=="report_settings");
 assert(runtime.find("rotor")->protocolRotator()->protocol().positionReport(37.5)=="G5500@375");
 auto publish=[&](std::string_view topic,std::string_view payload,bool retained){messages.push_back({std::string(topic),std::string(payload),retained});return true;};
 runtime.clear(1400);runtime.add(std::make_unique<Rotator>("rotor","Rotor",1,true));ha.configure(config,"panel",publish);messages.clear();
 for(unsigned now=1400;now<3000;now+=20){runtime.tick(now);ha.tick(runtime,now,true);}
 bool removed=false;for(const auto &m:messages){if(m.topic.ends_with("tuner_bypass/config")&&m.payload.empty()&&m.retained)removed=true;assert(!m.topic.ends_with("tuner_stop/config"));}assert(removed);
 config.network["haDiscovery"]=false;ha.configure(config,"panel",publish);messages.clear();
 for(unsigned now=3000;now<4500;now+=20)ha.tick(runtime,now,true);
 assert(!messages.empty());for(const auto &m:messages)assert(m.payload.empty()&&m.retained);
}
static void firmwareProtocol() {
 assert(validRepository("owner/project"));assert(!validRepository("../project"));assert(!validRepository("https://github.com/owner/repo"));
 assert(validFirmwareUrl("https://example.org/file.bin"));assert(validFirmwareUrl("http://192.168.3.1/update.bin"));assert(!validFirmwareUrl("file:///tmp/image"));assert(!validFirmwareUrl("https://user:password@host/image"));assert(!validFirmwareUrl("http://host/image\n"));
 OtaInvitation invitation;assert(parseOtaInvitation("0 45678 4096 0123456789abcdef0123456789abcdef\n",invitation));assert(invitation.port==45678&&invitation.size==4096);
 for(const auto &bad:{"100 45678 4096 0123456789abcdef0123456789abcdef", "0 0 4096 0123456789abcdef0123456789abcdef", "0 1234 1 0123456789abcdef0123456789abcdef", "0 1234 4096 0123", "0 99999999999999 4096 0123456789abcdef0123456789abcdef"})assert(!parseOtaInvitation(bad,invitation));
 assert(arduinoOtaProof("example-password",std::string(64,'a'),std::string(64,'b'))=="624b8b89300bb69aa882dfd69aa2bccc12ada13f51c030c99db60ab79848735b");
 assert(!constantTimeEqual("abc","abd")&&!constantTimeEqual("abc","ab")&&constantTimeEqual("abc","abc"));
 Memory storage;SimulationFactory factory;storage.files["good"]=encodeConfig(demoConfiguration());Application app(storage,factory,20);std::string error;assert(app.begin(0,error));const auto epoch=app.runtime().find("rotor")->snapshot(0).epoch;
 JsonDocument settings;settings["expectedRevision"]=app.config().revision;settings["repository"]="";settings["asset"]="universal_shack_controller-jc4880p4.bin";std::string body;serializeJson(settings,body);
 JsonDocument response;assert(!deserializeJson(response,app.request("GET","/api/v1/display","",100).body));assert(response["state"]["brightness"].is<unsigned>());assert(response["state"]["automatic"].is<bool>());
 app.tick(100);assert(!deserializeJson(response,app.request("GET","/api/v1/state","",100).body));assert(response["display"]["brightness"].is<unsigned>());
 assert(app.request("POST","/api/v1/firmware-settings",body,100).status==200);assert(app.runtime().find("rotor")->snapshot(100).epoch==epoch);
}
static void remoteBypass() {
 JsonDocument sent;LegacyLdg tuner("ldg","LDG",1,"peer",[&](std::string_view,std::string_view bytes){deserializeJson(sent,bytes);return true;});
 JsonDocument state;state["source"]="local";state["mode"]=MODE_CONTROLLED;state["tuner_mode"]=MODE_BYPASS;state["tuning_mode"]="controller";state["meter_age_ms"]=0;state["connected"]=true;
 assert(tuner.ingest(state.as<JsonVariantConst>(),100));assert(tuner.snapshot(100).mode=="bypass");Command c;c.op=Op::Bypass;c.expires=1000;tuner.command(c,100);assert(sent["operation"]=="controlled");
 state["tuning_mode"]="native";state["mode"]=MODE_BYPASS;assert(tuner.ingest(state.as<JsonVariantConst>(),200));tuner.command(c,200);assert(sent["operation"]=="auto");
}

static void peripheralBindings() {
 auto c=proposeInputs(demoConfiguration(),"rotor",false,true,false,jc4880p4Profile()).config;
 ldg::BrightnessSettings settings;JsonDocument brightness;ldg::writeBrightnessJson(brightness,settings);c.setup["backlight"].set(brightness);
 c.setup["backlight"]["sensor"].set(c.controls[0]["joystick"]["x"]);c.setup["backlight"]["automatic"]=false;
 const std::string bank=c.controls[0]["joystick"]["x"]["device"]|"";
 assert(validateBoardConfiguration(c,jc4880p4Profile()).empty());
 c.setup["backlight"]["automatic"]=true;assert(!validateBoardConfiguration(c,jc4880p4Profile()).empty());c.setup["backlight"]["automatic"]=false;
 c.network["legacyDevice"]="rotor";c.network["reportHost"]="192.168.3.10";c.network["bluetooth"]["mode"]="hc05";
 std::string error;assert(removeDevice(c,"rotor",error));assert(c.controls.size()==0);assert(c.network["reportHost"].isNull());assert(c.network["bluetooth"]["mode"]=="disabled");
 bool retained=false;for(auto io:c.hardware["io"].as<JsonArrayConst>())if(bank==(io["id"]|""))retained=true;assert(retained);
}
static void updateReadiness() {
 struct Relays final:RelayBank {bool inhibit(bool)override{return true;}bool permit(const std::vector<bool>&)override{return true;}bool apply(const std::vector<bool>&)override{return true;}} bank;
 MatrixConfig cfg;cfg.inputs=1;cfg.antennas=2;cfg.outputs=2;cfg.safe={false,false};
 Matrix matrix("m","Matrix",1,cfg,bank);RadioEvidence e;e.pttKnown=e.telemetryKnown=true;
 for(unsigned now=0;now<=300;now+=100){e.pttAt=e.telemetryAt=now;matrix.radio(0,e);matrix.tick(now);}
 assert(matrix.readyForUpdate(300));e.rfKnown=true;e.watts=10;e.rfAt=300;matrix.radio(0,e);assert(!matrix.readyForUpdate(300));
 e.watts=0;matrix.radio(0,e);assert(matrix.readyForUpdate(300));assert(!matrix.readyForUpdate(801));
 SimulatedTuner tuner("t","Tuner",1);tuner.tick(1000);assert(tuner.readyForUpdate(1000));Command command;command.op=Op::TuneMemory;tuner.command(command,1001);assert(!tuner.readyForUpdate(1001));
 Runtime runtime;runtime.add(std::make_unique<Rotator>("r","Rotor",1,true));runtime.tick(100);assert(runtime.readyForUpdate(100));
 command.op=Op::Jog;command.index=0;command.a=1;command.serial=1;command.gesture=1;command.owner="test";command.leaseMs=500;assert(runtime.find("r")->command(command,101).result==Result::Success);assert(!runtime.readyForUpdate(101));runtime.shutdown(102);assert(runtime.readyForUpdate(102));
}
int main(){peripheralBindings();updateReadiness();firmwareProtocol();remoteBypass();homeAssistant();zoom();pins();display();encoderAndCalibration();bypass();std::cout<<"Zoom seams, pin numbering, ADC brightness, API persistence, encoder/calibration and bypass passed\n";}
