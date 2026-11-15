#pragma once
#include "control.hpp"
namespace forkrot {
inline void commissionTestMotion(Controller& c){for(auto& setting:c.motionSettings)setting.ready=true;}
inline Controller testController(){Controller c;commissionTestMotion(c);return c;}
}
