// main/app_pasport_solat/ui_solat.c -- Skrin 2: WAKTU SOLAT.
//
//  WAKTU SOLAT
//  +--------------------------+
//  | KHAMIS 17 DIS 2026       |
//  | 7 REJAB 1448H            |
//  | ZON SBH07                |
//  +--------------------------+
//  +--------------------------+
//  |  SUBUH            5:04   |
//  |  ...                     |
//  |> ASAR             3:35   |  <- green row (warning colour < 10 min)
//  |  ...                     |
//  +--------------------------+
#include "theme_pixel.h"
#include "ui_screens.h"

#define ROW_H      30
#define LIST_Y     102
#define LIST_W     224

static lv_obj_t *s_scr;
static lv_obj_t *s_masihi, *s_hijri, *s_zone;
static lv_obj_t *s_rows[SOLAT_COUNT];
static lv_obj_t *s_marks[SOLAT_COUNT], *s_names[SOLAT_COUNT], *s_times[SOLAT_COUNT];

lv_obj_t *ui_solat_create(void) {
    s_scr = px_screen_create();

    lv_obj_t *title = px_label(s_scr, &pixel_font_8, PX_ACCENT2, "WAKTU SOLAT");
    lv_obj_set_pos(title, 24, 14);

    lv_obj_t *head = px_box(s_scr, 8, 30, 224, 64, PX_ACCENT2, PX_BG);
    s_masihi = px_label(head, &pixel_font_8, PX_TEXT, "");
    lv_obj_set_pos(s_masihi, 7, 8);
    s_hijri = px_label(head, &pixel_font_8, PX_TEXT, "");
    lv_obj_set_pos(s_hijri, 7, 24);
    s_zone = px_label(head, &pixel_font_8, PX_ACCENT, "");
    lv_obj_set_pos(s_zone, 7, 40);

    lv_obj_t *list = px_box(s_scr, 8, LIST_Y, LIST_W, SOLAT_COUNT * ROW_H + 2 * PX_BORDER,
                            PX_ACCENT, PX_BG);
    for (int i = 0; i < SOLAT_COUNT; i++) {
        lv_obj_t *row = px_rect(list, 0, i * ROW_H, LIST_W - 2 * PX_BORDER, ROW_H, PX_BG);
        s_rows[i] = row;
        s_marks[i] = px_label(row, &pixel_font_16, PX_BG, ">");
        lv_obj_set_pos(s_marks[i], 2, 7);
        s_names[i] = px_label(row, &pixel_font_16, PX_TEXT, solat_name((solat_id_t)i));
        lv_obj_set_pos(s_names[i], 20, 7);
        s_times[i] = px_label(row, &pixel_font_16, PX_TEXT, "--:--");
        lv_obj_align(s_times[i], LV_ALIGN_TOP_RIGHT, -4, 7);
    }
    return s_scr;
}

void ui_solat_set_header(const char *masihi, const char *hijri, const char *zone) {
    if (!s_scr) return;
    lv_label_set_text(s_masihi, masihi);
    lv_label_set_text(s_hijri, hijri);
    lv_label_set_text_fmt(s_zone, "ZON %s", zone);
}

void ui_solat_set_times(const char *const times[SOLAT_COUNT]) {
    if (!s_scr) return;
    for (int i = 0; i < SOLAT_COUNT; i++) {
        lv_label_set_text(s_times[i], (times && times[i]) ? times[i] : "--:--");
        lv_obj_align(s_times[i], LV_ALIGN_TOP_RIGHT, -4, 7);
    }
}

void ui_solat_set_next(int next, bool warning) {
    if (!s_scr) return;
    for (int i = 0; i < SOLAT_COUNT; i++) {
        const bool on = i == next;
        const uint32_t fill = on ? (warning ? PX_WARN : PX_ACCENT) : PX_BG;
        const uint32_t ink = on ? PX_BG : PX_TEXT;
        lv_obj_set_style_bg_color(s_rows[i], lv_color_hex(fill), 0);
        lv_obj_set_style_text_color(s_names[i], lv_color_hex(ink), 0);
        lv_obj_set_style_text_color(s_times[i], lv_color_hex(ink), 0);
        // The marker is drawn in the row colour when off, so it is invisible
        // without using opacity.
        lv_obj_set_style_text_color(s_marks[i], lv_color_hex(on ? PX_BG : fill), 0);
    }
}
