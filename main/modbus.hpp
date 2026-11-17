// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/remote.hpp"
namespace usc::idf {
class ModbusLinks {
 struct Link;
 std::vector<std::unique_ptr<Link>> links_;
 public:
 ModbusLinks();~ModbusLinks();
 bool attach(std::string_view,Rotator &,forkrot::Hud *,JsonVariantConst,unsigned,uint64_t,std::string &);
 bool send(std::string_view,unsigned,const uint8_t *,size_t,Millis);
 void tick(Runtime &,Millis,bool);
 void clear();
};
}
