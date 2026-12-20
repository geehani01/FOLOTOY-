// main/app_pasport_solat/ui_tetapan.c -- Skrin 4: TETAPAN (menu).
//
//  MENU TETAPAN
//  +--------------------------+
//  |>VOLUM        [][][][]..  |
//  | KECERAHAN    [][][][]..  |
//  | SKRIN AUTO      30 SAAT  |
//  | BUNYI AZAN        HIDUP  |
//  | ZON               SBH07  |
//  | SEGERAK         BERJAYA  |
//  | TIDUR SEKARANG           |
//  +--------------------------+
//  +--------------------------+
//  | what the selected row    |
//  | does / zone / last sync  |
//  +--------------------------+
//   hints
#include "theme_pixel.h"
#include "ui_screens.h"

#include <stdio.h>

#define ROW_H      22
#define ROW_Y0     6
#define BAR_W      88
#define BAR_X      (218 - 6 - BAR_W)
#define DIM        0x3A3A66      // empty part of a level bar
#define HILITE     0x2C2C5A      // selected row background

// LVGL allocates from the same heap as the NEX AI voice agent (TLS + Opus), so this
// screen keeps its object count low: one label for all names, one moving cursor,
// value labels only where needed and a single lv_bar per level.
static const char NAMES[] =
    "VOLUM\nKECERAHAN\nSKRIN AUTO\nBUNYI AZAN\nZON\nSEGERAK\nTIDUR SEKARANG";
#define VALUE_FIRST TET_SKRIN    // rows with a text value: SKRIN AUTO .. SEGERAK
#define VALUE_COUNT (TET_SEGERAK - TET_SKRIN + 1)

static lv_obj_t *s_scr;
static lv_obj_t *s_title;
static lv_obj_t *s_list;
static lv_obj_t *s_hilite, *s_cursor;
static lv_obj_t *s_value[VALUE_COUNT];
static lv_obj_t *s_bar[2];               // volume, brightness
static lv_obj_t *s_detail_box, *s_detail;
static lv_obj_t *s_hint;

static void set_color(lv_obj_t *label, uint32_t color) {
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
}

static lv_obj_t *level_bar(lv_obj_t *parent, int32_t y) {
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, BAR_X, y);
    lv_obj_set_size(b, BAR_W, 8);
    lv_bar_set_range(b, 0, 100);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(DIM), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(b, lv_color_hex(PX_ACCENT), LV_PART_INDICATOR);
    return b;
}

