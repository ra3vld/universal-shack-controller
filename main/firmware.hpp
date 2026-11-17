// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/application.hpp"
namespace usc::idf {
struct FirmwareHooks {std::function<bool()> begin;std::function<void()> failed;std::function<void()> reboot;};
bool firmwareStart(FirmwareHooks);
HttpResponse firmwareRequest(std::string_view method,std::string_view body,const Configuration &);
}
