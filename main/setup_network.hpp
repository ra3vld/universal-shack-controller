// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/setup_services.hpp"
#include "esp_event.h"
#include "mqtt_client.h"
namespace usc::idf {
using MqttReceiver = void (*)(void *, esp_event_base_t, int32_t, void *);
bool setupNetworkStart(const Configuration &, MqttReceiver);
void setupNetworkConfiguration(const Configuration &);
MqttService &mqttService();
DiscoveryService &discoveryService();
bool mqttPublish(std::string_view topic, std::string_view data, int qos = 0, bool retain = false);
uint64_t hudLocalNode();
std::string networkNode(const Configuration &);
std::string discoveryReply(std::string_view packet);
} // namespace usc::idf
