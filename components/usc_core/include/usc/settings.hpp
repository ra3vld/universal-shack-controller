// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config.hpp"
#include <optional>
namespace usc {
struct SettingField {
    std::string path, en, ru, type, choices, group;
    double minimum = 0, maximum = 0;
};
enum class SettingType { Number, Boolean, Text, Choice };
struct SettingRule {
    SettingType type;
    double minimum=0,maximum=0;
    std::string_view choices;
    bool integer=false;
};
std::optional<SettingRule> deviceSettingRule(JsonVariantConst,std::string_view,bool includeRemote=false);
std::string validateSettingValue(const SettingRule &,JsonVariantConst,bool allowLegacy=false);
std::vector<SettingField> deviceSettingFields(JsonVariantConst, bool includeRemote = false);
JsonVariant settingValue(JsonVariant root, std::string_view path);
void normalizeDeviceSettings(JsonVariant);
std::string settingsCatalog(const Configuration &);
std::string validateDeviceSettings(JsonVariantConst);
}
