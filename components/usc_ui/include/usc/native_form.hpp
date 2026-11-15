// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lvgl.h"
#include <string>
namespace usc {
lv_obj_t *formTextArea(lv_obj_t *parent, const lv_font_t *font, int x, int y, int width,
                       unsigned maxLength, const std::string &text, const char *accepted = nullptr,
                       bool secret = false);
lv_obj_t *formKeyboard(lv_obj_t *parent, lv_obj_t *textarea, bool numeric);
} // namespace usc
