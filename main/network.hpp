#pragma once
#include "usc/application.hpp"
#include "tci_protocol.h"
#include "pd3050_isp_bridge.hpp"
namespace usc::idf {
struct Packet {
    std::string peer, data;
};
bool networkStart(const Configuration &);
pd3050::Reply rotatorIspRequest(std::string_view command);
bool rotatorIspActive();
bool networkSend(std::string_view peer, std::string_view data);
bool networkReceive(Packet &);
unsigned networkStackFree();
ldg::RadioState radioState(Millis now);
const std::string &accessPoint();
const std::string &accessPassword();
std::string apiPassword();
} // namespace usc::idf
