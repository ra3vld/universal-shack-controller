// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>
namespace usc {
struct ChipPin { unsigned number; std::string label; int channel=-1; };
struct ChipPinout { std::string name,package; std::vector<ChipPin> pins; };
ChipPinout chipPinout(std::string_view driver,unsigned bank=0);
}
