// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/native_form.hpp"
namespace usc {
lv_obj_t *formTextArea(lv_obj_t *parent, const lv_font_t *font, int x, int y, int width,
                       unsigned maxLength, const std::string &text, const char *accepted,
                       bool secret) {
    auto *o = lv_textarea_create(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, width, 64);
    lv_obj_set_style_text_font(o, font, 0);
    lv_textarea_set_one_line(o, true);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x142333), 0);
    lv_obj_set_style_text_color(o, lv_color_hex(0xe7eef5), 0);
    lv_obj_set_style_border_color(o, lv_color_hex(0x60debd), 0);
    lv_textarea_set_max_length(o, maxLength);
    if (accepted)
        lv_textarea_set_accepted_chars(o, accepted);
    lv_textarea_set_text(o, text.c_str());
    lv_textarea_set_password_mode(o, secret);
    return o;
}
lv_obj_t *formKeyboard(lv_obj_t *parent, lv_obj_t *textarea, bool numeric) {
    auto *o = lv_keyboard_create(parent);
    lv_obj_set_align(o, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(o, 0, 212);
    lv_obj_set_size(o, 800, 268);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x0e1d2c), 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x21394b), LV_PART_ITEMS);
    lv_obj_set_style_text_color(o, lv_color_hex(0xe7eef5), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x60debd),
                              uint32_t(LV_PART_ITEMS) | uint32_t(LV_STATE_PRESSED));
    lv_obj_set_style_text_color(o, lv_color_hex(0x09231f),
                                uint32_t(LV_PART_ITEMS) | uint32_t(LV_STATE_PRESSED));
    lv_obj_set_style_text_font(o, &lv_font_montserrat_22, 0);
    lv_keyboard_set_mode(o, numeric ? LV_KEYBOARD_MODE_NUMBER : LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_textarea(o, textarea);
    return o;
}
} // namespace usc
