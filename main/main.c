// main/main.c -- Pasport Solat (Fasa 4).
//
// Buttons
//   UP / DOWN click   previous / next screen
//                     (PASPORT -> WAKTU SOLAT -> TANYA GEE -> TETAPAN)
//   On TANYA GEE (xiaozhi.me voice agent): hold OK = talk, release = send;
//                 press OK while GEE speaks = interrupt; DOWN long = new chat
//   OK click          sync now (confirmed after 350 ms so a double press is not a sync)
//   OK double         silence: stop the beep now, or skip the next one
//   OK long           go to TETAPAN and choose a zone
//     zone mode: UP/DOWN change zone, OK confirm, OK long cancel
//   On TETAPAN: OK opens the menu (volume, brightness, screen auto-off, sound,
//     zone, sync, sleep). UP/DOWN choose, OK changes, OK long closes the menu.
//   DOWN long (TETAPAN)  sound on/off
//   UP held           release after 0.5 s: screen off; held 3 s or more: deep sleep
//                     (the hardware power button cuts power and cannot be read)
//   Screen turns off after the chosen idle time; any button while off only wakes it.
//   After SLEEP_AFTER_OFF_MS with the screen off the device deep-sleeps; a button or
//   the next prayer time (SLEEP_WAKE_LEAD_S early, so the beep is on time) wakes it.
//
// Data flow
//   boot: NVS -> restore clock if the RTC lost it -> load this month's data
//   missing data / untrusted clock / OK -> sync worker: Wi-Fi -> SNTP -> HTTPS -> NVS
//   Wi-Fi stays connected in the background (modem sleep) while the screen is on and
//   for 2 minutes after; otherwise it is off and the app runs fully offline.
//
// Threads
//   button callback (esp_timer task) -> enqueue only
//   sync worker + audio worker: blocking work, report through the queue / notifications
//   app task: one-second tick, input, sync results; LVGL only under bsp_lvgl_lock()
#include "bsp_audio.h"
#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_i2c.h"
#include "bsp_pins.h"
#include "key_guard.h"
#include "ps_audio.h"
#include "ps_storage.h"
#include "ps_sync.h"
#include "ps_xz.h"
#include "ps_wifi.h"
#include "solat_input.h"
#include "solat_logic.h"
#include "theme_pixel.h"
#include "ui_screens.h"
#include "zones.h"

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

static const char *TAG = "pasport_solat";

#define EVENT_QUEUE_DEPTH   16
#define BATTERY_PERIOD_S    30
#define CLOCK_SAVE_PERIOD_S (15 * 60)
#define MESSAGE_HOLD_S      6
#define SYNC_STACK          6144
#define BACKLIGHT_DIM       0        // screen fully off after the auto-off time
#define VOLUME_DEFAULT      70
#define BRIGHT_DEFAULT      100
#define SLEEP_AFTER_OFF_MS  (10 * 60 * 1000)   // screen off this long -> deep sleep
#define SLEEP_QUICK_MS      (60 * 1000)        // same, after a prayer-time wake-up
#define SLEEP_WAKE_LEAD_S   60                 // wake this early for a prayer time
#define WIFI_KEEP_AFTER_OFF_MS (2 * 60 * 1000)  // background Wi-Fi after the screen goes off
#define UP_SLEEP_HOLD_MS    3000               // UP held this long: deep sleep
#define KEY_GUARD_TIMEOUT_US (3 * 1000 * 1000)
#define SLEEP_MAGIC         0x534C5050u        // "SLPP": we went to sleep on purpose
#define RTC_TRUST_MAGIC     0x50534E54u      // "PSNT": SNTP succeeded this power cycle

typedef enum { SCREEN_PASPORT = 0, SCREEN_SOLAT, SCREEN_AI, SCREEN_TETAPAN, SCREEN_COUNT } screen_t;
typedef enum { EV_INPUT = 0, EV_SYNC_STEP, EV_SYNC_DONE, EV_SETTING } event_kind_t;

typedef struct {
    event_kind_t kind;
    bsp_btn_t btn;
    bsp_btn_ev_t event;
    int value;
} app_event_t;

static QueueHandle_t s_queue;
static lv_obj_t *s_screens[SCREEN_COUNT];
static screen_t s_screen = SCREEN_PASPORT;

static char s_zone[8];
static solat_month_t s_month;           // data in use (owned by the app task)
static bool s_have_month;
static bool s_clock_trusted;
// Survives esp_restart (not power loss): the RTC clock is still the SNTP one.
static RTC_NOINIT_ATTR uint32_t s_rtc_trust;

static bool s_sync_running;
static bool s_resync_after;                 // zone changed while a sync was running
static int64_t s_last_sync_attempt = -1;    // uptime seconds
static char s_sync_zone[8];                 // zone handed to the worker
static solat_month_t s_sync_have;           // snapshot handed to the worker
static bool s_sync_have_valid;
static ps_sync_output_t s_sync_out;         // written by the worker before EV_SYNC_DONE
static char s_last_result[32] = "-";
static bool s_last_result_warn;

static bool s_sound_on = true;
static bool s_audio_ok;
static bool s_skip_next_beep;
static int s_volume = VOLUME_DEFAULT;        // percent, saved in NVS
static int s_brightness = BRIGHT_DEFAULT;    // percent, saved in NVS
static int s_auto_off = SOLAT_AUTO_OFF_DEFAULT;
static int s_battery = -1;

// TETAPAN menu.
static int s_menu = -1;                      // selected row, -1 = closed
static bool s_editing;
static bool s_sleep_request;
static int64_t s_up_long_ms = -1;           // when UP became a long press

// Deep sleep.
static RTC_NOINIT_ATTR uint32_t s_sleep_mark;
static bool s_quick_sleep;                   // woke for a prayer time: sleep again soon
static key_guard_t s_key_guard;              // swallows the key that woke the device

static solat_ok_state_t s_ok;
static solat_idle_t s_idle;
static bool s_zone_mode;
static int s_zone_pick = -1;

static char s_message[64];
static bool s_message_warn;
static int64_t s_message_until;              // uptime seconds; 0 = sticky
static bool s_message_dirty = true;
static bool s_tetapan_dirty = true;

// Last values pushed to the UI, so only changed labels are redrawn.
static int s_shown_day = -2;
static int s_shown_next = -2;
static int s_shown_warning = -1;

static int64_t uptime_ms(void) { return esp_timer_get_time() / 1000; }
static int64_t uptime_s(void) { return esp_timer_get_time() / 1000000; }
static int64_t now_unix(void) { return (int64_t)time(NULL); }

