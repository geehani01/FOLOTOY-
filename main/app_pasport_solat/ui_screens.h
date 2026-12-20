// main/app_pasport_solat/ui_screens.h -- Pasport Solat screens.
// All functions touch LVGL: callers outside the LVGL task must hold bsp_lvgl_lock().
#pragma once

#include "lvgl.h"
#include "solat_logic.h"
#include <stdbool.h>

// ---- Skrin 1: PASPORT ------------------------------------------------------
lv_obj_t *ui_pasport_create(void);
// Next prayer name and time, e.g. "ASAR", "3:35". name NULL = no data.
void ui_pasport_set_next(const char *name, const char *time);
// Only the countdown label changes every second.
void ui_pasport_set_countdown(const char *countdown, bool warning);
// wifi_bars: 0 = off, 1..4 = signal strength.
void ui_pasport_set_status(int battery_soc, int wifi_bars);
void ui_pasport_set_zone(const char *zone);
// Up to two short lines in Malay (Latin only). warning uses the warning colour.
void ui_pasport_set_message(const char *text, bool warning);

// ---- Skrin 2: WAKTU SOLAT --------------------------------------------------
lv_obj_t *ui_solat_create(void);
void ui_solat_set_header(const char *masihi, const char *hijri, const char *zone);
// times: SOLAT_COUNT strings, e.g. "5:04". NULL entries show "--:--".
void ui_solat_set_times(const char *const times[SOLAT_COUNT]);
// next < 0: no highlight. warning switches the highlight to the warning colour.
void ui_solat_set_next(int next, bool warning);

// ---- Skrin 3: TANYA GEE (ejen suara xiaozhi) ---------------------------------
#define UI_AI_BARS  10
#define AI_UI_Q_MAX 160
lv_obj_t *ui_ai_create(void);
void ui_ai_set_state(const char *text, uint32_t color);   // also recolours the frames
void ui_ai_set_bars(const uint8_t levels[UI_AI_BARS], uint32_t color);   // 0..100 each
void ui_ai_set_text(const char *question, const char *answer);   // "" answer = greeting
void ui_ai_set_scroll(int percent);                       // 0 = top, 100 = end
void ui_ai_set_hint(const char *text);

// NEX AI robot poses, in the frame order of assets/nex_ai.png.
typedef enum {
    NEX_FACE_IDLE, NEX_FACE_IDLE2, NEX_FACE_LISTEN, NEX_FACE_THINK1, NEX_FACE_THINK2,
    NEX_FACE_SPEAK1, NEX_FACE_SPEAK2, NEX_FACE_SPEAK3, NEX_FACE_CONNECT1, NEX_FACE_CONNECT2,
    NEX_FACE_ERROR, NEX_FACE_HAPPY,
    NEX_FACE_COUNT
} nex_face_t;
void ui_ai_set_face(nex_face_t face);                     // no-op if unchanged

// ---- Skrin 4: TETAPAN (menu) -----------------------------------------------
typedef enum {
    TET_VOLUM = 0, TET_CERAH, TET_SKRIN, TET_BUNYI, TET_ZON, TET_SEGERAK, TET_TIDUR,
    TET_COUNT
} tet_item_t;

typedef struct {
    int cursor;               // selected row; -1 = menu closed
    bool editing;             // UP/DOWN change the selected value
    bool zone_mode;           // choosing a zone (cursor is TET_ZON)
    int volume;               // percent
    int brightness;           // percent
    const char *auto_off;     // "30 SAAT", "TIDAK"...
    bool sound;
    const char *zone, *zone_state, *zone_area;
    const char *sync_short;   // "BERJAYA", "GAGAL", "SEDANG..."
    const char *sync_when, *sync_status;
    bool sync_warn;
} ui_tetapan_view_t;

lv_obj_t *ui_tetapan_create(void);
void ui_tetapan_show(const ui_tetapan_view_t *view);
