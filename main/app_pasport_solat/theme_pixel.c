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

// ---- battery: 34x14 frame + 2x6 tip, percentage inside ----------------------
// Frame colour: green > 40 %, orange > 15 %, red at or below 15 %.

lv_obj_t *px_battery_create(lv_obj_t *parent, int32_t x, int32_t y) {
    lv_obj_t *root = bare(parent);
    lv_obj_set_pos(root, x, y);
    lv_obj_set_size(root, 36, 14);
    lv_obj_t *frame = px_box(root, 0, 0, 34, 14, PX_TEXT, PX_BG);     // child 0
    lv_obj_set_style_border_width(frame, 2, 0);
    px_rect(root, 34, 4, 2, 6, PX_TEXT);                              // child 1 (tip)
    lv_obj_t *num = px_label(root, &pixel_font_8, PX_TEXT, "--");     // child 2
    lv_obj_set_width(num, 34);
    lv_obj_set_style_text_align(num, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(num, 0, 3);
    px_battery_set(root, -1);
    return root;
}

void px_battery_set(lv_obj_t *icon, int soc) {
    if (!icon) return;
    const uint32_t c = soc < 0 ? PX_TEXT : soc <= 15 ? PX_WARN : soc <= 40 ? PX_ACCENT2 : PX_ACCENT;
    px_box_set_colors(lv_obj_get_child(icon, 0), c, PX_BG);
    lv_obj_set_style_bg_color(lv_obj_get_child(icon, 1), lv_color_hex(c), 0);
    char text[4] = "--";
    if (soc >= 0) lv_snprintf(text, sizeof(text), "%d", soc > 100 ? 100 : soc);
    lv_label_set_text(lv_obj_get_child(icon, 2), text);
}

// ---- Wi-Fi: 4 signal bars, one image per level (icons_wifi.c) ---------------

extern const lv_image_dsc_t px_wifi_icons[5];

lv_obj_t *px_wifi_create(lv_obj_t *parent, int32_t x, int32_t y) {
    lv_obj_t *img = lv_image_create(parent);
    lv_obj_set_pos(img, x, y);
    lv_image_set_src(img, &px_wifi_icons[0]);
    return img;
}

void px_wifi_set(lv_obj_t *icon, int bars) {
    if (!icon) return;
    if (bars < 0) bars = 0;
    if (bars > 4) bars = 4;
    if (lv_image_get_src(icon) != &px_wifi_icons[bars]) lv_image_set_src(icon, &px_wifi_icons[bars]);
}