static void set_message(const char *text, bool warn, int hold_s) {
    strlcpy(s_message, text ? text : "", sizeof(s_message));
    s_message_warn = warn;
    s_message_until = hold_s > 0 ? uptime_s() + hold_s : 0;
    s_message_dirty = true;
}

// ---- clock -------------------------------------------------------------------

static void clock_init(void) {
    const int64_t now = now_unix();
    if (solat_clock_plausible(now)) {
        s_clock_trusted = s_rtc_trust == RTC_TRUST_MAGIC;
        return;
    }
    s_rtc_trust = 0;
    const int64_t saved = ps_storage_get_clock();
    if (solat_clock_plausible(saved)) {
        const struct timeval tv = { .tv_sec = (time_t)saved, .tv_usec = 0 };
        settimeofday(&tv, NULL);
        ESP_LOGW(TAG, "clock restored from last saved time (may be behind)");
    }
    s_clock_trusted = false;
}

// ---- data ----------------------------------------------------------------------

// Make sure s_month holds the month needed now (from NVS); returns s_have_month.
static bool ensure_month(int64_t now) {
    if (!solat_clock_plausible(now)) {
        s_have_month = false;
        return false;
    }
    int y, m;
    solat_target_month(s_have_month ? &s_month : NULL, now, &y, &m);
    if (s_have_month && solat_month_matches(&s_month, s_zone, y, m)) return true;
    // Keep the current month while it still covers today (e.g. after the last
    // Isyak, until the next month arrives) -- but only for the same zone.
    const bool keep = s_have_month && strcmp(s_month.zone, s_zone) == 0 &&
                      solat_day_index(&s_month, now) >= 0;
    static solat_month_t loaded;
    if (ps_storage_load_month(s_zone, y, m, &loaded)) {
        s_month = loaded;
        s_have_month = true;
        s_shown_day = -2;
        ESP_LOGI(TAG, "loaded %s %04d-%02d from NVS", s_zone, y, m);
        return true;
    }
    if (!keep) {
        if (s_have_month) s_shown_day = -2;
        s_have_month = false;
    }
    return s_have_month;
}

// ---- sync worker ---------------------------------------------------------------

static void post(event_kind_t kind, int value) {
    const app_event_t ev = { .kind = kind, .value = value };
    (void)xQueueSend(s_queue, &ev, pdMS_TO_TICKS(100));
}

static void on_sync_step(ps_sync_step_t step) { post(EV_SYNC_STEP, (int)step); }

static void sync_task(void *arg) {
    (void)arg;
    ps_sync_run(s_sync_zone, s_sync_have_valid ? &s_sync_have : NULL, on_sync_step, &s_sync_out);
    post(EV_SYNC_DONE, (int)s_sync_out.result);
    vTaskDelete(NULL);
}

static void start_sync(void) {
    if (s_sync_running) return;
    s_last_sync_attempt = uptime_s();
    strlcpy(s_sync_zone, s_zone, sizeof(s_sync_zone));
    s_sync_have_valid = s_have_month && strcmp(s_month.zone, s_zone) == 0;
    if (s_sync_have_valid) s_sync_have = s_month;
    s_sync_running = true;
    if (xTaskCreate(sync_task, "ps_sync", SYNC_STACK, NULL, 4, NULL) != pdPASS) {
        s_sync_running = false;
        set_message("MEMORI TIDAK CUKUP.\nCUBA LAGI NANTI.", true, MESSAGE_HOLD_S);
    }
}

static void on_sync_step_event(ps_sync_step_t step) {
    static const char *const TEXT[] = {
        [PS_STEP_WIFI] = "MENYAMBUNG WI-FI...",
        [PS_STEP_TIME] = "MENYEGERAK JAM...",
        [PS_STEP_DOWNLOAD] = "MUAT TURUN WAKTU SOLAT...",
    };
    if ((unsigned)step < sizeof(TEXT) / sizeof(TEXT[0])) set_message(TEXT[step], false, 0);
}

static void set_last_result(const char *text, bool warn) {
    strlcpy(s_last_result, text, sizeof(s_last_result));
    s_last_result_warn = warn;
    s_tetapan_dirty = true;
}

static void on_sync_done(void) {
    s_sync_running = false;
    const ps_sync_output_t *out = &s_sync_out;
    if (out->time_synced) {
        s_clock_trusted = true;
        s_rtc_trust = RTC_TRUST_MAGIC;
        (void)ps_storage_set_clock(now_unix());
    }
    const char *fallback = s_have_month ? "GUNA DATA SIMPANAN." : "TIADA DATA SIMPANAN.";
    char msg[64];
    switch (out->result) {
    case PS_SYNC_OK: {
        const esp_err_t err = ps_storage_save_month(&out->month);
        if (err != ESP_OK) ESP_LOGW(TAG, "save failed: %s", esp_err_to_name(err));
        (void)ps_storage_set_last_sync(now_unix());
        if (strcmp(out->month.zone, s_zone) == 0) {
            s_have_month = false;             // reload: picks the month needed now
            ensure_month(now_unix());
            if (!s_have_month) {              // NVS failed: use the download directly
                s_month = out->month;
                s_have_month = true;
            }
            s_shown_day = -2;
        }
        set_message("SEGERAK BERJAYA", false, MESSAGE_HOLD_S);
        set_last_result("BERJAYA", false);
        break;
    }
    case PS_SYNC_NO_CONFIG:
        snprintf(msg, sizeof(msg), "WI-FI BELUM DITETAPKAN.\n%s", fallback);
        set_last_result("GAGAL: TIADA WI-FI", true);
        break;
    case PS_SYNC_WIFI_FAIL:
        snprintf(msg, sizeof(msg), "TIADA INTERNET.\n%s", fallback);
        set_last_result("GAGAL: TIADA INTERNET", true);
        break;
    case PS_SYNC_HTTP_FAIL:
        snprintf(msg, sizeof(msg), "PELAYAN TIDAK DAPAT\nDIHUBUNGI. %s",
                 s_have_month ? "GUNA SIMPANAN." : "CUBA LAGI.");
        set_last_result("GAGAL: PELAYAN", true);
        break;
    case PS_SYNC_BAD_DATA:
        snprintf(msg, sizeof(msg), "DATA PELAYAN ROSAK.\n%s", fallback);
        set_last_result("GAGAL: DATA ROSAK", true);
        break;
    case PS_SYNC_NO_CLOCK:
    default:
        snprintf(msg, sizeof(msg), "JAM BELUM DIKETAHUI.\nCUBA LAGI NANTI.");
        set_last_result("GAGAL: TIADA JAM", true);
        break;
    }
    if (out->result != PS_SYNC_OK) {
        ESP_LOGW(TAG, "sync result %d", (int)out->result);
        set_message(msg, true, MESSAGE_HOLD_S * 2);
    }
    if (s_resync_after) {
        s_resync_after = false;
        start_sync();
    }
}

