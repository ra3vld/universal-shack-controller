// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "esp_idf_version.h"
#if ESP_IDF_VERSION == ESP_IDF_VERSION_VAL(5, 5, 5)
#include "sdkconfig.h"
#include "esp_cache.h"
#include "esp_memory_utils.h"
// LVGL 9.6 also supports newer IDF cache helpers; 5.5.5 has a configured PSRAM line.
// Для IDF 5.5.5 размер строки PSRAM берётся из конфигурации; SRAM не кэшируется.
static inline size_t usc_ppa_cache_line_size(const void *address) {
    return esp_ptr_external_ram(address) ? CONFIG_CACHE_L2_CACHE_LINE_SIZE : 0;
}
#define esp_cache_get_line_size_by_addr usc_ppa_cache_line_size
#endif
