// main/app_pasport_solat/theme_pixel.c -- see theme_pixel.h.
#include "theme_pixel.h"

static lv_obj_t *bare(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);              // drops theme shadows, radius, transitions
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

lv_obj_t *px_screen_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_remove_style_all(s);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s, lv_color_hex(PX_BG), 0);
    return s;
}

lv_obj_t *px_box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                 uint32_t border, uint32_t fill) {
    lv_obj_t *b = bare(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, PX_BORDER, 0);
    lv_obj_set_style_border_side(b, LV_BORDER_SIDE_FULL, 0);
    lv_obj_set_style_border_opa(b, LV_OPA_COVER, 0);
    px_box_set_colors(b, border, fill);
    return b;
}

void px_box_set_colors(lv_obj_t *box, uint32_t border, uint32_t fill) {
    lv_obj_set_style_border_color(box, lv_color_hex(border), 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(fill), 0);
}

lv_obj_t *px_rect(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t fill) {
    lv_obj_t *r = bare(parent);
    lv_obj_set_pos(r, x, y);
    lv_obj_set_size(r, w, h);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(fill), 0);
    return r;
}

lv_obj_t *px_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_letter_space(l, 0, 0);
    lv_label_set_text(l, text ? text : "");
    return l;
}

// ---- battery: 26x14 outline, 3x6 tip, three 5x8 cells -----------------------

#define BAT_CELLS 3

lv_obj_t *px_battery_create(lv_obj_t *parent, int32_t x, int32_t y) {
    lv_obj_t *root = bare(parent);
    lv_obj_set_pos(root, x, y);
    lv_obj_set_size(root, 29, 14);
    lv_obj_t *outline = px_box(root, 0, 0, 26, 14, PX_TEXT, PX_BG);   // child 0
    (void)outline;
    px_rect(root, 26, 4, 3, 6, PX_TEXT);                              // child 1 (tip)
    for (int i = 0; i < BAT_CELLS; i++) {                             // children 2..4
        px_rect(root, 3 + i * 7, 3, 5, 8, PX_ACCENT);
    }
    px_battery_set(root, -1);
    return root;
}

void px_battery_set(lv_obj_t *icon, int soc) {
    if (!icon) return;
    lv_obj_t *outline = lv_obj_get_child(icon, 0);
    lv_obj_t *tip = lv_obj_get_child(icon, 1);
    const bool low = soc >= 0 && soc <= 15;
    const uint32_t edge = low ? PX_WARN : PX_TEXT;
    px_box_set_colors(outline, edge, PX_BG);
    lv_obj_set_style_bg_color(tip, lv_color_hex(edge), 0);
    const int lit = soc < 0 ? 0 : soc > 66 ? 3 : soc > 33 ? 2 : 1;
    for (int i = 0; i < BAT_CELLS; i++) {
        lv_obj_t *cell = lv_obj_get_child(icon, 2 + i);
        lv_obj_set_style_bg_color(cell, lv_color_hex(low ? PX_WARN : PX_ACCENT), 0);
        if (i < lit) lv_obj_remove_flag(cell, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(cell, LV_OBJ_FLAG_HIDDEN);
    }
}

// ---- Wi-Fi: three rising 4 px bars ------------------------------------------

lv_obj_t *px_wifi_create(lv_obj_t *parent, int32_t x, int32_t y) {
    lv_obj_t *root = bare(parent);
    lv_obj_set_pos(root, x, y);
    lv_obj_set_size(root, 16, 14);
    for (int i = 0; i < 3; i++) {
        const int32_t h = 6 + i * 4;
        px_rect(root, i * 6, 14 - h, 4, h, PX_TEXT);
    }
    px_wifi_set(root, false);
    return root;
}

void px_wifi_set(lv_obj_t *icon, bool connected) {
    if (!icon) return;
    for (int i = 0; i < 3; i++) {
        lv_obj_set_style_bg_color(lv_obj_get_child(icon, i),
                                  lv_color_hex(connected ? PX_ACCENT : PX_WARN), 0);
    }
}