// ---- UI refresh ----------------------------------------------------------------

static void show_day(int day_index) {
    if (!s_have_month || day_index < 0 || day_index >= s_month.days) {
        ui_solat_set_header("TARIKH --", "HIJRAH --", s_zone);
        ui_solat_set_times(NULL);
        return;
    }
    const solat_day_t *d = &s_month.day[day_index];
    solat_civil_t c;
    solat_civil_from_unix(d->times[SOLAT_ZOHOR], &c);
    char masihi[32], hijri[32];
    snprintf(masihi, sizeof(masihi), "%s %d %s %d", solat_weekday_name(c.wday), c.day,
             solat_month_name_short(c.month), c.year);
    solat_hijri_t h = { d->hijri_year, d->hijri_month, d->hijri_day };
    if (h.year == 0) h = solat_hijri_from_civil(c.year, c.month, c.day);   // fallback
    snprintf(hijri, sizeof(hijri), "%d %s %dH", h.day, solat_hijri_month_name(h.month), h.year);
    ui_solat_set_header(masihi, hijri, s_zone);

    char buf[SOLAT_COUNT][8];
    const char *times[SOLAT_COUNT];
    for (int i = 0; i < SOLAT_COUNT; i++) {
        solat_format_time12(d->times[i], buf[i], sizeof(buf[i]));
        times[i] = buf[i];
    }
    ui_solat_set_times(times);
}

static void show_tetapan(void) {
    const int z = s_zone_mode ? s_zone_pick : solat_zone_find(s_zone);
    char when[32] = "BELUM PERNAH";
    const int64_t last = ps_storage_get_last_sync();
    if (solat_clock_plausible(last)) {
        solat_civil_t c;
        solat_civil_from_unix(last, &c);
        char t[8];
        solat_format_time12((uint32_t)last, t, sizeof(t));
        snprintf(when, sizeof(when), "%d %s %d %s %s", c.day, solat_month_name_short(c.month),
                 c.year, t, c.hour < 12 ? "PG" : "PTG");
    }
    const bool warn = !s_sync_running && s_last_result_warn;
    const ui_tetapan_view_t v = {
        .cursor = s_zone_mode ? TET_ZON : s_menu,
        .editing = s_editing,
        .zone_mode = s_zone_mode,
        .volume = s_volume,
        .brightness = s_brightness,
        .auto_off = solat_auto_off_name(s_auto_off),
        .sound = s_sound_on,
        .zone = z >= 0 ? SOLAT_ZONES[z].code : s_zone,
        .zone_state = z >= 0 ? SOLAT_ZONES[z].state : "",
        .zone_area = z >= 0 ? SOLAT_ZONES[z].area : "",
        .sync_short = s_sync_running ? "SEDANG..." : warn ? "GAGAL"
                      : solat_clock_plausible(last) ? "BERJAYA" : "-",
        .sync_when = when,
        .sync_status = s_sync_running ? "SEDANG SEGERAK..." : s_last_result,
        .sync_warn = warn,
    };
    ui_tetapan_show(&v);
}

// Idle message when nothing more important is showing.
static void idle_message(int64_t now) {
    if (s_sync_running) return;
    if (s_message_until && uptime_s() < s_message_until) return;
    const char *text = "";
    bool warn = false;
    if (!solat_clock_plausible(now)) { text = "JAM BELUM DIKETAHUI.\nTEKAN OK UNTUK SEGERAK."; warn = true; }
    else if (!s_have_month) { text = "TIADA DATA BULAN INI.\nTEKAN OK UNTUK SEGERAK."; warn = true; }
    else if (!s_clock_trusted) { text = "MASA BELUM TEPAT"; warn = true; }
    if (strcmp(text, s_message) != 0 || warn != s_message_warn) set_message(text, warn, 0);
}

// Called once per second (and after events) with the LVGL lock held.
static void refresh(int64_t now) {
    const solat_month_t *m = s_have_month ? &s_month : NULL;
    const solat_next_t next = m ? solat_find_next(m, now) : (solat_next_t){ .found = false };
    const int64_t left = next.found ? (int64_t)next.time - now : -1;
    const bool warning = next.found && solat_is_warning(left);
    // The list shows the day of the next prayer: after Isyak it moves to tomorrow.
    const int day = next.found ? next.day_index : (m ? solat_day_index(m, now) : -1);
    const int next_key = next.found ? next.day_index * SOLAT_COUNT + (int)next.id : -1;

    if (day != s_shown_day) {
        show_day(day);
        s_shown_day = day;
        s_shown_next = -2;
    }
    if (next_key != s_shown_next || (int)warning != s_shown_warning) {
        if (next.found) {
            char t[8];
            solat_format_time12(next.time, t, sizeof(t));
            ui_pasport_set_next(solat_name(next.id), t);
        } else {
            ui_pasport_set_next(NULL, NULL);
        }
        ui_solat_set_next(next.found ? (int)next.id : -1, warning);
        s_shown_next = next_key;
    }
    // Only the countdown label changes every second.
    char cd[12];
    if (next.found) solat_format_countdown(left, cd, sizeof(cd));
    else snprintf(cd, sizeof(cd), "--:--:--");
    ui_pasport_set_countdown(cd, warning);
    s_shown_warning = warning;

    idle_message(now);
    if (s_message_dirty) {
        ui_pasport_set_message(s_message, s_message_warn);
        s_message_dirty = false;
    }
    if (s_tetapan_dirty) {
        show_tetapan();
        s_tetapan_dirty = false;
    }
}

// ---- TANYA GEE -----------------------------------------------------------------

static bool s_ai_dirty = true;
static uint32_t s_ai_seq;
static int s_ai_state_key = -1;
static uint8_t s_ai_bars[UI_AI_BARS];
static int64_t s_ai_bar_ms;
static int s_ai_tick;

