// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/config.hpp"
namespace usc {
inline constexpr size_t UsbJsonLimit = 131072, UsbHeaderLimit = UsbJsonLimit + 1024;
inline constexpr size_t UsbBinaryLimit = 16 * 1024 * 1024;
struct UsbRequest {
    std::string id, method, path, body, sha256;
    size_t bytes = 0;
};
std::string encodeUsbResponse(std::string_view id, int status, std::string_view body,
                              size_t bytes = 0, std::string_view sha256 = {});
bool decodeUsbRequest(std::string_view line, UsbRequest &, std::string &error);
// One bounded line at a time; discard an oversized line through its newline.
// Ограниченный буфер; слишком длинная строка отбрасывается целиком до LF.
class UsbLineReader {
    std::string line_;
    bool overflow_ = false;
  public:
    bool push(char c);
    std::string_view line() const { return line_; }
    bool overflow() const { return overflow_; }
    bool empty() const { return line_.empty() && !overflow_; }
    void reset() { line_.clear(); overflow_ = false; }
};
} // namespace usc
