// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "runtime.hpp"
#include <functional>
#include <set>
namespace usc {
class HomeAssistant {
 public:
  using Publish=std::function<bool(std::string_view,std::string_view,bool)>;
  void configure(const Configuration &,std::string node,Publish);
  void tick(Runtime &,Millis,bool connected);
  bool receive(std::string_view topic,std::string_view payload,bool retained,Millis received,Runtime &,Millis now,bool enabled=true);
 private:
  struct Announcement {std::string topic,payload;};
  std::string node_,base_;
  Publish publish_;
  std::vector<Announcement> catalog_;
  std::set<std::string> known_;
  size_t next_=0;
  uint32_t serial_=0;
  Millis announced_=0,stateAt_=0;
  bool enabled_=true,connected_=false,built_=false;
  void build(Runtime &,Millis);
};
}
