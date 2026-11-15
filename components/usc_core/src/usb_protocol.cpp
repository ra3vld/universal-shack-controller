// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/usb_protocol.hpp"
#include <algorithm>
namespace usc {
std::string encodeUsbResponse(std::string_view id, int status, std::string_view body,
                              size_t bytes, std::string_view sha256) {
    JsonDocument d, data;
    d["v"] = 1; d["id"] = std::string(id); d["status"] = status; d["bytes"] = bytes;
    if (deserializeJson(data, body, DeserializationOption::NestingLimit(32)))
        d["body"]["error"] = "response_json";
    else d["body"].set(data);
    if (bytes) d["sha256"] = sha256;
    std::string out;
    serializeJson(d, out);
    out.insert(0, "@USC "); out += '\n';
    return out;
}
bool UsbLineReader::push(char c) {
    if (c == '\n') {
        if (!line_.empty() && line_.back() == '\r') line_.pop_back();
        return true;
    }
    if (!overflow_) {
        if (line_.size() == UsbHeaderLimit) { line_.clear(); overflow_ = true; }
        else line_ += c;
    }
    return false;
}
bool decodeUsbRequest(std::string_view line, UsbRequest &out, std::string &error) {
    auto fail = [&](const char *why) { error = why; return false; };
    if (line.size() > UsbHeaderLimit) return fail("header_too_large");
    if (!line.starts_with("@USC ")) return fail("usb_prefix");
    JsonDocument d;
    if (deserializeJson(d, line.substr(5), DeserializationOption::NestingLimit(32))) return fail("invalid_json");
    if ((d["v"] | 0) != 1) return fail("usb_version");
    UsbRequest r;
    r.id = d["id"] | ""; r.method = d["method"] | ""; r.path = d["path"] | "";
    if (r.id.empty() || r.id.size() > 64) return fail("request_id");
    if (r.method != "GET" && r.method != "POST") return fail("method");
    if (r.path.size() > 160 || !r.path.starts_with("/api/v1/") ||
        r.path.find_first_of("\r\n\0", 0, 3) != std::string::npos) return fail("path");
    if (!d["body"].isNull()) serializeJson(d["body"], r.body);
    if (r.body.size() > UsbJsonLimit) return fail("body_too_large");
    if (!d["bytes"].isNull() && !d["bytes"].is<uint32_t>()) return fail("binary_size");
    r.bytes = d["bytes"] | 0u;
    if (r.bytes > UsbBinaryLimit) return fail("binary_too_large");
    if (r.bytes) {
        if (r.method != "POST" || r.path != "/api/v1/ota") return fail("binary_path");
        r.sha256 = d["sha256"] | "";
        if (r.sha256.size() != 64 || !std::all_of(r.sha256.begin(), r.sha256.end(),
             [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
            return fail("sha256_required");
    }
    out = std::move(r); error.clear(); return true;
}
} // namespace usc
