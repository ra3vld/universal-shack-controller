// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/wifi.hpp"
namespace usc::idf {
bool wifiStart(JsonVariantConst network);
WifiService &wifiService();
const std::string &accessPoint();
const std::string &accessPassword();
} // namespace usc::idf
