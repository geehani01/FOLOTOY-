// main/app_pasport_solat/ui_pasport.c -- Skrin 1: PASPORT (home screen).
//
//  PASPORT           [wifi][bat]
//  +--------------------------+
//  | +------+  GEE            |
//  | |avatar|  EDUCATOR       |
//  | | 96px |  RANK: S+       |
//  | |      |  XP [#######]   |
//  | +------+  ZON SBH07      |
//  |  VIBENEX FOUNDER         |
//  |  CLASS: INNOVATOR        |
//  +--------------------------+
// pixel_font_8 is 8 px per character: the right column holds 12, the full
// card width 26 (the longest line here, CLASS: INNOVATOR, is 16).
//  +--------------------------+
//  | SETERUSNYA               |
//  | ASAR 3:35                |
//  | 00:25:00                 |
//  +--------------------------+
#include "theme_pixel.h"
#include "ui_screens.h"

extern const lv_image_dsc_t avatar_img;

static lv_obj_t *s_scr;
static lv_obj_t *s_wifi, *s_battery;
static lv_obj_t *s_zone;
static lv_obj_t *s_next_box, *s_next_name, *s_countdown;
static lv_obj_t *s_message;
static bool s_warning;

lv_obj_t *ui_pasport_create(void) {
    s_scr = px_screen_create();

    lv_obj_t *title = px_label(s_scr, &pixel_font_8, PX_ACCENT2, "PASPORT");
    lv_obj_set_pos(title, 24, 14);
    s_wifi = px_wifi_create(s_scr, 160, 10);
    s_battery = px_battery_create(s_scr, 182, 10);

    // Identity card
    lv_obj_t *card = px_box(s_scr, 8, 30, 224, 150, PX_ACCENT, PX_BG);
    lv_obj_t *frame = px_box(card, 5, 5, 102, 102, PX_ACCENT2, PX_BG);
    lv_obj_t *avatar = lv_image_create(frame);
    lv_image_set_src(avatar, &avatar_img);
    lv_obj_set_pos(avatar, 0, 0);

    lv_obj_t *name = px_label(card, &pixel_font_16, PX_TEXT, "GEE");
    lv_obj_set_pos(name, 115, 8);
    lv_obj_t *role = px_label(card, &pixel_font_8, PX_ACCENT, "EDUCATOR");
    lv_obj_set_pos(role, 115, 30);
    lv_obj_t *rank = px_label(card, &pixel_font_8, PX_WARN, "RANK: S+");
    lv_obj_set_pos(rank, 115, 44);

    lv_obj_t *xp = px_label(card, &pixel_font_8, PX_TEXT, "XP");
    lv_obj_set_pos(xp, 115, 60);
    lv_obj_t *bar = px_box(card, 115, 71, 96, 14, PX_TEXT, PX_BG);
    for (int i = 0; i < 9; i++) px_rect(bar, 2 + i * 10, 2, 8, 4, PX_ACCENT);

    s_zone = px_label(card, &pixel_font_8, PX_TEXT, "ZON -----");
    lv_obj_set_pos(s_zone, 115, 94);

    lv_obj_t *brand = px_label(card, &pixel_font_8, PX_ACCENT2, "VIBENEX FOUNDER");
    lv_obj_set_pos(brand, 7, 116);
    lv_obj_t *cls = px_label(card, &pixel_font_8, PX_TEXT, "CLASS: INNOVATOR");
    lv_obj_set_pos(cls, 7, 130);

    // Next prayer
    s_next_box = px_box(s_scr, 8, 190, 224, 86, PX_ACCENT, PX_BG);
    lv_obj_t *caption = px_label(s_next_box, &pixel_font_8, PX_TEXT, "SETERUSNYA");
    lv_obj_set_pos(caption, 9, 9);
    s_next_name = px_label(s_next_box, &pixel_font_16, PX_TEXT, "TIADA DATA");
    lv_obj_set_pos(s_next_name, 9, 26);
    s_countdown = px_label(s_next_box, &pixel_font_16, PX_ACCENT2, "--:--:--");
    lv_obj_set_pos(s_countdown, 9, 52);

    // Two-line status / message area (sync progress, friendly errors).
    s_message = px_label(s_scr, &pixel_font_8, PX_TEXT, "");
    lv_obj_set_width(s_message, 208);
    lv_label_set_long_mode(s_message, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_message, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(s_message, 4, 0);
    lv_obj_set_pos(s_message, 16, 284);
    return s_scr;
}

void ui_pasport_set_message(const char *text, bool warning) {
    if (!s_scr) return;
    lv_label_set_text(s_message, text ? text : "");
    lv_obj_set_style_text_color(s_message, lv_color_hex(warning ? PX_WARN : PX_TEXT), 0);
}

void ui_pasport_set_next(const char *name, const char *time) {
    if (!s_scr) return;
    if (name) lv_label_set_text_fmt(s_next_name, "%s %s", name, time ? time : "");
    else lv_label_set_text(s_next_name, "TIADA DATA");
}

void ui_pasport_set_countdown(const char *countdown, bool warning) {
    if (!s_scr) return;
    lv_label_set_text(s_countdown, countdown);
    if (warning != s_warning) {
        s_warning = warning;
        lv_obj_set_style_text_color(s_countdown, lv_color_hex(warning ? PX_WARN : PX_ACCENT2), 0);
        px_box_set_colors(s_next_box, warning ? PX_WARN : PX_ACCENT, PX_BG);
    }
}

void ui_pasport_set_status(int battery_soc, int wifi_bars) {
    if (!s_scr) return;
    px_battery_set(s_battery, battery_soc);
    px_wifi_set(s_wifi, wifi_bars);
}

void ui_pasport_set_zone(const char *zone) {
    if (!s_scr) return;
    lv_label_set_text_fmt(s_zone, "ZON %s", zone);
}