lv_obj_t *ui_tetapan_create(void) {
    s_scr = px_screen_create();

    s_title = px_label(s_scr, &pixel_font_8, PX_ACCENT2, "TETAPAN");
    lv_obj_set_pos(s_title, 24, 14);

    s_list = px_box(s_scr, 8, 30, 224, ROW_Y0 * 2 + TET_COUNT * ROW_H, PX_ACCENT, PX_BG);
    s_hilite = px_rect(s_list, 2, ROW_Y0 - 5, 214, ROW_H - 4, HILITE);
    lv_obj_add_flag(s_hilite, LV_OBJ_FLAG_HIDDEN);
    s_cursor = px_label(s_list, &pixel_font_8, PX_ACCENT2, ">");
    lv_obj_add_flag(s_cursor, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *names = px_label(s_list, &pixel_font_8, PX_TEXT, "");
    lv_label_set_text_static(names, NAMES);
    lv_obj_set_style_text_line_space(names, ROW_H - 8, 0);
    lv_obj_set_pos(names, 16, ROW_Y0);
    for (int i = 0; i < VALUE_COUNT; i++) {
        s_value[i] = px_label(s_list, &pixel_font_8, PX_ACCENT, "");
    }
    s_bar[0] = level_bar(s_list, ROW_Y0 + TET_VOLUM * ROW_H);
    s_bar[1] = level_bar(s_list, ROW_Y0 + TET_CERAH * ROW_H);

    s_detail_box = px_box(s_scr, 8, 30 + ROW_Y0 * 2 + TET_COUNT * ROW_H + 6, 224, 62,
                          PX_ACCENT, PX_BG);
    s_detail = px_label(s_detail_box, &pixel_font_8, PX_TEXT, "");
    lv_obj_set_width(s_detail, 206);
    lv_label_set_long_mode(s_detail, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(s_detail, 4, 0);
    lv_obj_set_pos(s_detail, 7, 7);

    s_hint = px_label(s_scr, &pixel_font_8, PX_TEXT, "");
    lv_obj_set_width(s_hint, 224);
    lv_label_set_long_mode(s_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(s_hint, 5, 0);
    lv_obj_set_pos(s_hint, 8, 274);
    return s_scr;
}

static void set_bar(lv_obj_t *bar, int percent, uint32_t color) {
    lv_bar_set_value(bar, percent, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bar, lv_color_hex(color), LV_PART_INDICATOR);
}

static void set_value(tet_item_t row, const char *text, uint32_t color) {
    lv_obj_t *l = s_value[row - VALUE_FIRST];
    lv_label_set_text(l, text);
    set_color(l, color);
    lv_obj_align(l, LV_ALIGN_TOP_RIGHT, -6, ROW_Y0 + row * ROW_H);
}

void ui_tetapan_show(const ui_tetapan_view_t *v) {
    if (!s_scr || !v) return;
    const bool menu = v->cursor >= 0 && !v->zone_mode;
    const int sel = (menu || v->zone_mode) ? v->cursor : -1;
    lv_label_set_text(s_title, v->zone_mode ? "PILIH ZON" : menu ? "MENU TETAPAN" : "TETAPAN");
    px_box_set_colors(s_list, v->editing || v->zone_mode ? PX_ACCENT2 : PX_ACCENT, PX_BG);

    if (sel >= 0) {
        lv_obj_set_y(s_hilite, ROW_Y0 - 5 + sel * ROW_H);
        lv_obj_set_pos(s_cursor, 4, ROW_Y0 + sel * ROW_H);
        lv_obj_remove_flag(s_hilite, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_cursor, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_hilite, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_cursor, LV_OBJ_FLAG_HIDDEN);
    }
    const bool edit_sel = v->editing || v->zone_mode;
    set_bar(s_bar[0], v->volume, edit_sel && sel == TET_VOLUM ? PX_ACCENT2 : PX_ACCENT);
    set_bar(s_bar[1], v->brightness, edit_sel && sel == TET_CERAH ? PX_ACCENT2 : PX_ACCENT);

    set_value(TET_SKRIN, v->auto_off, edit_sel && sel == TET_SKRIN ? PX_ACCENT2 : PX_ACCENT);
    set_value(TET_BUNYI, v->sound ? "HIDUP" : "MATI", v->sound ? PX_ACCENT : PX_WARN);
    char zone[16];
    snprintf(zone, sizeof(zone), v->zone_mode ? "< %s >" : "%s", v->zone);
    set_value(TET_ZON, zone, v->zone_mode ? PX_ACCENT2 : PX_ACCENT);
    set_value(TET_SEGERAK, v->sync_short, v->sync_warn ? PX_WARN : PX_ACCENT);

// Detail box: what the selected row means (or the zone / last sync).
    char detail[160];
    switch (sel) {
    case TET_VOLUM:
        snprintf(detail, sizeof(detail), "VOLUM %d%%\nSUARA NEX AI DAN BIP AZAN.", v->volume);
        break;
    case TET_CERAH:
        snprintf(detail, sizeof(detail), "KECERAHAN %d%%\nCAHAYA SKRIN.", v->brightness);
        break;
    case TET_SKRIN:
        snprintf(detail, sizeof(detail), "SKRIN PADAM SENDIRI JIKA\nTIADA BUTANG DITEKAN.");
        break;
    case TET_BUNYI:
        snprintf(detail, sizeof(detail), "BIP 8-BIT BILA MASUK\nWAKTU SOLAT.");
        break;
    case TET_ZON:
        snprintf(detail, sizeof(detail), "%s\n%s", v->zone_state, v->zone_area);
        break;
    case TET_TIDUR:
        snprintf(detail, sizeof(detail), "SKRIN & WI-FI MATI.\nBANGUN: TEKAN BUTANG\nATAU MASUK WAKTU SOLAT.");
        break;
    case TET_SEGERAK:
    default:
        snprintf(detail, sizeof(detail), "SEGERAK TERAKHIR:\n%s\n%s", v->sync_when, v->sync_status);
        break;
    }
    lv_label_set_text(s_detail, detail);
    px_box_set_colors(s_detail_box, v->zone_mode ? PX_ACCENT2 : PX_ACCENT, PX_BG);

    lv_label_set_text(s_hint,
        v->zone_mode ? "UP/DOWN: TUKAR ZON\nOK: SAHKAN  TAHAN OK: BATAL"
        : v->editing ? "UP: TAMBAH  DOWN: KURANG\nOK: SIAP"
        : menu       ? "UP/DOWN: PILIH  OK: UBAH\nTAHAN OK: KELUAR MENU"
                     : "OK: BUKA MENU\nUP/DOWN: SKRIN LAIN");
}