// Prayer summary that the xiaozhi agent can read through the device's MCP tool.
static void update_ai_context(int64_t now) {
    if (!s_have_month || !solat_clock_plausible(now)) {
        ps_xz_set_context("Tiada data waktu solat pada peranti (belum segerak).");
        return;
    }
    const solat_next_t next = solat_find_next(&s_month, now);
    const int day = solat_day_index(&s_month, now);
    if (day < 0) {
        ps_xz_set_context("Tiada data waktu solat untuk hari ini.");
        return;
    }
    const solat_day_t *d = &s_month.day[day];
    solat_civil_t c;
    solat_civil_from_unix(now, &c);
    solat_hijri_t h = { d->hijri_year, d->hijri_month, d->hijri_day };
    if (h.year == 0) h = solat_hijri_from_civil(c.year, c.month, c.day);
    const int z = solat_zone_find(s_zone);
    char clock[8];
    solat_format_time12((uint32_t)now, clock, sizeof(clock));
    char ctx[480];
    int n = snprintf(ctx, sizeof(ctx),
                     "Zon JAKIM %s (%s: %s). %s %d %s %d / %d %s %dH. Jam sekarang %s %s. ",
                     s_zone, z >= 0 ? SOLAT_ZONES[z].state : "", z >= 0 ? SOLAT_ZONES[z].area : "",
                     solat_weekday_name(c.wday), c.day, solat_month_name_short(c.month), c.year,
                     h.day, solat_hijri_month_name(h.month), h.year, clock,
                     c.hour < 12 ? "pagi" : "petang/malam");
    for (int i = 0; i < SOLAT_COUNT && n > 0 && n < (int)sizeof(ctx); i++) {
        char t[8];
        solat_format_time12(d->times[i], t, sizeof(t));
        solat_civil_t tc;
        solat_civil_from_unix(d->times[i], &tc);
        n += snprintf(ctx + n, sizeof(ctx) - n, "%s %s %s%s", solat_name((solat_id_t)i), t,
                      tc.hour < 12 ? "pagi" : "petang", i + 1 < SOLAT_COUNT ? ", " : ". ");
    }
    if (next.found && n > 0 && n < (int)sizeof(ctx)) {
        char t[8], left[16];
        solat_format_time12(next.time, t, sizeof(t));
        solat_format_countdown((int64_t)next.time - now, left, sizeof(left));
        snprintf(ctx + n, sizeof(ctx) - n, "Seterusnya %s pada %s, lagi %s (jam:minit:saat).",
                 solat_name(next.id), t, left);
    }
    ps_xz_set_context(ctx);
}

static const char *ai_error_text(ps_xz_err_t err, const char **detail) {
    switch (err) {
    case PS_XZ_ERR_NO_WIFI_CONFIG:
        *detail = "Wi-Fi belum ditetapkan. Masukkan SSID dan kata laluan melalui idf.py "
                  "menuconfig (Pasport Solat), kemudian flash semula.";
        return "TIADA WI-FI\nSET DALAM\nMENUCONFIG";
    case PS_XZ_ERR_NO_WIFI:
        *detail = "Tidak dapat menyambung ke Wi-Fi. Semak nama dan kata laluan Wi-Fi (2.4 GHz).";
        return "WI-FI GAGAL\nCUBA LAGI\nSEBENTAR";
    case PS_XZ_ERR_CHECKIN:
        *detail = "Pelayan xiaozhi.me tidak dapat dihubungi. Semak internet, kemudian tahan OK.";
        return "XIAOZHI\nTIDAK DAPAT\nDIHUBUNGI";
    case PS_XZ_ERR_SERVER:
        *detail = "Sambungan ke ejen terputus. Tahan OK untuk cuba lagi.";
        return "SAMBUNGAN\nTERPUTUS\nTAHAN OK";
    case PS_XZ_ERR_AUDIO:
        *detail = "Audio sedang digunakan. Cuba lagi.";
        return "AUDIO SIBUK\nCUBA LAGI";
    case PS_XZ_ERR_TOO_SHORT:
        *detail = "Tahan OK sepanjang anda bercakap, kemudian lepaskan.";
        return "TERLALU\nSINGKAT\nTAHAN LAMA";
    case PS_XZ_ERR_NO_MEM:
        *detail = "Memori tidak cukup untuk ejen suara. Mulakan semula peranti.";
        return "MEMORI\nTIDAK CUKUP";
    case PS_XZ_ERR_NO_ANSWER:
        *detail = "Tiada jawapan daripada ejen. Tahan OK dan tanya sekali lagi.";
        return "TIADA\nJAWAPAN\nCUBA LAGI";
    default:
        *detail = "";
        return "RALAT";
    }
}

// Called about every 50 ms on the TANYA GEE screen, LVGL lock held.
static void refresh_ai(int64_t ms) {
    ps_xz_status_t st;
    ps_xz_get_status(&st);
    const bool tick = ms - s_ai_bar_ms >= 100;
    if (tick) {
        s_ai_bar_ms = ms;
        s_ai_tick++;
    }

    // State box.
    static const char *const dots[] = { "", ".", "..", "..." };
    char state[48];
    uint32_t color = PX_ACCENT;
    const char *detail = NULL;
    int key = (int)st.state * 16 + (int)st.err;
    switch (st.state) {
    case PS_XZ_OFF:
    case PS_XZ_CONNECTING:
        snprintf(state, sizeof(state), "MENYAMBUNG%s", dots[(s_ai_tick / 4) % 4]);
        color = PX_ACCENT2;
        key += 1000 * ((s_ai_tick / 4) % 4);
        break;
    case PS_XZ_ACTIVATING: {
        char code[16];
        xz_format_code(code, sizeof(code), st.code);
        snprintf(state, sizeof(state), "KOD AKTIF:\n%s\nXIAOZHI.ME", code[0] ? code : "------");
        color = PX_ACCENT2;
        break;
    }
    case PS_XZ_READY:
        snprintf(state, sizeof(state), "SEDIA!\nTAHAN OK\nUNTUK CAKAP");
        break;
    case PS_XZ_LISTENING:
        snprintf(state, sizeof(state), "MENDENGAR...\nLEPAS OK\nBILA SIAP");
        color = PX_WARN;
        break;
    case PS_XZ_THINKING:
        snprintf(state, sizeof(state), "BERFIKIR%s", dots[(s_ai_tick / 3) % 4]);
        color = PX_ACCENT2;
        key += 1000 * ((s_ai_tick / 3) % 4);
        break;
    case PS_XZ_SPEAKING:
        snprintf(state, sizeof(state), "NEX AI\nBERCAKAP\nOK: CELAH");
        break;
    case PS_XZ_ERROR:
    default:
        snprintf(state, sizeof(state), "%s", ai_error_text(st.err, &detail));
        color = PX_WARN;
        break;
    }
    // NEX AI robot: a pose for each state, changing every ~0.8-1.2 s.
    static const nex_face_t idle[] = { NEX_FACE_IDLE, NEX_FACE_IDLE, NEX_FACE_IDLE2 };
    static const nex_face_t think[] = { NEX_FACE_THINK1, NEX_FACE_THINK2 };
    static const nex_face_t speak[] = { NEX_FACE_SPEAK1, NEX_FACE_SPEAK2, NEX_FACE_SPEAK3 };
    static const nex_face_t connect[] = { NEX_FACE_CONNECT1, NEX_FACE_CONNECT2 };
    const uint32_t step = s_ai_tick / 8;                      // 100 ms ticks
    nex_face_t face;
    switch (st.state) {
    case PS_XZ_OFF:
    case PS_XZ_CONNECTING:
    case PS_XZ_ACTIVATING: face = connect[step % 2]; break;
    case PS_XZ_LISTENING:  face = NEX_FACE_LISTEN; break;
    case PS_XZ_THINKING:   face = think[step % 2]; break;
    case PS_XZ_SPEAKING:   face = speak[(s_ai_tick / 12) % 3]; break;
    case PS_XZ_READY:
        // A happy pose for the first answer-free moments, then a calm blink.
        face = st.answer[0] ? idle[(s_ai_tick / 10) % 3] : NEX_FACE_HAPPY;
        if (!st.answer[0] && (s_ai_tick / 20) % 2) face = idle[(s_ai_tick / 10) % 3];
        break;
    case PS_XZ_ERROR:
    default:               face = NEX_FACE_ERROR; break;
    }
    ui_ai_set_face(face);

    const bool state_changed = key != s_ai_state_key;
    if (s_ai_dirty || state_changed) {
        ui_ai_set_state(state, color);
        s_ai_state_key = key;
    }

    // Text box.
    if (s_ai_dirty || st.text_seq != s_ai_seq || state_changed) {
        s_ai_seq = st.text_seq;
        if (st.state == PS_XZ_ACTIVATING) {
            char code[16], text[200];
            xz_format_code(code, sizeof(code), st.code);
            snprintf(text, sizeof(text),
                     "Peranti baru! Buka xiaozhi.me, pilih ejen anda, tekan Tambah Peranti dan "
                     "masukkan kod %s.", code);
            ui_ai_set_text("", text);
        } else if (detail && *detail && !st.answer[0]) {
            ui_ai_set_text(st.question, detail);
        } else {
            ui_ai_set_text(st.question, st.answer);
        }
        // Newest words stay visible while GEE answers.
        ui_ai_set_scroll(st.state == PS_XZ_SPEAKING || st.state == PS_XZ_THINKING ||
                         st.state == PS_XZ_READY ? 100 : 0);
    }

    // Pixel waveform: a history of loudness, one bar per 100 ms.
    if (tick || s_ai_dirty) {
        memmove(s_ai_bars, s_ai_bars + 1, UI_AI_BARS - 1);
        uint8_t v = 0;
        if (st.state == PS_XZ_LISTENING || st.state == PS_XZ_SPEAKING) {
            v = (uint8_t)st.level;
        } else if (st.state == PS_XZ_THINKING || st.state == PS_XZ_CONNECTING) {
            v = (s_ai_tick % UI_AI_BARS) == 0 ? 60 : 0;      // a pulse that walks along
        }
        s_ai_bars[UI_AI_BARS - 1] = v;
        ui_ai_set_bars(s_ai_bars, color);
    }
    s_ai_dirty = false;
}

