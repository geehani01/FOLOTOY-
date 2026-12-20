// main/app_pasport_solat/theme_pixel.h -- Retro 8-bit theme for Pasport Solat.
// Rules: solid colours only, radius 0, 3 px borders. No opacity, gradients,
// shadows, blur or full-screen background images.
#pragma once

#include "lvgl.h"
#include <stdbool.h>

#define PX_BG        0x1B1B3A   // background
#define PX_ACCENT    0x5EE6A0   // green accent
#define PX_TEXT      0xE8E8E8   // text
#define PX_ACCENT2   0xF2A93B   // orange accent
#define PX_WARN      0xFF5C7A   // warning
#define PX_BORDER    3

LV_FONT_DECLARE(pixel_font_8);
LV_FONT_DECLARE(pixel_font_16);

// Full-screen solid background with every default theme style removed.
lv_obj_t *px_screen_create(void);

// Box with a 3 px border and a solid fill.
lv_obj_t *px_box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                 uint32_t border, uint32_t fill);
void px_box_set_colors(lv_obj_t *box, uint32_t border, uint32_t fill);

// Borderless solid rectangle.
lv_obj_t *px_rect(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t fill);

lv_obj_t *px_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text);

// Status icons drawn from solid pixel blocks (the pixel font has no symbols).
lv_obj_t *px_battery_create(lv_obj_t *parent, int32_t x, int32_t y);
void px_battery_set(lv_obj_t *icon, int soc);          // soc < 0: unknown
lv_obj_t *px_wifi_create(lv_obj_t *parent, int32_t x, int32_t y);
// bars: 0 = Wi-Fi off, 1..4 = signal strength (see ps_wifi_bars()).
void px_wifi_set(lv_obj_t *icon, int bars);
