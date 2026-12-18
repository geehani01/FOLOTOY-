// main/app_pasport_solat/ui_tetapan.c -- Skrin 3: TETAPAN.
//
//  TETAPAN                      (PILIH ZON while choosing)
//  +--------------------------+
//  | ZON                      |
//  | SBH07              < >   |
//  | SABAH                    |
//  | KOTA KINABALU, RANAU...  |
//  +--------------------------+
//  +--------------------------+
//  | SEGERAK TERAKHIR         |
//  | 17 DIS 2026 3:10 PTG     |
//  | BERJAYA                  |
//  +--------------------------+
//  +--------------------------+
//  | BUNYI HIDUP              |
//  +--------------------------+
//   OK: SEGERAK  ... (hints)
#include "theme_pixel.h"
#include "ui_screens.h"

static lv_obj_t *s_scr;
static lv_obj_t *s_title;
static lv_obj_t *s_zone_box, *s_zone_code, *s_zone_state, *s_zone_area, *s_zone_arrows;
static lv_obj_t *s_sync_when, *s_sync_status;
static lv_obj_t *s_sound_box, *s_sound;
static lv_obj_t *s_hint;

lv_obj_t *ui_tetapan_create(void) {
    s_scr = px_screen_create();

    s_title = px_label(s_scr, &pixel_font_8, PX_ACCENT2, "TETAPAN");
    lv_obj_set_pos(s_title, 24, 14);

    s_zone_box = px_box(s_scr, 8, 30, 224, 96, PX_ACCENT, PX_BG);
    lv_obj_t *zl = px_label(s_zone_box, &pixel_font_8, PX_TEXT, "ZON");
    lv_obj_set_pos(zl, 7, 7);
    s_zone_code = px_label(s_zone_box, &pixel_font_16, PX_ACCENT, "-----");
    lv_obj_set_pos(s_zone_code, 7, 21);
    s_zone_arrows = px_label(s_zone_box, &pixel_font_16, PX_ACCENT2, "< >");
    lv_obj_align(s_zone_arrows, LV_ALIGN_TOP_RIGHT, -7, 21);
    lv_obj_add_flag(s_zone_arrows, LV_OBJ_FLAG_HIDDEN);
    s_zone_state = px_label(s_zone_box, &pixel_font_8, PX_ACCENT2, "");
    lv_obj_set_pos(s_zone_state, 7, 43);
    s_zone_area = px_label(s_zone_box, &pixel_font_8, PX_TEXT, "");
    lv_obj_set_width(s_zone_area, 204);
    lv_label_set_long_mode(s_zone_area, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(s_zone_area, 4, 0);
    lv_obj_set_pos(s_zone_area, 7, 57);

    lv_obj_t *sync = px_box(s_scr, 8, 132, 224, 60, PX_ACCENT, PX_BG);
    lv_obj_t *sl = px_label(sync, &pixel_font_8, PX_TEXT, "SEGERAK TERAKHIR");
    lv_obj_set_pos(sl, 7, 7);
    s_sync_when = px_label(sync, &pixel_font_8, PX_ACCENT, "BELUM PERNAH");
    lv_obj_set_pos(s_sync_when, 7, 23);
    s_sync_status = px_label(sync, &pixel_font_8, PX_TEXT, "");
    lv_obj_set_pos(s_sync_status, 7, 39);

    s_sound_box = px_box(s_scr, 8, 198, 224, 36, PX_ACCENT, PX_BG);
    s_sound = px_label(s_sound_box, &pixel_font_16, PX_TEXT, "BUNYI HIDUP");
    lv_obj_set_pos(s_sound, 7, 7);

    s_hint = px_label(s_scr, &pixel_font_8, PX_TEXT, "");
    lv_obj_set_width(s_hint, 208);
    lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(s_hint, 6, 0);
    lv_obj_set_pos(s_hint, 16, 244);
    ui_tetapan_set_zone("-----", "", "", false);
    return s_scr;
}

void ui_tetapan_set_zone(const char *code, const char *state, const char *area, bool selecting) {
    if (!s_scr) return;
    lv_label_set_text(s_zone_code, code);
    lv_label_set_text(s_zone_state, state);
    lv_label_set_text(s_zone_area, area);
    lv_label_set_text(s_title, selecting ? "PILIH ZON" : "TETAPAN");
    px_box_set_colors(s_zone_box, selecting ? PX_ACCENT2 : PX_ACCENT, PX_BG);
    if (selecting) lv_obj_remove_flag(s_zone_arrows, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_zone_arrows, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_hint, selecting
        ? "UP/DOWN: TUKAR ZON\nOK: SAHKAN\nTAHAN OK: BATAL"
        : "OK: SEGERAK\nTAHAN OK: PILIH ZON\nTAHAN DOWN: BUNYI");
}

void ui_tetapan_set_sync(const char *when, const char *status, bool warning) {
    if (!s_scr) return;
    lv_label_set_text(s_sync_when, when);
    lv_label_set_text(s_sync_status, status);
    lv_obj_set_style_text_color(s_sync_status, lv_color_hex(warning ? PX_WARN : PX_TEXT), 0);
}

void ui_tetapan_set_sound(bool on) {
    if (!s_scr) return;
    lv_label_set_text(s_sound, on ? "BUNYI HIDUP" : "BUNYI MATI");
    lv_obj_set_style_text_color(s_sound, lv_color_hex(on ? PX_TEXT : PX_WARN), 0);
    px_box_set_colors(s_sound_box, on ? PX_ACCENT : PX_WARN, PX_BG);
}
