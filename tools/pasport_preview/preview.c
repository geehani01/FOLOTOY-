// tools/pasport_preview/preview.c -- render Pasport Solat screens to PNG on the host.
//
// Uses the firmware's own UI code (main/app_pasport_solat/ui_*.c, theme, fonts,
// avatar) with LVGL compiled for the Mac, fed with the real SBH07 sample month.
// The device's rounded screen corners (radius 30) are masked in black.
//   ./build.sh   ->  build/preview/*.png  and  build/preview/semua.png
#include "lvgl.h"
#include "sample_data.h"
#include "solat_logic.h"
#include "theme_pixel.h"
#include "ui_screens.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define W 240
#define H 320
#define RADIUS 30

static uint16_t s_fb[W * H];
static uint16_t s_draw[W * H];
static uint32_t s_tick;

static uint32_t tick_cb(void) { return s_tick; }

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    const uint16_t *src = (const uint16_t *)px;
    const int32_t w = lv_area_get_width(a);
    for (int32_t y = a->y1; y <= a->y2; y++) {
        memcpy(&s_fb[y * W + a->x1], &src[(y - a->y1) * w], (size_t)w * 2);
    }
    lv_display_flush_ready(d);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    put32(hdr, len);
    memcpy(hdr + 4, type, 4);
    fwrite(hdr, 1, 8, f);
    if (len) fwrite(data, 1, len, f);
    uLong crc = crc32(0, (const Bytef *)type, 4);
    if (len) crc = crc32(crc, data, len);
    uint8_t c[4];
    put32(c, (uint32_t)crc);
    fwrite(c, 1, 4, f);
}

// RGB rows -> PNG (8-bit RGB, no interlace).
static int write_png(const char *path, const uint8_t *rgb, int w, int h) {
    const size_t raw_len = (size_t)h * (1 + (size_t)w * 3);
    uint8_t *raw = malloc(raw_len);
    uLongf zlen = compressBound(raw_len);
    uint8_t *z = malloc(zlen);
    if (!raw || !z) return -1;
    for (int y = 0; y < h; y++) {
        raw[y * (1 + w * 3)] = 0;
        memcpy(raw + y * (1 + w * 3) + 1, rgb + (size_t)y * w * 3, (size_t)w * 3);
    }
    compress2(z, &zlen, raw, raw_len, 9);
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    uint8_t ihdr[13];
    put32(ihdr, (uint32_t)w);
    put32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    chunk(f, "IHDR", ihdr, 13);
    chunk(f, "IDAT", z, (uint32_t)zlen);
    chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(raw);
    free(z);
    return 0;
}

static bool outside_corner(int x, int y) {
    const int cx = x < RADIUS ? RADIUS : (x >= W - RADIUS ? W - RADIUS - 1 : x);
    const int cy = y < RADIUS ? RADIUS : (y >= H - RADIUS ? H - RADIUS - 1 : y);
    const int dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy > RADIUS * RADIUS;
}

#define SHEET_GAP 12
#define SHEET_MAX 6
static uint8_t s_shots[SHEET_MAX][W * H * 3];
static int s_shot_count;

static void snap(const char *dir, const char *name, lv_obj_t *scr) {
    lv_screen_load(scr);
    for (int i = 0; i < 3; i++) {
        s_tick += 40;
        lv_timer_handler();
    }
    lv_refr_now(NULL);
    uint8_t *rgb = s_shots[s_shot_count < SHEET_MAX ? s_shot_count : SHEET_MAX - 1];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            const uint16_t c = s_fb[y * W + x];
            uint8_t *p = rgb + ((size_t)y * W + x) * 3;
            if (outside_corner(x, y)) { p[0] = p[1] = p[2] = 0; continue; }
            p[0] = (uint8_t)(((c >> 11) & 0x1F) * 255 / 31);
            p[1] = (uint8_t)(((c >> 5) & 0x3F) * 255 / 63);
            p[2] = (uint8_t)((c & 0x1F) * 255 / 31);
        }
    }
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.png", dir, name);
    if (write_png(path, rgb, W, H) == 0) printf("%s\n", path);
    if (s_shot_count < SHEET_MAX) s_shot_count++;
}

