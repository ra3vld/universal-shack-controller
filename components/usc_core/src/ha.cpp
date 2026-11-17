// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/ha.hpp"
#include <algorithm>
#include <charconv>
#include <cstdlib>
namespace usc {
static std::string json(const JsonDocument &d){std::string out;serializeJson(d,out);return out;}

void HomeAssistant::configure(const Configuration &c,std::string node,Publish publish) {
 node_=std::move(node);base_="usc/"+node_+"/ha/";publish_=std::move(publish);
 enabled_=c.network["haDiscovery"]|true;catalog_.clear();next_=0;built_=connected_=false;
}
void HomeAssistant::build(Runtime &runtime,Millis now) {
 const auto previous=known_;catalog_.clear();known_.clear();built_=true;
 for(const auto &s:enabled_?runtime.snapshots(now):std::vector<Snapshot>{}) {
  const auto id="usc_"+node_+"_"+s.id,root=base_+s.id;
  auto add=[&](std::string component,std::string key,std::string label,std::string property,std::string operation="",std::string payload="",std::vector<std::string> options={}) {
   JsonDocument d;d["name"]=label;d["unique_id"]=id+"_"+key;d["object_id"]=id+"_"+key;
   auto device=d["device"];device["identifiers"].add(id);device["name"]=s.label;device["manufacturer"]="USC";device["model"]=s.simulated?"Simulated "+std::string(name(s.kind)):name(s.kind);
   d["origin"]["name"]="Universal Shack Controller";
   d["availability_mode"]="all";
   auto online=d["availability"].add<JsonObject>();online["topic"]="usc/"+node_+"/availability";
   auto available=d["availability"].add<JsonObject>();available["topic"]=root+"/state";available["value_template"]="{{ 'online' if value_json.connected else 'offline' }}";
   if(!property.empty()){d["state_topic"]=root+"/state";d["value_template"]="{{ value_json."+property+" }}";}
   if(!operation.empty()){d["command_topic"]=root+"/set/"+operation;d["retain"]=false;}
   if(!payload.empty())d["payload_press"]=payload;
   for(const auto &v:options)d["options"].add(v);
   if(component=="number") {
    d["mode"]="box";d["step"]=key.starts_with("speed")?1:.1;
    d["min"]=key=="az_target"?s.minimumAz:key=="el_target"?s.minimumEl:1;
    d["max"]=key=="az_target"?s.maximumAz:key=="el_target"?s.maximumEl:100;
   }
   if(key=="az"||key=="el"||key.ends_with("_target"))d["unit_of_measurement"]="°";
   if(key=="forward"||key=="reflected"){d["device_class"]="power";d["unit_of_measurement"]="W";d["state_class"]="measurement";}
   if(key=="busy"){d["value_template"]="{{ 'ON' if value_json.busy else 'OFF' }}";d["payload_on"]="ON";d["payload_off"]="OFF";}
   if(key=="fault")d["entity_category"]="diagnostic";
   const auto topic="homeassistant/"+component+"/usc_"+node_+"/"+s.id+"_"+key+"/config";
   catalog_.push_back({topic,json(d)});known_.insert(topic);
  };
  add("sensor","fault","Fault","fault");add("binary_sensor","busy","Moving / busy","busy");if(s.kind!=Kind::Tuner)add("button","stop","STOP","","stop","STOP");
  if(s.kind==Kind::Rotator) {
   add("sensor","az","Azimuth","az");add("number","az_target","Azimuth target","targetAz","az");
   if(s.capabilities.el){add("sensor","el","Elevation","el");add("number","el_target","Elevation target","targetEl","el");}
   add("select","mode","Mode","mode","mode","",{"manual","auto","auto_1h"});
   if(s.capabilities.variableSpeed){add("number","speedAz","AZ speed","speedAz","speedAz");if(s.capabilities.el)add("number","speedEl","EL speed","speedEl","speedEl");}
   add("button","confirm","Confirm target","","confirm","CONFIRM");for(unsigned i=0;i<4;++i)add("button","preset"+std::to_string(i+1),"Preset "+std::to_string(i+1),"","preset",std::to_string(i));
  } else if(s.kind==Kind::Tuner) {
   for(const auto &key:{"forward","reflected","swr"})add("sensor",key,key,key);
   add("select","mode","Mode","mode","mode","",{"manual","auto","controlled"});
   add("select","antenna","Antenna","antennaName","antenna","",{"ANT 1","ANT 2"});
   add("button","memory_tune","Memory tune","","memory_tune","TUNE");add("button","full_tune","Full tune","","full_tune","TUNE");
   add("button","bypass","Toggle bypass","","bypass","TOGGLE");
  } else {
   for(unsigned input=0;input<s.capabilities.inputs;++input) {
    std::vector<std::string> options{"GND"};for(unsigned i=0;i<s.capabilities.ports;++i)options.push_back("ANT "+std::to_string(i+1));
    add("select","route"+std::to_string(input),"Input "+std::to_string(input+1),"route"+std::to_string(input),"route"+std::to_string(input),"",options);
   }
  }
 }
 std::vector<Announcement> removed;for(const auto &topic:previous)if(!known_.contains(topic))removed.push_back({topic,""});
 catalog_.insert(catalog_.begin(),removed.begin(),removed.end());
}
void HomeAssistant::tick(Runtime &runtime,Millis now,bool connected) {
 if(!publish_)return;
 if(!connected){connected_=false;return;}
 if(!connected_){connected_=true;next_=0;built_=false;}
 if(!built_)build(runtime,now);
 if(next_<catalog_.size()&&elapsed(now,announced_,10)) {
  const auto &a=catalog_[next_];if(publish_(a.topic,a.payload,true))++next_;announced_=now;
 }
 if(!enabled_||!elapsed(now,stateAt_,1000))return;
 stateAt_=now;
 for(const auto &s:runtime.snapshots(now)) {
  JsonDocument d;encodeSnapshot(d.to<JsonObject>(),s);d["antennaName"]="ANT "+std::to_string(s.antenna+1);
  for(unsigned i=0;i<s.routes.size();++i)d["route"+std::to_string(i)]=s.routes[i]<0?"GND":"ANT "+std::to_string(s.routes[i]+1);
  publish_(base_+s.id+"/state",json(d),true);
 }
}
bool HomeAssistant::receive(std::string_view topic,std::string_view payload,bool retained,Millis received,Runtime &runtime,Millis now,bool enabled) {
 if(!publish_)return false;
 if(topic=="homeassistant/status"){if(payload=="online"){built_=false;next_=0;}return true;}
 if(topic.starts_with("homeassistant/")) {
  const auto own="/usc_"+node_+"/";
  if(topic.find(own)==topic.npos)return false;
  if(!enabled_){if(!payload.empty())publish_(topic,"",true);return true;}
  if(!built_)build(runtime,now);
  if(!payload.empty()&&!known_.contains(std::string(topic)))publish_(topic,"",true);
  return true;
 }
 if(!topic.starts_with(base_))return false;
 if(retained||uint32_t(now-received)>1000)return true;
 auto suffix=topic.substr(base_.size());const auto split=suffix.find("/set/");if(split==suffix.npos)return true;
 const auto id=suffix.substr(0,split),op=suffix.substr(split+5);auto *device=runtime.find(id);if(!device)return true;
 const auto state=device->snapshot(now);if(op!="stop"&&(!enabled||!state.connected||state.ageMs>1000))return true;
 Command c;c.device=id;c.epoch=state.epoch;c.request="ha-"+std::to_string(++serial_);c.owner="homeassistant";c.expires=now+500;c.external=true;
 std::string value(payload);char *end=nullptr;const double number=std::strtod(value.c_str(),&end);const bool numeric=!value.empty()&&end==value.c_str()+value.size()&&std::isfinite(number);
 if(op=="az"||op=="el"){
  if(!numeric)return true;
  c.op=Op::Target;c.a=op=="az"?number:(std::isfinite(state.targetAz)?state.targetAz:state.az);
  c.b=op=="el"?number:(std::isfinite(state.targetEl)?state.targetEl:state.el);
 } else if(op=="speedAz"||op=="speedEl"){if(!numeric||number<1||number>100)return true;c.op=Op::Speed;c.index=op=="speedEl";c.a=number;}
 else if(op=="mode"){c.op=Op::Mode;if(value=="manual")c.index=0;else if(value=="auto")c.index=1;else if(value==(state.kind==Kind::Tuner?"controlled":"auto_1h"))c.index=2;else return true;}
 else if(op=="antenna"){c.op=Op::Antenna;if(value=="ANT 1")c.index=0;else if(value=="ANT 2")c.index=1;else return true;}
 else if(op.starts_with("route")) {
  unsigned input=0;const auto result=std::from_chars(op.data()+5,op.data()+op.size(),input);if(result.ec!=std::errc{}||result.ptr!=op.data()+op.size()||input>=state.capabilities.inputs)return true;c.input=input;
  if(value=="GND")c.op=Op::Disconnect;else if(value.starts_with("ANT ")){const auto r=std::from_chars(value.data()+4,value.data()+value.size(),input);if(r.ec!=std::errc{}||r.ptr!=value.data()+value.size()||!input||input>state.capabilities.ports)return true;c.op=Op::Route;c.index=input-1;}else return true;
 } else if(op=="preset"){if(!numeric||number<0||number>3||number!=std::floor(number))return true;c.op=Op::Preset;c.index=number;}
 else if(!parseOp(op,c.op)||c.op==Op::Jog||c.op==Op::Release||c.op==Op::Target||c.op==Op::Speed||c.op==Op::SavePreset)return true;
 const auto reply=runtime.submit(c,now);JsonDocument d;d["result"]=name(reply.result);d["detail"]=reply.detail;publish_(base_+std::string(id)+"/result",json(d),false);return true;
}
}
