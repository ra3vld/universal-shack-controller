// SPDX-License-Identifier: GPL-3.0-or-later
#include "modbus.hpp"
#include "setup_network.hpp"
#include "modbus_bus.hpp"
#include "modbus_serial.hpp"
#include "esp_timer.h"
#include "driver/gpio.h"
namespace usc::idf {
struct ModbusLinks::Link final:forkrot::HudTransport {
 std::string id,target;bool master=true,locked=false;
 Rotator *rotor=nullptr;
 forkrot::Hud *hud=nullptr;
 std::unique_ptr<forkrot::Hud> controllerHud;
 std::unique_ptr<forkrot::mb::Bus> bus;
 forkrot::mb::SerialPort port;
 int aux=-1;bool readyHigh=true;
 bool ready()const{return aux<0||bool(gpio_get_level(gpio_num_t(aux)))==readyHigh;}
 std::vector<std::pair<unsigned,forkrot::Hud *>> receivers;
 bool start(Rotator &r,forkrot::Hud *h,JsonVariantConst p,uint64_t boot,std::string &error) {
  aux=p["aux"]|-1;readyHigh=p["readyHigh"]|true;if(aux>=0)gpio_set_direction(gpio_num_t(aux),GPIO_MODE_INPUT);
  id=p["id"]|"";target=p["device"]|"";master=std::string_view(p["role"]|"hud")!="controller";rotor=&r;
  forkrot::ModbusConfig cfg;cfg.bus=1;cfg.address=p["address"]|1u;cfg.node=p["node"]|201u;cfg.first=p["first"]|201u;cfg.count=p["count"]|1u;
  cfg.uart1={p["baud"]|115200u,uint8_t(p["parity"]|1u),uint8_t(p["stopBits"]|1u)};
  if(const auto why=cfg.validate()){error=why;return false;}
  if(master)hud=h;
  else {controllerHud=std::make_unique<forkrot::Hud>(r.core(),r.protocol());controllerHud->config.role=forkrot::DeviceRole::Controller;controllerHud->begin(hudLocalNode(),boot);controllerHud->setTransport(this);hud=controllerHud.get();}
  if(!hud){error="modbus_hud";return false;}
  bus=std::make_unique<forkrot::mb::Bus>(r.core(),*hud);
  if(!bus->begin(cfg,master,uint32_t(boot),uint32_t(esp_timer_get_time()))||!port.begin(p["uart"]|1u,p["rx"]|-1,p["tx"]|-1,p["de"]|-1,cfg.uart1)) {error="modbus_uart";return false;}
  return true;
 }
 bool sendHud(const forkrot::HudEndpoint &endpoint,const uint8_t *data,size_t count) override {
  return bus&&endpoint.uart&&bus->enqueue(endpoint.address,data,count,esp_timer_get_time()/1000);
 }
};
ModbusLinks::ModbusLinks()=default;
ModbusLinks::~ModbusLinks()=default;
void ModbusLinks::clear(){links_.clear();}
bool ModbusLinks::attach(std::string_view id,Rotator &rotor,forkrot::Hud *hud,JsonVariantConst peer,unsigned address,uint64_t boot,std::string &error) {
 Link *link=nullptr;
 for(auto &l:links_)if(l->id==id)link=l.get();
 if(!link){auto next=std::make_unique<Link>();if(!next->start(rotor,hud,peer,boot,error))return false;link=next.get();links_.push_back(std::move(next));}
 if(hud)link->receivers.push_back({address,hud});
 return true;
}
bool ModbusLinks::send(std::string_view id,unsigned address,const uint8_t *data,size_t size,Millis now) {
 for(auto &link:links_)if(link->id==id)return link->bus->enqueue(address,data,size,now);
 return false;
}
void ModbusLinks::tick(Runtime &runtime,Millis now,bool enabled) {
 const auto micros=uint32_t(esp_timer_get_time());
 for(auto &link:links_) {
  auto &core=link->rotor->core();const bool previousLock=core.configurationLocked;core.configurationLocked=previousLock||!enabled;
  if(!enabled&&!link->locked){link->bus->cancel();core.stopNow(-1,now);}link->locked=!enabled;
  auto emit=[&](const forkrot::mb::Frame &frame){return link->ready()&&link->port.send(frame);};
  auto deliver=[&](uint8_t address,const uint8_t *data,size_t size,uint32_t at){
   if(link->controllerHud)link->controllerHud->receive({address,0,true,false},data,size,at);
   else for(const auto &[node,hud]:link->receivers)if(node==address)hud->receive({address,0,true,false},data,size,at);
  };
  forkrot::mb::Frame frame;
  for(unsigned n=0;n<4&&link->port.read(frame);++n)link->bus->receive(frame,micros,now,emit,deliver);
  if(link->controllerHud)link->controllerHud->service(now);
  link->bus->service(micros,now,link->port.idle()&&link->ready(),emit);
  core.configurationLocked=previousLock;
  (void)runtime;
 }
}
}
