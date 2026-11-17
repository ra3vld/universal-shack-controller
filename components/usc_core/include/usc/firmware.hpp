// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <span>
#include <string>
namespace usc {
struct OtaInvitation { unsigned port=0;size_t size=0;std::string md5; };
bool parseOtaInvitation(std::string_view,OtaInvitation &);
bool validFirmwareUrl(std::string_view);
bool validRepository(std::string_view);
bool validFirmwareAsset(std::string_view);
bool hexDigest(std::string_view,size_t);
std::array<unsigned char,32> sha256(std::span<const unsigned char>);
std::string hex(std::span<const unsigned char>);
std::string arduinoOtaProof(std::string_view password,std::string_view nonce,std::string_view cnonce);
bool constantTimeEqual(std::string_view,std::string_view);
}
