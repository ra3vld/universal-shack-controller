// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/application.hpp"
namespace usc::idf {
HttpResponse remoteRequest(const Configuration &, std::string_view body);
}
