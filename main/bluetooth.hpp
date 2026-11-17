// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/application.hpp"
namespace usc::idf {
bool bluetoothStart(const Configuration &);
void bluetoothPoll(const std::function<void(std::string_view,std::string_view)> &);
bool bluetoothSend(std::string_view,std::string_view);
bool bluetoothDisconnected();
bool bluetoothCurrent(std::string_view peer);
const std::string &bluetoothTarget();
}
