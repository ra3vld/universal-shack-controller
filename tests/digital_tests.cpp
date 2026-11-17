// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/setup.hpp"
#include "usc/drivers.hpp"
#include <cassert>
#include <iostream>
using namespace usc;
static void valid(const Configuration &c) { auto why=validateConfiguration(c);if(why.empty())why=validateBoardConfiguration(c,jc4880p4Profile());if(!why.empty())std::cerr<<why<<'\n';assert(why.empty()); }
static Configuration empty(){auto c=demoConfiguration();c.devices.to<JsonArray>();c.controls.to<JsonArray>();c.hardware.to<JsonObject>();c.layout.pages[0].widgets.clear();return c;}
struct Bus:PeripheralBus {
    bool ok=true;uint16_t value=0xffff;std::vector<uint16_t> writes;
    bool transmit(unsigned,std::span<const uint8_t> data)override{if(!ok)return false;value=data[0]|(data[1]<<8);writes.push_back(value);return true;}
    bool receive(unsigned,std::span<uint8_t> data)override{if(!ok)return false;data[0]=value;data[1]=value>>8;return true;}
};
int main(){
    const auto &board=jc4880p4Profile();std::string why;
    DeviceOptions o;o.kind=Kind::Matrix;o.backend=SetupBackend::Pcf8575;o.antennas=4;o.ptt=true;o.inhibit=true;o.pttIo="relay";o.inhibitIo="relay";
    auto p=proposeDevice(empty(),o,board);assert(p.error.empty());valid(p.config);
    auto d=p.config.devices[0];auto ptt=decodeChannel(d["ptt"][0]),inh=decodeChannel(d["inhibit"][0]);assert(ptt.device==inh.device && ptt.channel!=inh.channel);
    auto io=p.config.hardware["io"][0];assert(io["outputs"][ptt.channel]==false && io["outputs"][inh.channel]==true && io["safe"][inh.channel]==true);
    JsonDocument locator;locator["device"]=p.id;locator["signal"]="inhibit";
    inh.inverted=true;assert(assignDigital(p.config,digitalBinding(p.config,locator),inh,false,true,board,why));assert(io["safe"][inh.channel]==false);valid(p.config);
    auto previous=encodeConfig(p.config);assert(!assignDigital(p.config,digitalBinding(p.config,locator),ptt,false,true,board,why));assert(encodeConfig(p.config)==previous);why.clear();
    // Expander safety signals remain configurable when every exposed GPIO is already allocated.
    auto occupied=empty();auto pins=occupied.hardware["io"].add<JsonObject>();pins["id"]="occupied";pins["driver"]="gpio";
    for(auto pin:board.preferredDigital){pins["pins"].add(pin);pins["outputs"].add(false);pins["safe"].add(true);pins["pullups"].add(true);}
    auto all=proposeDevice(occupied,o,board);assert(all.error.empty());valid(all.config);assert(freePins(board,all.config,PinRole::Digital).empty());
    // Rebinding out of a multi-pin GPIO bank frees the old pin and renumbers remaining references.
    DeviceOptions direct=o;direct.backend=SetupBackend::Gpio;direct.antennas=2;direct.pttIo="gpio";direct.inhibitIo="gpio";
    auto g=proposeDevice(empty(),direct,board);assert(g.error.empty());auto before=assignedPins(g.config);auto exp=addButtonExpander(g.config,why);assert(!exp.empty());
    locator["device"]=g.id;locator["signal"]="ptt";auto old=decodeChannel(digitalBinding(g.config,locator));
    assert(assignDigital(g.config,digitalBinding(g.config,locator),{exp,0,true},true,false,board,why));valid(g.config);assert(assignedPins(g.config).size()==before.size()+2-1);
    assert(decodeChannel(g.config.devices[0]["inhibit"][0]).channel==2); // Former index 3 moved down.
    auto sim=proposeDevice(g.config,DeviceOptions{},board);assert(sim.error.empty());auto id=addControlButton(sim.config,sim.id,board,why);assert(!id.empty());valid(sim.config);
    auto profile=sim.config.controls[0];assert(profile["buttons"].size()==1);auto ch=decodeChannel(profile["buttons"][0]["channel"]);
    assert(ch.device==exp && ch.channel==1); // PTT owns CH0; button gets the next free channel.
    profile["buttons"][0]["action"]="az+";
    auto moved=moveControlButton(sim.config,id,0,g.id,why);assert(!moved.empty());valid(sim.config);assert(sim.config.controls[1]["buttons"][0]["action"]=="stop");
    // Actual driver/relay path: PTT input, asserted startup, permit, bus failure propagated.
    Bus bus;IoRegistry registry;auto driver=std::make_unique<Pcf8575>("chip",bus,32,0x0003,0xfffe);assert(driver->flush());assert(bus.value&2);assert(registry.add(std::move(driver)));
    IoRelayBank bank(registry,{{"chip",0,false}},{{"chip",1,false}},{});assert(bank.permit({true}));assert(!(bus.value&2));assert(bank.inhibit(true));assert(bus.value&2);
    double value;assert(registry.read({"chip",2,false},value)&&value==1);bus.ok=false;assert(!registry.read({"chip",2,false},value));assert(!bank.permit({true}));assert(!bank.inhibit(true));
    std::cout<<"Digital resource allocation, expander PTT/inhibit, ownership, GPIO reuse and bus errors passed\n";
}