static void contact_sheet(const char *dir) {
    const int sw = s_shot_count * W + (s_shot_count + 1) * SHEET_GAP, sh = H + 2 * SHEET_GAP;
    uint8_t *sheet = malloc((size_t)sw * sh * 3);
    if (!sheet) return;
    for (int i = 0; i < sw * sh; i++) { sheet[i * 3] = 0x30; sheet[i * 3 + 1] = 0x30; sheet[i * 3 + 2] = 0x30; }
    for (int s = 0; s < s_shot_count; s++) {
        const int ox = SHEET_GAP + s * (W + SHEET_GAP);
        for (int y = 0; y < H; y++) {
            memcpy(sheet + ((size_t)(y + SHEET_GAP) * sw + ox) * 3, s_shots[s] + (size_t)y * W * 3, W * 3);
        }
    }
    char path[512];
    snprintf(path, sizeof(path), "%s/semua.png", dir);
    if (write_png(path, sheet, sw, sh) == 0) printf("%s\n", path);
    free(sheet);
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    lv_init();
    lv_tick_set_cb(tick_cb);
    lv_display_t *disp = lv_display_create(W, H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, s_draw, NULL, sizeof(s_draw), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);

    // The sample month (SBH07, Dec 2026) at the sample moment.
    const solat_month_t *m = &SAMPLE_MONTH;
    const int64_t now = solat_unix_from_civil(SAMPLE_START_YEAR, SAMPLE_START_MONTH, SAMPLE_START_DAY,
                                              SAMPLE_START_HOUR, SAMPLE_START_MINUTE, 0);
    const solat_next_t next = solat_find_next(m, now);
    char t[SOLAT_COUNT][8], cd[12], nt[8];
    const char *times[SOLAT_COUNT];
    const solat_day_t *day = &m->day[next.day_index];
    for (int i = 0; i < SOLAT_COUNT; i++) {
        solat_format_time12(day->times[i], t[i], sizeof(t[i]));
        times[i] = t[i];
    }
    solat_format_time12(next.time, nt, sizeof(nt));
    solat_format_countdown((int64_t)next.time - now, cd, sizeof(cd));
    solat_civil_t c;
    solat_civil_from_unix(day->times[SOLAT_ZOHOR], &c);
    char masihi[32], hijri[32];
    snprintf(masihi, sizeof(masihi), "%s %d %s %d", solat_weekday_name(c.wday), c.day,
             solat_month_name_short(c.month), c.year);
    snprintf(hijri, sizeof(hijri), "%d %s %dH", day->hijri_day, solat_hijri_month_name(day->hijri_month),
             day->hijri_year);

    lv_obj_t *pasport = ui_pasport_create();
    ui_pasport_set_zone("SBH07");
    ui_pasport_set_status(78, 3);
    ui_pasport_set_next(solat_name(next.id), nt);
    ui_pasport_set_countdown(cd, solat_is_warning((int64_t)next.time - now));
    ui_pasport_set_message("SEGERAK BERJAYA", false);
    snap(dir, "1_pasport", pasport);

    lv_obj_t *solat = ui_solat_create();
    ui_solat_set_header(masihi, hijri, "SBH07");
    ui_solat_set_times(times);
    ui_solat_set_next((int)next.id, false);
    snap(dir, "2_waktu_solat", solat);

    lv_obj_t *ai = ui_ai_create();
    ui_ai_set_face(NEX_FACE_CONNECT1);
    ui_ai_set_state("KOD AKTIF:\n482 913\nXIAOZHI.ME", PX_ACCENT2);
    ui_ai_set_text("", "Peranti baru! Buka xiaozhi.me, pilih ejen anda, tekan Tambah Peranti "
                       "dan masukkan kod 482 913.");
    snap(dir, "3a_tanya_gee_kod", ai);
    const uint8_t mic[UI_AI_BARS] = { 10, 35, 70, 55, 90, 40, 65, 80, 30, 15 };
    ui_ai_set_face(NEX_FACE_LISTEN);
    ui_ai_set_state("MENDENGAR...\nLEPAS OK\nBILA SIAP", PX_WARN);
    ui_ai_set_bars(mic, PX_WARN);
    ui_ai_set_text("", "");
    snap(dir, "3b_tanya_gee_dengar", ai);
    const uint8_t talk[UI_AI_BARS] = { 40, 60, 30, 75, 50, 85, 45, 70, 25, 55 };
    ui_ai_set_face(NEX_FACE_SPEAK1);
    ui_ai_set_state("NEX AI\nBERCAKAP\nOK: CELAH", PX_ACCENT);
    ui_ai_set_bars(talk, PX_ACCENT);
    ui_ai_set_text("Apa itu lubang hitam?",
                   "Lubang hitam ialah kawasan di angkasa yang graviti sangat kuat sehingga "
                   "cahaya pun tidak dapat keluar. Ia terbentuk apabila bintang besar runtuh.");
    snap(dir, "3c_tanya_gee_jawab", ai);

    lv_obj_t *tetapan = ui_tetapan_create();
    ui_tetapan_view_t tv = {
        .cursor = -1, .volume = 70, .brightness = 80, .auto_off = "30 SAAT", .sound = true,
        .zone = "SBH07", .zone_state = "SABAH",
        .zone_area = "KOTA KINABALU, RANAU, KOTA BELUD, TUARAN, PENAMPANG, PAPAR",
        .sync_short = "BERJAYA", .sync_when = "17 DIS 2026 3:10 PTG", .sync_status = "BERJAYA",
    };
    ui_tetapan_show(&tv);
    snap(dir, "4a_tetapan", tetapan);
    tv.cursor = TET_VOLUM;
    tv.editing = true;
    ui_tetapan_show(&tv);
    snap(dir, "4b_tetapan_volum", tetapan);
    tv.editing = false;
    tv.cursor = TET_TIDUR;
    ui_tetapan_show(&tv);
    snap(dir, "4c_tetapan_tidur", tetapan);
    tv.cursor = TET_ZON;
    tv.zone_mode = true;
    ui_tetapan_show(&tv);
    snap(dir, "4d_tetapan_zon", tetapan);

    contact_sheet(dir);
    return 0;
}
