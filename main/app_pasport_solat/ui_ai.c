// main/app_pasport_solat/ui_ai.c -- Skrin: NEX AI (voice assistant, animated robot).
//
//  TANYA GEE
//  +--------+ +--------------+
//  | avatar | | MENDENGAR... |
//  |  96px  | | |||  ||| ||  |   <- 10-bar pixel waveform (history of levels)
//  +--------+ +--------------+
//  +--------------------------+
//  | ANDA: BILA WAKTU ASAR?   |
//  | GEE: ASAR MASUK 3:35 ... |   <- scrolls with the speech
//  +--------------------------+
//     TAHAN OK: CAKAP
//   TAHAN DOWN: SEMBANG BARU
#include "theme_pixel.h"
#include "ui_screens.h"

#include <stdio.h>

extern const lv_image_dsc_t nex_frames[NEX_FACE_COUNT];

#define BARS       UI_AI_BARS
#define BAR_W      8
#define BAR_GAP    2
#define BAR_X0     5
#define BAR_BOTTOM 92
#define BAR_MAX_H  58
#define TEXT_BOX_H 144
#define TEXT_INSET 7

static lv_obj_t *s_scr;
static lv_obj_t *s_face_box, *s_face, *s_state_box, *s_state;
static int s_face_now = -1;
static lv_obj_t *s_bars[BARS];
static lv_obj_t *s_text_box, *s_col, *s_question, *s_answer;
static lv_obj_t *s_hint;
static int32_t s_scroll_max;

lv_obj_t *ui_ai_create(void) {
    s_scr = px_screen_create();

    lv_obj_t *title = px_label(s_scr, &pixel_font_8, PX_ACCENT2, "NEX AI");
    lv_obj_set_pos(title, 24, 14);

    s_face_box = px_box(s_scr, 8, 30, 102, 102, PX_ACCENT, PX_BG);
    s_face = lv_image_create(s_face_box);
    lv_obj_set_pos(s_face, 0, 0);
    ui_ai_set_face(NEX_FACE_IDLE);

    s_state_box = px_box(s_scr, 116, 30, 116, 102, PX_ACCENT, PX_BG);
    s_state = px_label(s_state_box, &pixel_font_8, PX_TEXT, "");
    lv_obj_set_width(s_state, 104);
    lv_label_set_long_mode(s_state, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(s_state, 4, 0);
    lv_obj_set_pos(s_state, 4, 6);
    for (int i = 0; i < BARS; i++) {
        s_bars[i] = px_rect(s_state_box, BAR_X0 + i * (BAR_W + BAR_GAP), BAR_BOTTOM - 2, BAR_W, 2,
                            PX_ACCENT);
    }

    s_text_box = px_box(s_scr, 8, 138, 224, TEXT_BOX_H, PX_ACCENT, PX_BG);
    s_col = lv_obj_create(s_text_box);
    lv_obj_remove_style_all(s_col);
    lv_obj_set_width(s_col, 204);
    lv_obj_set_height(s_col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_col, 8, 0);
    lv_obj_set_pos(s_col, TEXT_INSET - PX_BORDER, TEXT_INSET - PX_BORDER);
    lv_obj_remove_flag(s_col, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_text_box, LV_OBJ_FLAG_SCROLLABLE);
    s_question = px_label(s_col, &pixel_font_8, PX_ACCENT2, "");
    s_answer = px_label(s_col, &pixel_font_8, PX_TEXT, "");
    lv_obj_t *labels[] = { s_question, s_answer };
    for (int i = 0; i < 2; i++) {
        lv_obj_set_width(labels[i], 204);
        lv_label_set_long_mode(labels[i], LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_line_space(labels[i], 4, 0);
    }

    s_hint = px_label(s_scr, &pixel_font_8, PX_TEXT, "TAHAN OK: CAKAP\nTAHAN DOWN: SEMBANG BARU");
    lv_obj_set_width(s_hint, 208);
    lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(s_hint, 6, 0);
    lv_obj_set_pos(s_hint, 16, 288);

    ui_ai_set_text("", "");
    return s_scr;
}

void ui_ai_set_face(nex_face_t face) {
    if (!s_face || (int)face == s_face_now || face < 0 || face >= NEX_FACE_COUNT) return;
    s_face_now = (int)face;
    lv_image_set_src(s_face, &nex_frames[face]);
}

void ui_ai_set_state(const char *text, uint32_t color) {
    if (!s_scr) return;
    lv_label_set_text(s_state, text);
    lv_obj_set_style_text_color(s_state, lv_color_hex(color), 0);
    px_box_set_colors(s_state_box, color, PX_BG);
    px_box_set_colors(s_face_box, color, PX_BG);
}

void ui_ai_set_bars(const uint8_t levels[UI_AI_BARS], uint32_t color) {
    if (!s_scr) return;
    for (int i = 0; i < BARS; i++) {
        int32_t h = 2 + (int32_t)levels[i] * (BAR_MAX_H - 2) / 100;
        if (h > BAR_MAX_H) h = BAR_MAX_H;
        h &= ~1;                                 // even heights keep the pixel look
        if (h < 2) h = 2;
        lv_obj_set_y(s_bars[i], BAR_BOTTOM - h);
        lv_obj_set_height(s_bars[i], h);
        lv_obj_set_style_bg_color(s_bars[i], lv_color_hex(color), 0);
    }
}

void ui_ai_set_text(const char *question, const char *answer) {
    if (!s_scr) return;
    char q[AI_UI_Q_MAX + 8];
    snprintf(q, sizeof(q), "ANDA: %s", question && *question ? question : "...");
    lv_label_set_text(s_question, q);
    lv_label_set_text(s_answer, answer && *answer ? answer
        : "ASSALAMUALAIKUM! SAYA NEX AI. TANYA APA SAHAJA: WAKTU SOLAT, DOA, ILMU, ATAU SEKADAR BERSEMBANG.");
    lv_obj_update_layout(s_col);
    const int32_t visible = TEXT_BOX_H - 2 * TEXT_INSET;
    const int32_t h = lv_obj_get_height(s_col);
    s_scroll_max = h > visible ? h - visible : 0;
    ui_ai_set_scroll(0);
}

void ui_ai_set_scroll(int percent) {
    if (!s_scr) return;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    // Snap to whole text lines (12 px) so the pixel font never sits half-cut.
    int32_t off = s_scroll_max * percent / 100;
    off -= off % 12;
    lv_obj_set_y(s_col, TEXT_INSET - PX_BORDER - off);
}

void ui_ai_set_hint(const char *text) {
    if (!s_scr) return;
    lv_label_set_text(s_hint, text);
}