// ---- actions -------------------------------------------------------------------

static void go_screen(screen_t screen) {
    if (s_screen == SCREEN_AI && screen != SCREEN_AI) ps_xz_enable(false);
    if (screen == SCREEN_AI && s_screen != SCREEN_AI) {
        ps_xz_enable(true);
        s_ai_dirty = true;
    }
    s_screen = screen;
    lv_screen_load(s_screens[s_screen]);
    ESP_LOGI(TAG, "screen %d: free heap %u, largest %u", (int)screen,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

static void action_sync(void) {
    if (s_sync_running) {
        set_message("SEGERAK SEDANG BERJALAN...", false, MESSAGE_HOLD_S);
        return;
    }
    start_sync();
    s_tetapan_dirty = true;
}

static void action_silence(void) {
    if (ps_audio_playing()) {
        ps_audio_stop();
        set_message("BUNYI DIHENTIKAN", false, MESSAGE_HOLD_S);
    } else if (!s_sound_on) {
        set_message("BUNYI SUDAH DIMATIKAN", false, MESSAGE_HOLD_S);
    } else {
        s_skip_next_beep = !s_skip_next_beep;
        set_message(s_skip_next_beep ? "BEEP SETERUSNYA\nAKAN DISENYAPKAN"
                                     : "BEEP SETERUSNYA\nAKAN BERBUNYI", false, MESSAGE_HOLD_S);
    }
}

static void action_toggle_sound(void) {
    s_sound_on = !s_sound_on;
    (void)ps_storage_set_sound(s_sound_on);
    if (!s_sound_on) ps_audio_stop();
    s_tetapan_dirty = true;
}

// ---- settings ------------------------------------------------------------------

static void report_levels(void) { ps_xz_set_levels(s_volume, s_brightness, s_battery); }

static void set_volume(int v, bool preview) {
    s_volume = solat_level_clamp(v);
    ps_audio_set_volume(s_volume);
    (void)ps_storage_set_u8("vol", (uint8_t)s_volume);
    if (preview && s_audio_ok) ps_audio_beep();   // hear the new level
    report_levels();
    s_tetapan_dirty = true;
}

static void set_brightness(int v) {
    s_brightness = solat_level_clamp(v);
    if (!s_idle.dimmed) bsp_display_backlight((uint8_t)s_brightness);
    (void)ps_storage_set_u8("bright", (uint8_t)s_brightness);
    report_levels();
    s_tetapan_dirty = true;
}

static void set_auto_off(int choice) {
    s_auto_off = choice;
    solat_idle_set_timeout(&s_idle, solat_auto_off_ms(choice));
    (void)ps_storage_set_u8("autooff", (uint8_t)choice);
    s_tetapan_dirty = true;
}

// Voice worker task: only store the volume (the next speech uses it) and enqueue.
static void on_voice_setting(ps_xz_setting_t what, int value) {
    if (what == PS_XZ_SET_VOLUME) ps_audio_set_volume(solat_level_clamp(value));
    const app_event_t ev = { .kind = EV_SETTING, .btn = (bsp_btn_t)what, .value = value };
    (void)xQueueSend(s_queue, &ev, pdMS_TO_TICKS(100));
}

static void on_setting_event(const app_event_t *ev) {
    if ((ps_xz_setting_t)ev->btn == PS_XZ_SET_VOLUME) set_volume(ev->value, false);
    else set_brightness(ev->value);
}

static void zone_mode_enter(void);

static void menu_close(void) {
    s_menu = -1;
    s_editing = false;
    s_tetapan_dirty = true;
}

static void menu_activate(void) {
    switch (s_menu) {
    case TET_VOLUM:
    case TET_CERAH:
    case TET_SKRIN:
        s_editing = true;
        break;
    case TET_BUNYI:
        action_toggle_sound();
        break;
    case TET_ZON:
        zone_mode_enter();
        break;
    case TET_SEGERAK:
        action_sync();
        break;
    case TET_TIDUR:
        s_sleep_request = true;
        break;
    default:
        break;
    }
    s_tetapan_dirty = true;
}

static void menu_input(bsp_btn_t btn, bsp_btn_ev_t ev) {
    if (ev != BSP_BTN_CLICK && ev != BSP_BTN_LONG) return;
    ESP_LOGI(TAG, "menu: key %d ev %d row %d edit %d", (int)btn, (int)ev, s_menu, s_editing);
    const int dir = btn == BSP_BTN_UP ? 1 : btn == BSP_BTN_DOWN ? -1 : 0;
    if (s_editing) {
        if (btn == BSP_BTN_OK) s_editing = false;
        else if (ev == BSP_BTN_CLICK && s_menu == TET_VOLUM) set_volume(solat_level_step(s_volume, dir), true);
        else if (ev == BSP_BTN_CLICK && s_menu == TET_CERAH) set_brightness(solat_level_step(s_brightness, dir));
        else if (ev == BSP_BTN_CLICK && s_menu == TET_SKRIN) set_auto_off(solat_auto_off_step(s_auto_off, dir));
        s_tetapan_dirty = true;
        return;
    }
    if (btn == BSP_BTN_OK) {
        if (ev == BSP_BTN_LONG) menu_close();
        else menu_activate();
    } else if (ev == BSP_BTN_CLICK) {
        s_menu = (s_menu - dir + TET_COUNT) % TET_COUNT;     // UP moves the cursor up
        s_tetapan_dirty = true;
    }
}

static void zone_mode_enter(void) {
    s_zone_mode = true;
    s_zone_pick = solat_zone_find(s_zone);
    if (s_zone_pick < 0) s_zone_pick = 0;
    go_screen(SCREEN_TETAPAN);
    s_tetapan_dirty = true;
}

static void zone_mode_confirm(void) {
    s_zone_mode = false;
    s_tetapan_dirty = true;
    const char *code = SOLAT_ZONES[s_zone_pick].code;
    if (strcmp(code, s_zone) == 0) return;
    strlcpy(s_zone, code, sizeof(s_zone));
    (void)ps_storage_set_zone(s_zone);
    ui_pasport_set_zone(s_zone);
    ESP_LOGI(TAG, "zone -> %s", s_zone);
    s_have_month = false;
    s_shown_day = -2;
    if (!ensure_month(now_unix())) {
        if (s_sync_running) s_resync_after = true;
        else start_sync();
    }
}

static void handle_input(const app_event_t *in) {
    const int64_t ms = uptime_ms();
    const bsp_btn_ev_t ev = in->event;

    // UP held: screen off, or deep sleep when held for 3 s. Decided on release.
    if (in->btn == BSP_BTN_UP && ev == BSP_BTN_LONG) {
        s_up_long_ms = ms;
        return;
    }
    if (in->btn == BSP_BTN_UP && ev == BSP_BTN_RELEASE && s_up_long_ms >= 0) {
        const int64_t held = ms - s_up_long_ms + BSP_BTN_LONG_PRESS_MS;
        s_up_long_ms = -1;
        ESP_LOGI(TAG, "UP held %lld ms", (long long)held);
        if (held >= UP_SLEEP_HOLD_MS) {
            s_sleep_request = true;
        } else {
            s_editing = false;
            solat_idle_force_off(&s_idle, ms);
            bsp_display_backlight(BACKLIGHT_DIM);
        }
        return;
    }

    if (s_zone_mode) {
        if (ev == BSP_BTN_CLICK && in->btn == BSP_BTN_UP) {
            s_zone_pick = solat_zone_step(s_zone_pick, -1);
            s_tetapan_dirty = true;
        } else if (ev == BSP_BTN_CLICK && in->btn == BSP_BTN_DOWN) {
            s_zone_pick = solat_zone_step(s_zone_pick, 1);
            s_tetapan_dirty = true;
        } else if (ev == BSP_BTN_CLICK && in->btn == BSP_BTN_OK) {
            zone_mode_confirm();
        } else if (ev == BSP_BTN_LONG && in->btn == BSP_BTN_OK) {
            s_zone_mode = false;                  // cancel
            s_tetapan_dirty = true;
        }
        return;
    }

    if (s_screen == SCREEN_AI) {
        if (in->btn == BSP_BTN_OK) {
            if (ev == BSP_BTN_PRESS) ps_xz_talk_begin();
            else if (ev == BSP_BTN_RELEASE) ps_xz_talk_end();
            return;                               // click/double/long mean nothing here
        }
        if (in->btn == BSP_BTN_DOWN && ev == BSP_BTN_LONG) {
            ps_xz_new_chat();
            return;
        }
    }

    if (s_screen == SCREEN_TETAPAN) {
        if (s_menu >= 0) {
            menu_input(in->btn, ev);
            return;
        }
        if (in->btn == BSP_BTN_OK && ev == BSP_BTN_CLICK) {    // open the menu
            solat_ok_cancel(&s_ok);
            s_menu = 0;
            s_tetapan_dirty = true;
            return;
        }
        if (in->btn == BSP_BTN_OK && ev == BSP_BTN_DOUBLE) return;
    }

    switch (in->btn) {
    case BSP_BTN_UP:
        if (ev == BSP_BTN_CLICK) go_screen((screen_t)((s_screen + SCREEN_COUNT - 1) % SCREEN_COUNT));
        break;
    case BSP_BTN_DOWN:
        if (ev == BSP_BTN_CLICK) go_screen((screen_t)((s_screen + 1) % SCREEN_COUNT));
        else if (ev == BSP_BTN_LONG && s_screen == SCREEN_TETAPAN) action_toggle_sound();
        break;
    case BSP_BTN_OK:
        if (ev == BSP_BTN_CLICK) {
            if (solat_ok_on_click(&s_ok, ms) == SOLAT_OK_DOUBLE) action_silence();
        } else if (ev == BSP_BTN_DOUBLE) {
            if (solat_ok_on_double(&s_ok) == SOLAT_OK_DOUBLE) action_silence();
        } else if (ev == BSP_BTN_LONG) {
            solat_ok_cancel(&s_ok);
            zone_mode_enter();
        }
        break;
    default:
        break;
    }
}

// Beep (and wake the screen) when a prayer time starts.
static void check_prayer_entry(int64_t prev_now, int64_t now) {
    if (!s_have_month || prev_now < 0) return;
    const int id = solat_entered(&s_month, prev_now, now);
    if (id < 0 || !solat_is_waktu((solat_id_t)id)) return;
    char msg[40];
    snprintf(msg, sizeof(msg), "MASUK WAKTU %s", solat_name((solat_id_t)id));
    set_message(msg, false, 60);
    if (solat_idle_wake(&s_idle, uptime_ms())) bsp_display_backlight((uint8_t)s_brightness);
    if (!s_sound_on || !s_audio_ok) return;
    if (s_skip_next_beep) {
        s_skip_next_beep = false;
        return;
    }
    ps_audio_beep();
}

// ---- deep sleep ------------------------------------------------------------------

// Seconds until we should wake for the next prayer beep; 0 = no timer, -1 = too close.
static int64_t prayer_wake_seconds(int64_t now) {
    if (!s_have_month || !s_sound_on || !s_audio_ok || !solat_clock_plausible(now)) return 0;
    solat_next_t n = solat_find_next(&s_month, now);
    if (n.found && !solat_is_waktu(n.id)) n = solat_find_next(&s_month, (int64_t)n.time + 1);
    return n.found ? solat_sleep_seconds((int64_t)n.time, now, SLEEP_WAKE_LEAD_S) : 0;
}

static bool sleep_allowed(void) {
    ps_xz_status_t st;
    ps_xz_get_status(&st);
    return !s_sync_running && st.state == PS_XZ_OFF && s_screen != SCREEN_AI &&
           !ps_audio_playing() && !ps_wifi_connected() && !s_zone_mode;
}

// Turns everything off and deep-sleeps. Returns only if sleep is not possible now.
static void enter_deep_sleep(bool manual) {
    const int64_t now = now_unix();
    const int64_t secs = prayer_wake_seconds(now);
    ps_wifi_keep(false);                      // the background connection goes first
    if (secs < 0 || !sleep_allowed()) {
        if (manual) set_message(secs < 0 ? "WAKTU SOLAT HAMPIR.\nTIDUR SELEPAS AZAN."
                                         : "PERANTI SIBUK.\nCUBA LAGI SEBENTAR.", true,
                                MESSAGE_HOLD_S);
        return;
    }
    const int mv = bsp_button_read_mv();
    if (mv >= 0 && mv < BSP_BTN_MV_RELEASED_MIN) return;      // a key is held: not now
    if (!ps_audio_lock(2000)) return;                         // nobody may use the codec now
    if (!bsp_lvgl_lock(1000)) {
        ps_audio_unlock();
        return;
    }
    // From here on the path is terminal: deep sleep or restart. Locks stay held.
    ESP_LOGI(TAG, "deep sleep (%s); wake on key%s%lld s", manual ? "manual" : "idle",
             secs > 0 ? " or in " : "", (long long)(secs > 0 ? secs : 0));
    bsp_display_backlight(0);
    if (solat_clock_plausible(now)) (void)ps_storage_set_clock(now);
    int level = 0;
    esp_err_t err = bsp_button_prepare_deep_sleep(&level);
    if (err == ESP_OK && level == 0) err = ESP_ERR_INVALID_STATE;   // would wake at once
    if (err == ESP_OK) {
        err = esp_deep_sleep_enable_gpio_wakeup(1ULL << BSP_BTN_GPIO, ESP_GPIO_WAKEUP_GPIO_LOW);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "key wake not armed (%s); restarting instead", esp_err_to_name(err));
        esp_restart();
    }
    if (secs > 0) esp_sleep_enable_timer_wakeup((uint64_t)secs * 1000000ULL);
    s_sleep_mark = SLEEP_MAGIC;
    // Peripheral shutdown order from docs/reference/.../deep-sleep-peripheral-power-off.md.
    if (bsp_battery_sleep() != ESP_OK) ESP_LOGW(TAG, "gauge sleep failed");
    if (bsp_audio_sleep() != ESP_OK) ESP_LOGW(TAG, "codec sleep failed");
    (void)bsp_audio_prepare_deep_sleep();
    (void)bsp_i2c_prepare_deep_sleep();
    (void)bsp_display_prepare_deep_sleep();
    esp_deep_sleep_start();
    esp_restart();                                            // not reached
}

// ---- app task ------------------------------------------------------------------

static void app_task(void *arg) {
    (void)arg;
    int64_t last_second = -1;
    int64_t prev_now = -1;
    int64_t next_clock_save = uptime_s() + CLOCK_SAVE_PERIOD_S;
    int battery_countdown = 0;
    int wifi_shown = -1;                    // bars on screen; -1 forces a redraw
    int wifi_bars = 0;
    int last_soc = -1;
    app_event_t ev;
    for (;;) {
        bool redraw = false;
        if (xQueueReceive(s_queue, &ev, pdMS_TO_TICKS(50)) == pdTRUE) {
            // Screen off after 30 s: any button (OK included) turns it back on, and that
            // press does nothing else. Checked before the LVGL lock so a busy redraw can
            // never swallow the wake-up.
            bool woke = false;
            if (ev.kind == EV_INPUT &&
                solat_idle_on_button(&s_idle, ev.event == BSP_BTN_RELEASE, uptime_ms())) {
                bsp_display_backlight((uint8_t)s_brightness);
                woke = true;
            }
            if (ev.kind == EV_INPUT && !woke) {
                if (bsp_lvgl_lock(1000)) {          // input may switch screens
                    handle_input(&ev);
                    bsp_lvgl_unlock();
                } else {
                    ESP_LOGW(TAG, "button %d dropped: display busy", (int)ev.btn);
                }
            }
            if (ev.kind == EV_SYNC_STEP) on_sync_step_event((ps_sync_step_t)ev.value);
            else if (ev.kind == EV_SYNC_DONE) on_sync_done();
            else if (ev.kind == EV_SETTING) on_setting_event(&ev);
            if (ev.kind == EV_INPUT) s_quick_sleep = false;   // someone is using it
            redraw = true;
        }
        if (s_sleep_request) {                      // TIDUR SEKARANG (LVGL lock not held)
            s_sleep_request = false;
            enter_deep_sleep(true);
        }
        const int64_t ms = uptime_ms();
        if (solat_ok_poll(&s_ok, ms) == SOLAT_OK_SINGLE) {
            action_sync();
            redraw = true;
        }
        if (ps_xz_busy()) {
            if (solat_idle_wake(&s_idle, ms)) bsp_display_backlight((uint8_t)s_brightness);
        } else if (solat_idle_poll(&s_idle, ms)) {
            bsp_display_backlight(BACKLIGHT_DIM);
            if (s_editing) s_editing = false;
        } else if (solat_idle_off_ms(&s_idle, ms) >=
                   (s_quick_sleep ? SLEEP_QUICK_MS : SLEEP_AFTER_OFF_MS)) {
            enter_deep_sleep(false);
            solat_idle_wake(&s_idle, ms);           // could not sleep: wait a full round
            s_idle.dimmed = true;
            bsp_display_backlight(BACKLIGHT_DIM);
        }
        if (s_screen == SCREEN_AI && bsp_lvgl_lock(100)) {
            refresh_ai(ms);
            bsp_lvgl_unlock();
        }

        const int64_t now = now_unix();
        if (now == last_second && !redraw) continue;
        if (now != last_second) {
            last_second = now;
            check_prayer_entry(prev_now, now);
            prev_now = now;
            if (now % 30 == 0 || s_screen == SCREEN_AI) update_ai_context(now);

            // Data upkeep (NVS reads; the worker only uses its own snapshot).
            if (!s_sync_running) {
                const bool have = ensure_month(now);
                // Sync when data is missing, or once the clock is only a restored guess.
                // Not on TANYA GEE: two TLS sessions at once do not fit in RAM.
                if (s_screen != SCREEN_AI &&
                    solat_auto_sync_due(have && s_clock_trusted, uptime_s(), s_last_sync_attempt)) {
                    start_sync();
                    s_tetapan_dirty = true;
                }
            }
            // Background Wi-Fi while the screen is on and for 2 minutes after it goes
            // off; never after a prayer-time wake-up (that one only beeps).
            const bool keep = !s_quick_sleep &&
                              (!s_idle.dimmed ||
                               solat_idle_off_ms(&s_idle, uptime_ms()) < WIFI_KEEP_AFTER_OFF_MS);
            ps_wifi_keep(keep);
            wifi_bars = solat_wifi_bars(ps_wifi_rssi());
            if (uptime_s() >= next_clock_save) {
                if (solat_clock_plausible(now)) (void)ps_storage_set_clock(now);
                next_clock_save = uptime_s() + CLOCK_SAVE_PERIOD_S;
            }
            if (--battery_countdown <= 0) {
                last_soc = bsp_battery_soc();     // I2C read: outside the LVGL lock
                s_battery = last_soc;
                report_levels();
                battery_countdown = BATTERY_PERIOD_S;
                wifi_shown = -1;                  // force a redraw
            }
        }
        if (!bsp_lvgl_lock(200)) continue;
        refresh(now);
        if (wifi_shown != wifi_bars) {
            ui_pasport_set_status(last_soc, wifi_bars);
            wifi_shown = wifi_bars;
            s_tetapan_dirty = true;
        }
        bsp_lvgl_unlock();
    }
}

// Runs on the shared esp_timer task: enqueue only, never block.
static void on_key(bsp_btn_t btn, bsp_btn_ev_t ev, void *user) {
    (void)user;
    // The key that woke the device from deep sleep must not also act.
    if (key_guard_consume(&s_key_guard, ev == BSP_BTN_RELEASE, esp_timer_get_time())) return;
    if (!s_queue) return;
    const app_event_t e = { .kind = EV_INPUT, .btn = btn, .event = ev };
    (void)xQueueSend(s_queue, &e, 0);
}

void app_main(void) {
    const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    const bool from_sleep = s_sleep_mark == SLEEP_MAGIC;
    s_sleep_mark = 0;
    const bool timer_wake = from_sleep && cause == ESP_SLEEP_WAKEUP_TIMER;
    if (from_sleep && cause == ESP_SLEEP_WAKEUP_GPIO) {
        key_guard_arm(&s_key_guard, esp_timer_get_time(), KEY_GUARD_TIMEOUT_US);
    }
    ESP_LOGI(TAG, "Pasport Solat bermula (wake cause %d%s)", (int)cause,
             from_sleep ? ", from deep sleep" : "");
    ps_storage_init();
    ps_wifi_init();
    if (!ps_xz_init()) ESP_LOGE(TAG, "voice agent unavailable");
    ps_storage_get_zone(s_zone, sizeof(s_zone), CONFIG_PS_ZONE_DEFAULT);
    if (solat_zone_find(s_zone) < 0) strlcpy(s_zone, "SBH07", sizeof(s_zone));
    s_sound_on = ps_storage_get_sound();
    s_volume = solat_level_clamp(ps_storage_get_u8("vol", VOLUME_DEFAULT));
    s_brightness = solat_level_clamp(ps_storage_get_u8("bright", BRIGHT_DEFAULT));
    s_auto_off = ps_storage_get_u8("autooff", SOLAT_AUTO_OFF_DEFAULT);
    if (s_auto_off >= SOLAT_AUTO_OFF_COUNT) s_auto_off = SOLAT_AUTO_OFF_DEFAULT;
    ps_audio_set_volume(s_volume);
    ps_xz_set_setting_handler(on_voice_setting);
    report_levels();
    clock_init();
    ensure_month(now_unix());
    ESP_LOGI(TAG, "zone=%s data=%d clock_trusted=%d sound=%d", s_zone, s_have_month,
             s_clock_trusted, s_sound_on);

    bsp_i2c_init();
    if (bsp_display_init() != ESP_OK || !bsp_lvgl_init()) {
        ESP_LOGE(TAG, "display/LVGL init failed; cannot continue");
        return;
    }
    if (!timer_wake) bsp_display_backlight((uint8_t)s_brightness);
    if (bsp_battery_init() != ESP_OK) ESP_LOGW(TAG, "battery gauge unavailable");
    s_audio_ok = ps_audio_init() == ESP_OK;
    solat_idle_init(&s_idle, uptime_ms());
    solat_idle_set_timeout(&s_idle, solat_auto_off_ms(s_auto_off));
    if (timer_wake) {                    // woke for a prayer beep: keep the screen dark
        s_idle.dimmed = true;
        s_quick_sleep = true;
    }

    if (!bsp_lvgl_lock(1000)) return;
    s_screens[SCREEN_PASPORT] = ui_pasport_create();
    s_screens[SCREEN_SOLAT] = ui_solat_create();
    s_screens[SCREEN_AI] = ui_ai_create();
    s_screens[SCREEN_TETAPAN] = ui_tetapan_create();
    ui_pasport_set_zone(s_zone);
    ui_pasport_set_status(-1, 0);
    refresh(now_unix());
    lv_screen_load(s_screens[SCREEN_PASPORT]);
    bsp_lvgl_unlock();

    s_queue = xQueueCreate(EVENT_QUEUE_DEPTH, sizeof(app_event_t));
    if (!s_queue || xTaskCreate(app_task, "ps_app", 5120, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "cannot create app task");
        return;
    }
    const esp_err_t err = bsp_button_init(on_key, NULL);
    if (err != ESP_OK) ESP_LOGE(TAG, "button init failed: %s", esp_err_to_name(err));
    if (s_key_guard.armed) {             // key already released before the driver started?
        const int mv = bsp_button_read_mv();
        key_guard_sync_released(&s_key_guard, mv >= BSP_BTN_MV_RELEASED_MIN);
    }
    ESP_LOGI(TAG, "sedia");
}
