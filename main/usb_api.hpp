// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/usb_protocol.hpp"
#include "usc/frame.hpp"
#include <functional>
namespace usc::idf {
struct UsbReply {
    int status = 200;
    std::string body = "{}";
    FrameBytes binary;
    bool restart = false;
};
using UsbRead = std::function<int(void *, size_t)>;
using UsbHandler = std::function<UsbReply(const UsbRequest &, const UsbRead &)>;
bool usbApiStart(UsbHandler);
} // namespace usc::idf
