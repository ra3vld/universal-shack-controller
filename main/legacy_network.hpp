// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/config.hpp"
#include <functional>
namespace usc::idf {
bool legacyStart(const Configuration &);
void legacyPoll(char *, size_t, const std::function<void(std::string_view,std::string_view)> &);
bool legacySend(std::string_view, std::string_view);
}

namespace usc::idf { bool legacyReport(std::string_view); }
