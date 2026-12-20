// main/app_pasport_solat/ps_xz.c -- see ps_xz.h.
//
// Threads
//   app task      -> ps_xz_* requests (flags + task notification, never blocks)
//   ws task       -> ws_event(): reassembles frames, queues them (rx queue)
//   ps_xz worker  -> check-in, WebSocket, microphone + Opus encode, decode + speaker
//
// Memory (ESP32-C3, no PSRAM): the worker (26 KB stack: libopus needs it), the
// Opus states and the TLS session exist only while the screen is in use.
#include "ps_xz.h"

#include "bsp_audio.h"
#include "ps_audio.h"
#include "ps_wifi.h"

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_opus_dec.h"
#include "esp_opus_enc.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sdkconfig.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ps_xz";

#define TASK_STACK        (26 * 1024) // Opus encode measured ~23.6 KB on the C3
#define TASK_PRIO         4
#define WS_TASK_STACK     6144
#define WIFI_TIMEOUT_MS   15000
#define LINGER_MS         15000      // keep Wi-Fi briefly after leaving the screen
#define IDLE_CLOSE_MS     120000     // close the WebSocket when unused
#define HELLO_TIMEOUT_MS  10000
#define ANSWER_TIMEOUT_MS 30000
#define SPEECH_GAP_MS     8000       // no audio for this long while speaking: done
#define ACTIVATE_MAX_MS   (10 * 60 * 1000)
#define FRAME_MS          60
#define BLOCK_SAMPLES     320        // 20 ms at 16 kHz
#define FRAME_SAMPLES     960        // 60 ms at 16 kHz
#define DEC_MAX_SAMPLES   960        // one 60 ms frame at 16 kHz (the server sends 60 ms)
#define MAX_RECORD_MS     20000
#define MIN_RECORD_MS     400
#define RX_DEPTH          48
#define RX_MAX            4096       // largest WebSocket message kept
#define HTTP_RESP_MAX     4096
#define NVS_NS            "xz"

#define EVB_CONNECTED (1u << 0)
#define EVB_CLOSED    (1u << 1)

enum { RX_TEXT = 1, RX_BIN = 2, RX_CLOSED = 9 };

typedef struct {
    uint16_t len;
    uint8_t kind;
    uint8_t data[];          // text is NUL-terminated
} rx_msg_t;

// ---- shared state ----------------------------------------------------------------
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static ps_xz_status_t s_status;
static char s_context[480];
static ps_xz_setting_cb_t s_setting_cb;   // volume / brightness asked for by voice
static volatile int s_lv_volume = -1, s_lv_bright = -1, s_lv_battery = -1;

static volatile bool s_enabled;
static volatile bool s_held;          // OK is down
static volatile bool s_begin;         // a press waits to be served
static volatile bool s_cancel;        // stop speaking / listening now
static volatile bool s_reset;         // new conversation

// ---- worker-owned state ----------------------------------------------------------
static char s_mac[18];
static char s_uuid[37];
static char s_ws_url[160];
static char s_ws_token[512];
static bool s_checked_in;             // check-in done this power cycle
static char s_session[XZ_SESSION_MAX];

static esp_websocket_client_handle_t s_ws;
static EventGroupHandle_t s_ev;
static QueueHandle_t s_rx;
static volatile bool s_auth_failed;
static xz_reasm_t s_reasm;
static uint8_t s_reasm_buf[RX_MAX];

static void *s_enc;
static void *s_dec;
static int s_enc_out_size;
static uint8_t *s_enc_out;
static bool s_playing;                // holds the codec (ps_audio_lock)
static bool s_drop_speech;            // after an interrupt: ignore the old answer
static int64_t s_last_audio_ms;
static int64_t s_activity_ms;

static int16_t s_pcm[DEC_MAX_SAMPLES];

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ---- status helpers ----------------------------------------------------------------

static void set_state(ps_xz_state_t st, ps_xz_err_t err) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_status.state = st;
    s_status.err = err;
    if (st != PS_XZ_LISTENING && st != PS_XZ_SPEAKING) s_status.level = 0;
    xSemaphoreGive(s_lock);
}

static ps_xz_state_t get_state(void) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const ps_xz_state_t st = s_status.state;
    xSemaphoreGive(s_lock);
    return st;
}

static void set_level(int level) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_status.level = level;
    xSemaphoreGive(s_lock);
}

static void set_question(const char *raw) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    xz_sanitize(s_status.question, sizeof(s_status.question), raw);
    s_status.answer[0] = '\0';
    s_status.text_seq++;
    xSemaphoreGive(s_lock);
}

static void add_answer(const char *raw) {
    char clean[XZ_A_MAX];
    xz_sanitize(clean, sizeof(clean), raw);
    if (!clean[0]) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    xz_append_answer(s_status.answer, sizeof(s_status.answer), clean);
    s_status.text_seq++;
    xSemaphoreGive(s_lock);
}

static void set_texts(const char *question, const char *answer) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    xz_sanitize(s_status.question, sizeof(s_status.question), question);
    xz_sanitize(s_status.answer, sizeof(s_status.answer), answer);
    s_status.text_seq++;
    xSemaphoreGive(s_lock);
}

static void set_code(const char *code) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    xz_copy_id(s_status.code, sizeof(s_status.code), code);
    s_status.text_seq++;
    xSemaphoreGive(s_lock);
}

static void set_emotion(const char *emotion) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    xz_copy_id(s_status.emotion, sizeof(s_status.emotion), emotion);
    xSemaphoreGive(s_lock);
}

// ---- identity ------------------------------------------------------------------------

static void identity_load(void) {
    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    xz_format_mac(s_mac, mac);

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        uint8_t rnd[16];
        esp_fill_random(rnd, sizeof(rnd));
        xz_format_uuid(s_uuid, rnd);         // works for this boot only
        return;
    }
    size_t len = sizeof(s_uuid);
    if (nvs_get_str(h, "uuid", s_uuid, &len) != ESP_OK || !xz_uuid_valid(s_uuid)) {
        uint8_t rnd[16];
        esp_fill_random(rnd, sizeof(rnd));
        xz_format_uuid(s_uuid, rnd);
        if (nvs_set_str(h, "uuid", s_uuid) == ESP_OK) (void)nvs_commit(h);
    }
    nvs_close(h);
}

// ---- check-in (OTA endpoint) and activation ----------------------------------------

static void user_agent(char *out, size_t cap) {
    const esp_app_desc_t *app = esp_app_get_description();
    snprintf(out, cap, "ai-passport/%s", app->version);
}

// POST body to url; response body (NUL-terminated) into resp. Returns the HTTP
// status, or -1 when the server could not be reached.
static int http_post(const char *url, const char *body, char *resp, size_t cap) {
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 10000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 1024,
        .buffer_size_tx = 1024,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return -1;
    char ua[64];
    user_agent(ua, sizeof(ua));
    esp_http_client_set_header(c, "Device-Id", s_mac);
    esp_http_client_set_header(c, "Client-Id", s_uuid);
    esp_http_client_set_header(c, "User-Agent", ua);
    esp_http_client_set_header(c, "Accept-Language", "en-US");
    esp_http_client_set_header(c, "Activation-Version", "1");
    esp_http_client_set_header(c, "Content-Type", "application/json");
    const int len = (int)strlen(body);
    int status = -1;
    if (esp_http_client_open(c, len) == ESP_OK &&
        esp_http_client_write(c, body, len) == len) {
        (void)esp_http_client_fetch_headers(c);
        status = esp_http_client_get_status_code(c);
        size_t got = 0;
        while (resp && got + 1 < cap) {
            const int n = esp_http_client_read(c, resp + got, (int)(cap - 1 - got));
            if (n <= 0) break;
            got += (size_t)n;
        }
        if (resp) resp[got] = '\0';
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return status;
}

static void checkin_body(char *out, size_t cap) {
    const esp_app_desc_t *app = esp_app_get_description();
    char sha[65] = "";
    esp_app_get_elf_sha256(sha, sizeof(sha));
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    snprintf(out, cap,
             "{\"version\":2,\"language\":\"en-US\",\"flash_size\":8388608,"
             "\"minimum_free_heap_size\":\"%u\",\"mac_address\":\"%s\",\"uuid\":\"%s\","
             "\"chip_model_name\":\"esp32c3\",\"chip_info\":{\"model\":%d,\"cores\":%d,"
             "\"revision\":%d,\"features\":%u},\"application\":{\"name\":\"xiaozhi\","
             "\"version\":\"%s\",\"compile_time\":\"%s %s\",\"idf_version\":\"%s\","
             "\"elf_sha256\":\"%s\"},\"partition_table\":[],\"ota\":{\"label\":\"factory\"},"
             "\"display\":{\"monochrome\":false,\"width\":240,\"height\":320},"
             "\"board\":{\"type\":\"ai-passport\",\"name\":\"ai-passport\",\"mac\":\"%s\"}}",
             (unsigned)esp_get_minimum_free_heap_size(), s_mac, s_uuid, (int)chip.model,
             (int)chip.cores, (int)chip.revision, (unsigned)chip.features, app->version,
             app->date, app->time, app->idf_ver, sha, s_mac);
}

typedef enum { CHECKIN_FAIL, CHECKIN_READY, CHECKIN_CODE } checkin_t;

static const char *json_str(const cJSON *obj, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

// One check-in. On CHECKIN_CODE *has_challenge tells whether /activate must be polled.
static checkin_t checkin_once(bool *has_challenge) {
    char *body = malloc(1024);
    char *resp = malloc(HTTP_RESP_MAX);
    checkin_t result = CHECKIN_FAIL;
    *has_challenge = false;
    if (!body || !resp) goto done;
    checkin_body(body, 1024);
    const int status = http_post(CONFIG_PS_XZ_OTA_URL, body, resp, HTTP_RESP_MAX);
    if (status != 200) {
        ESP_LOGW(TAG, "check-in HTTP %d", status);
        goto done;
    }
    cJSON *root = cJSON_Parse(resp);
    if (!root) {
        ESP_LOGW(TAG, "check-in: bad JSON");
        goto done;
    }
    const cJSON *ws = cJSON_GetObjectItemCaseSensitive(root, "websocket");
    const char *url = json_str(ws, "url");
    const char *token = json_str(ws, "token");
    strlcpy(s_ws_url, url ? url : CONFIG_PS_XZ_WS_URL, sizeof(s_ws_url));
    strlcpy(s_ws_token, token ? token : "", sizeof(s_ws_token));

    const cJSON *act = cJSON_GetObjectItemCaseSensitive(root, "activation");
    const char *code = json_str(act, "code");
    if (cJSON_IsObject(act) && (code || json_str(act, "challenge"))) {
        set_code(code ? code : "");
        *has_challenge = json_str(act, "challenge") != NULL;
        result = CHECKIN_CODE;
    } else {
        set_code("");
        result = CHECKIN_READY;
    }
    cJSON_Delete(root);
done:
    free(body);
    free(resp);
    return result;
}

static void activate_url(char *out, size_t cap) {
    const char *base = CONFIG_PS_XZ_OTA_URL;
    const size_t n = strlen(base);
    snprintf(out, cap, "%s%sactivate", base, (n && base[n - 1] == '/') ? "" : "/");
}

// Waits (polling) until the code is entered at xiaozhi.me. Returns true when the
// device is bound; false when the user left the screen or it timed out.
static bool wait_activation(bool has_challenge) {
    const int64_t start = now_ms();
    char url[192];
    activate_url(url, sizeof(url));
    set_state(PS_XZ_ACTIVATING, PS_XZ_ERR_NONE);
    ESP_LOGI(TAG, "activation code shown; waiting for xiaozhi.me");
    while (s_enabled && now_ms() - start < ACTIVATE_MAX_MS) {
        int wait_ms = 5000;
        if (has_challenge) {
            const int st = http_post(url, "{}", NULL, 0);
            if (st == 200) return true;
            wait_ms = st == 202 ? 3000 : 10000;
        } else {
            bool challenge = false;
            const checkin_t r = checkin_once(&challenge);
            if (r == CHECKIN_READY) return true;
            has_challenge = challenge;
        }
        xTaskNotifyWait(0, UINT32_MAX, NULL, pdMS_TO_TICKS(wait_ms));
    }
    return false;
}

static bool checkin(void) {
    for (int attempt = 0; attempt < 3 && s_enabled; attempt++) {
        bool challenge = false;
        const checkin_t r = checkin_once(&challenge);
        if (r == CHECKIN_READY) {
            s_checked_in = true;
            return true;
        }
        if (r == CHECKIN_CODE) {
            if (!wait_activation(challenge)) return false;
            continue;                        // bound: check in again for the address
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
    return false;
}

// ---- WebSocket ---------------------------------------------------------------------------

static void rx_push(uint8_t kind, const uint8_t *data, size_t len, TickType_t wait) {
    if (!s_rx) return;
    rx_msg_t *m = malloc(sizeof(rx_msg_t) + len + 1);
    if (!m) return;
    m->kind = kind;
    m->len = (uint16_t)len;
    if (len) memcpy(m->data, data, len);
    m->data[len] = '\0';
    if (xQueueSend(s_rx, &m, wait) != pdTRUE) free(m);
}

// Runs on the WebSocket client task.
static void ws_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    (void)base;
    const esp_websocket_event_data_t *d = data;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED:
        xEventGroupSetBits(s_ev, EVB_CONNECTED);
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_CLOSED:
        if (d && d->error_handle.esp_ws_handshake_status_code == 401) s_auth_failed = true;
        if (!(xEventGroupGetBits(s_ev) & EVB_CLOSED)) {
            xEventGroupSetBits(s_ev, EVB_CLOSED);
            rx_push(RX_CLOSED, NULL, 0, pdMS_TO_TICKS(100));
        }
        break;
    case WEBSOCKET_EVENT_DATA:
        if (!d || (d->op_code != 0x1 && d->op_code != 0x2)) break;   // ping/pong/close
        if (xz_reasm_feed(&s_reasm, d->op_code, (size_t)d->payload_len,
                          (size_t)d->payload_offset, (const uint8_t *)d->data_ptr,
                          (size_t)d->data_len) == 1) {
            const bool text = s_reasm.opcode == 0x1;
            // Speech frames wait a little (back-pressure); text must not be lost.
            rx_push(text ? RX_TEXT : RX_BIN, s_reasm.buf, s_reasm.len,
                    pdMS_TO_TICKS(text ? 2000 : 600));
        }
        break;
    default:
        break;
    }
}

static void rx_flush(void) {
    rx_msg_t *m;
    while (s_rx && xQueueReceive(s_rx, &m, 0) == pdTRUE) free(m);
}

static bool ws_send_text(const char *text) {
    if (!s_ws || !esp_websocket_client_is_connected(s_ws)) return false;
    return esp_websocket_client_send_text(s_ws, text, (int)strlen(text), pdMS_TO_TICKS(3000)) >= 0;
}

static void codec_close(void) {
    if (s_enc) esp_opus_enc_close(s_enc);
    if (s_dec) esp_opus_dec_close(s_dec);
    s_enc = s_dec = NULL;
    free(s_enc_out);
    s_enc_out = NULL;
}

static void log_heap(const char *where) {
    ESP_LOGI(TAG, "%s: free %u, largest %u, min %u", where, (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
             (unsigned)esp_get_minimum_free_heap_size());
}

static bool codec_open(int downlink_frame_ms) {
    codec_close();
    log_heap("before Opus");
    esp_opus_enc_config_t ec = ESP_OPUS_ENC_CONFIG_DEFAULT();
    ec.sample_rate = ESP_AUDIO_SAMPLE_RATE_16K;
    ec.channel = ESP_AUDIO_MONO;
    ec.bits_per_sample = ESP_AUDIO_BIT16;
    ec.bitrate = ESP_OPUS_BITRATE_AUTO;
    ec.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS;
    ec.application_mode = ESP_OPUS_ENC_APPLICATION_VOIP;
    ec.complexity = 0;                       // the C3 is slow; speech still sounds fine
    ec.enable_fec = false;
    ec.enable_dtx = false;
    ec.enable_vbr = true;
    if (esp_opus_enc_open(&ec, sizeof(ec), &s_enc) != ESP_AUDIO_ERR_OK) {
        s_enc = NULL;
        return false;
    }
    int in_size = 0;
    if (esp_opus_enc_get_frame_size(s_enc, &in_size, &s_enc_out_size) != ESP_AUDIO_ERR_OK ||
        in_size != FRAME_SAMPLES * 2 || s_enc_out_size <= 0) {
        ESP_LOGE(TAG, "unexpected Opus frame size %d", in_size);
        codec_close();
        return false;
    }
    s_enc_out = malloc((size_t)s_enc_out_size);
    log_heap("after encoder");

    esp_opus_dec_cfg_t dc = ESP_OPUS_DEC_CONFIG_DEFAULT();
    dc.sample_rate = 16000;                  // Opus decodes any stream at our codec rate
    dc.channel = 1;
    dc.frame_duration = downlink_frame_ms <= 20   ? ESP_OPUS_DEC_FRAME_DURATION_20_MS
                        : downlink_frame_ms <= 40 ? ESP_OPUS_DEC_FRAME_DURATION_40_MS
                                                  : ESP_OPUS_DEC_FRAME_DURATION_60_MS;
    dc.self_delimited = false;
    if (!s_enc_out || esp_opus_dec_open(&dc, sizeof(dc), &s_dec) != ESP_AUDIO_ERR_OK) {
        s_dec = NULL;
        log_heap("decoder failed");
        codec_close();
        return false;
    }
    return true;
}

static void speech_stop(void) {
    if (!s_playing) return;
    memset(s_pcm, 0, BLOCK_SAMPLES * sizeof(int16_t));
    (void)bsp_audio_write(s_pcm, BLOCK_SAMPLES * sizeof(int16_t));   // settle the output
    bsp_audio_set_volume((uint8_t)ps_audio_volume());
    ps_audio_unlock();
    s_playing = false;
    set_level(0);
}

static void ws_close(void) {
    speech_stop();
    if (s_ws) {
        if (esp_websocket_client_is_connected(s_ws)) {
            (void)esp_websocket_client_close(s_ws, pdMS_TO_TICKS(1000));
        }
        esp_websocket_client_destroy(s_ws);
        s_ws = NULL;
    }
    rx_flush();
    codec_close();
    s_session[0] = '\0';
}

static void handle_mcp(const cJSON *payload);

// Handles one text message. Returns true for the server hello.
static bool handle_text(const char *text, int *downlink_frame_ms) {
    cJSON *root = cJSON_Parse(text);
    if (!root) return false;
    bool hello = false;
    const char *type = json_str(root, "type");
    if (!type) {
        // ignore
    } else if (!strcmp(type, "hello")) {
        const char *sid = json_str(root, "session_id");
        if (sid) xz_copy_id(s_session, sizeof(s_session), sid);
        const cJSON *ap = cJSON_GetObjectItemCaseSensitive(root, "audio_params");
        const cJSON *fd = cJSON_GetObjectItemCaseSensitive(ap, "frame_duration");
        if (downlink_frame_ms && cJSON_IsNumber(fd)) *downlink_frame_ms = fd->valueint;
        hello = true;
    } else if (!strcmp(type, "stt")) {
        const char *t = json_str(root, "text");
        if (t) set_question(t);
        s_drop_speech = false;               // the new question is being answered
    } else if (!strcmp(type, "llm")) {
        const char *e = json_str(root, "emotion");
        if (e) set_emotion(e);
    } else if (!strcmp(type, "tts")) {
        const char *st = json_str(root, "state");
        if (!st) {
            // ignore
        } else if (!strcmp(st, "sentence_start") && !s_drop_speech) {
            const char *t = json_str(root, "text");
            if (t) add_answer(t);
        } else if (!strcmp(st, "stop")) {
            if (s_drop_speech) {
                s_drop_speech = false;
            } else if (get_state() == PS_XZ_SPEAKING || get_state() == PS_XZ_THINKING) {
                speech_stop();
                set_state(PS_XZ_READY, PS_XZ_ERR_NONE);
            }
        } else if (!strcmp(st, "start") && !s_drop_speech &&
                   get_state() == PS_XZ_THINKING) {
            s_last_audio_ms = now_ms();
        }
    } else if (!strcmp(type, "alert")) {
        const char *m = json_str(root, "message");
        if (m) set_texts("", m);
    } else if (!strcmp(type, "mcp")) {
        handle_mcp(cJSON_GetObjectItemCaseSensitive(root, "payload"));
    }
    cJSON_Delete(root);
    s_activity_ms = now_ms();
    return hello;
}

// Decodes and plays one Opus packet of the answer.
static void handle_speech(const uint8_t *data, size_t len) {
    const ps_xz_state_t st = get_state();
    if (s_drop_speech || s_cancel || (st != PS_XZ_THINKING && st != PS_XZ_SPEAKING)) return;
    if (!s_dec) return;
    if (!s_playing) {
        ps_audio_stop();                     // a prayer beep gives way to the answer
        if (!ps_audio_lock(2000)) return;
        bsp_audio_set_volume((uint8_t)ps_audio_volume());
        s_playing = true;
        set_state(PS_XZ_SPEAKING, PS_XZ_ERR_NONE);
    }
    esp_audio_dec_in_raw_t raw = { .buffer = (uint8_t *)data, .len = (uint32_t)len };
    esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)s_pcm, .len = sizeof(s_pcm) };
    esp_audio_dec_info_t info;
    if (esp_opus_dec_decode(s_dec, &raw, &out, &info) != ESP_AUDIO_ERR_OK) return;
    const size_t samples = out.decoded_size / sizeof(int16_t);
    if (!samples) return;
    set_level(xz_level(s_pcm, samples));
    (void)bsp_audio_write(s_pcm, samples * sizeof(int16_t));
    s_last_audio_ms = now_ms();
    s_activity_ms = s_last_audio_ms;
}

// Processes queued messages for up to wait_ms. Returns false when the socket closed.
static bool pump(uint32_t wait_ms) {
    rx_msg_t *m;
    if (xQueueReceive(s_rx, &m, pdMS_TO_TICKS(wait_ms)) != pdTRUE) return true;
    bool alive = true;
    do {
        if (m->kind == RX_TEXT) (void)handle_text((const char *)m->data, NULL);
        else if (m->kind == RX_BIN) handle_speech(m->data, m->len);
        else alive = false;
        free(m);
    } while (alive && !s_cancel && xQueueReceive(s_rx, &m, 0) == pdTRUE);
    return alive;
}

static bool ws_open(void) {
    if (!s_ev) s_ev = xEventGroupCreate();
    if (!s_rx) s_rx = xQueueCreate(RX_DEPTH, sizeof(rx_msg_t *));
    if (!s_ev || !s_rx) return false;
    xEventGroupClearBits(s_ev, EVB_CONNECTED | EVB_CLOSED);
    rx_flush();
    xz_reasm_init(&s_reasm, s_reasm_buf, sizeof(s_reasm_buf));
    s_auth_failed = false;

    char auth[sizeof(s_ws_token) + 16];
    xz_auth_value(auth, sizeof(auth), s_ws_token);
    char *headers = malloc(sizeof(auth) + 160);
    if (!headers) return false;
    int n = 0;
    if (auth[0]) n += snprintf(headers + n, sizeof(auth) + 160 - n, "Authorization: %s\r\n", auth);
    snprintf(headers + n, sizeof(auth) + 160 - n,
             "Protocol-Version: 1\r\nDevice-Id: %s\r\nClient-Id: %s\r\n", s_mac, s_uuid);

    const esp_websocket_client_config_t cfg = {
        .uri = s_ws_url,
        .headers = headers,
        .buffer_size = 1024,                 // larger messages are reassembled
        .task_stack = WS_TASK_STACK,
        .task_prio = 5,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .network_timeout_ms = 10000,
        .disable_auto_reconnect = true,
        .ping_interval_sec = 20,
        .pingpong_timeout_sec = 60,
    };
    // Opus first, while the heap is still in large pieces: the decoder needs one
    // ~18 KB block and the TLS handshake would otherwise split the heap.
    if (!codec_open(FRAME_MS)) {
        free(headers);
        ESP_LOGW(TAG, "Opus codec: out of memory");
        codec_close();
        return false;
    }
    s_ws = esp_websocket_client_init(&cfg);
    free(headers);                           // the client keeps its own copy
    if (!s_ws) return false;
    esp_websocket_register_events(s_ws, WEBSOCKET_EVENT_ANY, ws_event, NULL);
    if (esp_websocket_client_start(s_ws) != ESP_OK) {
        ws_close();
        return false;
    }
    const EventBits_t bits = xEventGroupWaitBits(s_ev, EVB_CONNECTED | EVB_CLOSED, pdFALSE,
                                                 pdFALSE, pdMS_TO_TICKS(HELLO_TIMEOUT_MS));
    if (!(bits & EVB_CONNECTED) || (bits & EVB_CLOSED)) {
        ESP_LOGW(TAG, "WebSocket connect failed%s", s_auth_failed ? " (401)" : "");
        ws_close();
        return false;
    }
    char hello[256];
    if (xz_hello_json(hello, sizeof(hello), FRAME_MS) < 0 || !ws_send_text(hello)) {
        ws_close();
        return false;
    }
    // Wait for the server hello.
    int downlink_ms = FRAME_MS;
    const int64_t until = now_ms() + HELLO_TIMEOUT_MS;
    bool got_hello = false;
    while (!got_hello && now_ms() < until) {
        rx_msg_t *m;
        if (xQueueReceive(s_rx, &m, pdMS_TO_TICKS(200)) != pdTRUE) continue;
        if (m->kind == RX_TEXT) got_hello = handle_text((const char *)m->data, &downlink_ms);
        const bool closed = m->kind == RX_CLOSED;
        free(m);
        if (closed) break;
    }
    (void)downlink_ms;                       // the decoder handles any 60 ms stream
    if (!got_hello) {
        ESP_LOGW(TAG, "no server hello");
        ws_close();
        return false;
    }
    s_activity_ms = now_ms();
    ESP_LOGI(TAG, "connected; free heap %u", (unsigned)esp_get_free_heap_size());
    return true;
}

// ---- MCP: one tool that reads the prayer times on the device ----------------------

#define MCP_TOOL        "self.pasport.waktu_solat"
#define MCP_TOOL_STATUS "self.get_device_status"
#define MCP_TOOL_VOLUME "self.audio_speaker.set_volume"
#define MCP_TOOL_BRIGHT "self.screen.set_brightness"

static void mcp_reply(const cJSON *id, cJSON *result, int err_code, const char *err_msg) {
    cJSON *msg = cJSON_CreateObject();
    cJSON_AddStringToObject(msg, "session_id", s_session);
    cJSON_AddStringToObject(msg, "type", "mcp");
    cJSON *payload = cJSON_AddObjectToObject(msg, "payload");
    cJSON_AddStringToObject(payload, "jsonrpc", "2.0");
    cJSON_AddItemToObject(payload, "id", cJSON_Duplicate(id, true));
    if (result) {
        cJSON_AddItemToObject(payload, "result", result);
    } else {
        cJSON *e = cJSON_AddObjectToObject(payload, "error");
        cJSON_AddNumberToObject(e, "code", err_code);
        cJSON_AddStringToObject(e, "message", err_msg);
    }
    char *text = cJSON_PrintUnformatted(msg);
    if (text) {
        (void)ws_send_text(text);
        cJSON_free(text);
    }
    cJSON_Delete(msg);
}

// Adds one tool. prop: name of a single integer argument 0..100, or NULL.
static void mcp_add_tool(cJSON *tools, const char *name, const char *desc, const char *prop,
                         const char *prop_desc) {
    cJSON *t = cJSON_CreateObject();
    cJSON_AddStringToObject(t, "name", name);
    cJSON_AddStringToObject(t, "description", desc);
    cJSON *schema = cJSON_AddObjectToObject(t, "inputSchema");
    cJSON_AddStringToObject(schema, "type", "object");
    cJSON *props = cJSON_AddObjectToObject(schema, "properties");
    if (prop) {
        cJSON *p = cJSON_AddObjectToObject(props, prop);
        cJSON_AddStringToObject(p, "type", "integer");
        cJSON_AddNumberToObject(p, "minimum", 0);
        cJSON_AddNumberToObject(p, "maximum", 100);
        cJSON_AddStringToObject(p, "description", prop_desc);
        cJSON *req = cJSON_AddArrayToObject(schema, "required");
        cJSON_AddItemToArray(req, cJSON_CreateString(prop));
    }
    cJSON_AddItemToArray(tools, t);
}

static void mcp_reply_text(const cJSON *id, const char *text) {
    cJSON *r = cJSON_CreateObject();
    cJSON *content = cJSON_AddArrayToObject(r, "content");
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "type", "text");
    cJSON_AddStringToObject(item, "text", text);
    cJSON_AddItemToArray(content, item);
    cJSON_AddBoolToObject(r, "isError", false);
    mcp_reply(id, r, 0, NULL);
}

// Reads an integer argument 0..100; false when missing.
static bool mcp_int_arg(const cJSON *params, const char *key, int *out) {
    const cJSON *args = cJSON_GetObjectItemCaseSensitive(params, "arguments");
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(args, key);
    if (!cJSON_IsNumber(v)) return false;
    int x = (int)v->valuedouble;
    *out = x < 0 ? 0 : x > 100 ? 100 : x;
    return true;
}

static void handle_mcp(const cJSON *payload) {
    const char *method = json_str(payload, "method");
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(payload, "id");
    if (!method || !id) return;              // responses and notifications need no reply
    const cJSON *params = cJSON_GetObjectItemCaseSensitive(payload, "params");
    if (!strcmp(method, "initialize")) {
        cJSON *r = cJSON_CreateObject();
        const char *ver = json_str(params, "protocolVersion");
        cJSON_AddStringToObject(r, "protocolVersion", ver ? ver : "2024-11-05");
        cJSON *caps = cJSON_AddObjectToObject(r, "capabilities");
        cJSON_AddObjectToObject(caps, "tools");
        cJSON *info = cJSON_AddObjectToObject(r, "serverInfo");
        cJSON_AddStringToObject(info, "name", "pasport-solat");
        cJSON_AddStringToObject(info, "version", "1.1.0");
        mcp_reply(id, r, 0, NULL);
    } else if (!strcmp(method, "tools/list")) {
        cJSON *r = cJSON_CreateObject();
        cJSON *tools = cJSON_AddArrayToObject(r, "tools");
        mcp_add_tool(tools, MCP_TOOL,
            "Waktu solat rasmi JAKIM hari ini yang tersimpan pada peranti pengguna: zon, "
            "tarikh Masihi dan Hijrah, jam sekarang, Subuh hingga Isyak dan waktu seterusnya. "
            "Today's official Malaysian prayer times stored on the user's device.",
            NULL, NULL);
        mcp_add_tool(tools, MCP_TOOL_STATUS,
            "Status peranti sekarang: volum pembesar suara (%), kecerahan skrin (%) dan "
            "baki bateri (%). Guna sebelum menaikkan atau menurunkan volum/kecerahan. "
            "Current speaker volume, screen brightness and battery level.",
            NULL, NULL);
        mcp_add_tool(tools, MCP_TOOL_VOLUME,
            "Tetapkan volum pembesar suara peranti (10-100). Set the device speaker volume.",
            "volume", "Volum 10 hingga 100 (%)");
        mcp_add_tool(tools, MCP_TOOL_BRIGHT,
            "Tetapkan kecerahan skrin peranti (10-100). Set the device screen brightness.",
            "brightness", "Kecerahan 10 hingga 100 (%)");
        mcp_reply(id, r, 0, NULL);
    } else if (!strcmp(method, "tools/call")) {
        const char *name = json_str(params, "name");
        char text[sizeof(s_context)];
        int v;
        if (name && !strcmp(name, MCP_TOOL)) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            strlcpy(text, s_context[0] ? s_context : "Tiada data waktu solat pada peranti.",
                    sizeof(text));
            xSemaphoreGive(s_lock);
            mcp_reply_text(id, text);
        } else if (name && !strcmp(name, MCP_TOOL_STATUS)) {
            snprintf(text, sizeof(text), "{\"volume\":%d,\"brightness\":%d,\"battery\":%d}",
                     s_lv_volume, s_lv_bright, s_lv_battery);
            mcp_reply_text(id, text);
        } else if (name && (!strcmp(name, MCP_TOOL_VOLUME) || !strcmp(name, MCP_TOOL_BRIGHT))) {
            const bool vol = !strcmp(name, MCP_TOOL_VOLUME);
            if (!mcp_int_arg(params, vol ? "volume" : "brightness", &v)) {
                mcp_reply(id, NULL, -32602, "missing value");
                return;
            }
            if (v < 10) v = 10;
            if (vol) s_lv_volume = v;
            else s_lv_bright = v;
            if (s_setting_cb) s_setting_cb(vol ? PS_XZ_SET_VOLUME : PS_XZ_SET_BRIGHTNESS, v);
            if (vol && s_playing) bsp_audio_set_volume((uint8_t)v);   // we hold the codec
            ESP_LOGI(TAG, "voice set %s -> %d", vol ? "volume" : "brightness", v);
            snprintf(text, sizeof(text), "%s kini %d%%.", vol ? "Volum" : "Kecerahan skrin", v);
            mcp_reply_text(id, text);
        } else {
            mcp_reply(id, NULL, -32602, "unknown tool");
        }
    } else if (!strcmp(method, "ping")) {
        mcp_reply(id, cJSON_CreateObject(), 0, NULL);
    } else {
        mcp_reply(id, NULL, -32601, "method not found");
    }
}

// ---- one push-to-talk turn -----------------------------------------------------------

static void interrupt_answer(void) {
    char msg[128];
    if (xz_abort_json(msg, sizeof(msg), s_session) > 0) (void)ws_send_text(msg);
    speech_stop();
    // Speech already queued belongs to the old answer.
    rx_msg_t *m;
    while (xQueueReceive(s_rx, &m, 0) == pdTRUE) {
        if (m->kind == RX_TEXT) (void)handle_text((const char *)m->data, NULL);
        free(m);
    }
    s_drop_speech = true;
}

static void talk(void) {
    s_cancel = false;
    const ps_xz_state_t before = get_state();
    if (before == PS_XZ_SPEAKING || before == PS_XZ_THINKING) interrupt_answer();

    if (!s_ws || !esp_websocket_client_is_connected(s_ws)) {
        ws_close();
        set_state(PS_XZ_CONNECTING, PS_XZ_ERR_NONE);
        if (!ws_open()) {
            if (s_auth_failed) s_checked_in = false;   // token expired: check in again
            set_state(PS_XZ_ERROR, PS_XZ_ERR_SERVER);
            return;
        }
    }
    ESP_LOGI(TAG, "worker stack left %u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    if (!s_held) {                           // released while connecting
        set_state(PS_XZ_READY, PS_XZ_ERR_NONE);
        return;
    }
    ps_audio_stop();
    if (!ps_audio_lock(3000)) {
        set_state(PS_XZ_ERROR, PS_XZ_ERR_AUDIO);
        return;
    }
    char msg[160];
    if (xz_listen_json(msg, sizeof(msg), s_session, true) < 0 || !ws_send_text(msg)) {
        ps_audio_unlock();
        set_state(PS_XZ_ERROR, PS_XZ_ERR_SERVER);
        return;
    }
    set_texts("", "");
    set_state(PS_XZ_LISTENING, PS_XZ_ERR_NONE);

    static int16_t frame[FRAME_SAMPLES];
    size_t filled = 0;
    int blocks = 0;
    bool ok = true;
    const int64_t t0 = now_ms();
    while (s_held && !s_cancel && now_ms() - t0 < MAX_RECORD_MS) {
        if (bsp_audio_read(frame + filled, BLOCK_SAMPLES * sizeof(int16_t)) != ESP_OK) {
            ok = false;
            break;
        }
        if (blocks++ < 3) continue;          // skip the button click
        set_level(xz_level(frame + filled, BLOCK_SAMPLES));
        filled += BLOCK_SAMPLES;
        if (filled < FRAME_SAMPLES) continue;
        filled = 0;
        esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)frame, .len = sizeof(frame) };
        esp_audio_enc_out_frame_t out = { .buffer = s_enc_out, .len = (uint32_t)s_enc_out_size };
        if (esp_opus_enc_process(s_enc, &in, &out) != ESP_AUDIO_ERR_OK) {
            ok = false;
            break;
        }
        if (out.encoded_bytes > 0 &&
            esp_websocket_client_send_bin(s_ws, (const char *)s_enc_out, (int)out.encoded_bytes,
                                          pdMS_TO_TICKS(2000)) < 0) {
            ok = false;
            break;
        }
        // Keep the queue moving (text only; no speech is expected while listening).
        rx_msg_t *m;
        while (xQueueReceive(s_rx, &m, 0) == pdTRUE) {
            if (m->kind == RX_TEXT) (void)handle_text((const char *)m->data, NULL);
            else if (m->kind == RX_CLOSED) ok = false;
            free(m);
        }
        if (!ok) break;
    }
    ps_audio_unlock();
    set_level(0);
    const int64_t held = now_ms() - t0;
    if (xz_listen_json(msg, sizeof(msg), s_session, false) > 0) (void)ws_send_text(msg);
    s_activity_ms = now_ms();
    if (!ok) {
        ws_close();
        set_state(PS_XZ_ERROR, PS_XZ_ERR_SERVER);
    } else if (s_cancel) {
        set_state(PS_XZ_READY, PS_XZ_ERR_NONE);
    } else if (held < MIN_RECORD_MS) {
        set_state(PS_XZ_ERROR, PS_XZ_ERR_TOO_SHORT);
    } else {
        s_last_audio_ms = now_ms();
        set_state(PS_XZ_THINKING, PS_XZ_ERR_NONE);
    }
}

// ---- worker ------------------------------------------------------------------------------

static void cleanup(bool *wifi_held) {
    ws_close();
    if (*wifi_held) {
        ps_wifi_release();
        *wifi_held = false;
    }
}

static void xz_task(void *arg) {
    (void)arg;
    bool wifi_held = false;
    int64_t disabled_at = 0;
    if (!s_mac[0]) identity_load();
    for (;;) {
        const ps_xz_state_t st = get_state();
        const bool busy = st == PS_XZ_SPEAKING || st == PS_XZ_THINKING;
        if (!(s_ws && busy)) xTaskNotifyWait(0, UINT32_MAX, NULL, pdMS_TO_TICKS(s_ws ? 50 : 500));
        const int64_t t = now_ms();

        if (!s_enabled) {
            s_begin = false;
            if (get_state() == PS_XZ_SPEAKING || get_state() == PS_XZ_THINKING) {
                interrupt_answer();
                set_state(PS_XZ_READY, PS_XZ_ERR_NONE);
            }
            if (disabled_at == 0) {
                disabled_at = t;
                // Give the RAM back at once (TLS + Opus): the prayer sync needs it.
                ws_close();
            }
            if (t - disabled_at >= LINGER_MS) {
                cleanup(&wifi_held);
                xSemaphoreTake(s_lock, portMAX_DELAY);
                if (!s_enabled) {
                    s_task = NULL;
                    s_status.state = PS_XZ_OFF;
                    s_status.err = PS_XZ_ERR_NONE;
                    xSemaphoreGive(s_lock);
                    // Check in again next time: a device moved to another agent at
                    // xiaozhi.me then shows its new code without a restart.
                    s_checked_in = false;
                    ESP_LOGI(TAG, "worker stopped");
                    vTaskDelete(NULL);
                }
                xSemaphoreGive(s_lock);
            }
            if (s_ws && !pump(0)) ws_close();
            continue;
        }
        disabled_at = 0;

        if (s_reset) {
            s_reset = false;
            if (get_state() == PS_XZ_SPEAKING || get_state() == PS_XZ_THINKING) interrupt_answer();
            ws_close();                       // next turn opens a new session
            s_drop_speech = false;
            set_texts("", "");
            if (s_checked_in) set_state(PS_XZ_READY, PS_XZ_ERR_NONE);
        }

        if (!wifi_held) {
            set_state(PS_XZ_CONNECTING, PS_XZ_ERR_NONE);
            wifi_held = ps_wifi_acquire(WIFI_TIMEOUT_MS);
            if (!wifi_held) {
                set_state(PS_XZ_ERROR, PS_XZ_ERR_NO_WIFI);
                s_begin = false;
                xTaskNotifyWait(0, UINT32_MAX, NULL, pdMS_TO_TICKS(10000));
                continue;
            }
        }
        if (!s_checked_in) {
            set_state(PS_XZ_CONNECTING, PS_XZ_ERR_NONE);
            if (!checkin()) {
                if (s_enabled) set_state(PS_XZ_ERROR, PS_XZ_ERR_CHECKIN);
                s_begin = false;
                xTaskNotifyWait(0, UINT32_MAX, NULL, pdMS_TO_TICKS(15000));
                continue;
            }
            set_state(PS_XZ_READY, PS_XZ_ERR_NONE);
        }
        if (s_begin) {
            s_begin = false;
            talk();
            continue;
        }
        if (s_ws) {
            if (!pump(busy ? 40 : 0)) {
                ws_close();
                if (busy) set_state(PS_XZ_READY, PS_XZ_ERR_NONE);
                continue;
            }
            const ps_xz_state_t now_st = get_state();
            if (now_st == PS_XZ_THINKING && t - s_last_audio_ms > ANSWER_TIMEOUT_MS) {
                set_state(PS_XZ_ERROR, PS_XZ_ERR_NO_ANSWER);
            } else if (now_st == PS_XZ_SPEAKING && t - s_last_audio_ms > SPEECH_GAP_MS) {
                speech_stop();
                set_state(PS_XZ_READY, PS_XZ_ERR_NONE);
            } else if (!ps_xz_busy() && t - s_activity_ms > IDLE_CLOSE_MS) {
                ESP_LOGI(TAG, "idle: closing WebSocket");
                ws_close();
            }
        }
        if (!ps_wifi_connected()) {           // lost on the way: reconnect next round
            cleanup(&wifi_held);
        }
    }
}

// ---- public API -------------------------------------------------------------------------

static void wake(void) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_task) xTaskNotify(s_task, 1, eSetBits);
    xSemaphoreGive(s_lock);
}

bool ps_xz_init(void) {
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return false;
    if (!ps_xz_configured()) {
        s_status.state = PS_XZ_ERROR;
        s_status.err = PS_XZ_ERR_NO_WIFI_CONFIG;
    }
    return true;
}

bool ps_xz_configured(void) {
    return ps_wifi_configured();
}

void ps_xz_enable(bool on) {
    if (!s_lock || !ps_xz_configured()) return;
    s_enabled = on;
    if (!on) {
        s_held = false;
        s_cancel = true;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (on && !s_task) {
        s_status.state = PS_XZ_CONNECTING;
        s_status.err = PS_XZ_ERR_NONE;
        if (xTaskCreate(xz_task, "ps_xz", TASK_STACK, NULL, TASK_PRIO, &s_task) != pdPASS) {
            s_task = NULL;
            s_status.state = PS_XZ_ERROR;
            s_status.err = PS_XZ_ERR_NO_MEM;
            ESP_LOGE(TAG, "no memory for the voice worker (free %u)",
                     (unsigned)esp_get_free_heap_size());
        }
    }
    xSemaphoreGive(s_lock);
    wake();
}

void ps_xz_set_context(const char *text) {
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_context, text ? text : "", sizeof(s_context));
    xSemaphoreGive(s_lock);
}

void ps_xz_set_setting_handler(ps_xz_setting_cb_t cb) { s_setting_cb = cb; }

void ps_xz_set_levels(int volume, int brightness, int battery) {
    s_lv_volume = volume;
    s_lv_bright = brightness;
    s_lv_battery = battery;
}

void ps_xz_talk_begin(void) {
    if (!s_lock || !s_task) return;
    const ps_xz_state_t st = get_state();
    if (st == PS_XZ_ACTIVATING || st == PS_XZ_CONNECTING) return;
    if (st == PS_XZ_SPEAKING || st == PS_XZ_THINKING) s_cancel = true;   // interrupt
    s_held = true;
    s_begin = true;
    wake();
}

void ps_xz_talk_end(void) {
    s_held = false;
    wake();
}

void ps_xz_new_chat(void) {
    s_cancel = true;
    s_reset = true;
    wake();
}

void ps_xz_get_status(ps_xz_status_t *out) {
    if (!s_lock) {
        memset(out, 0, sizeof(*out));
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_status;
    xSemaphoreGive(s_lock);
}

bool ps_xz_busy(void) {
    const ps_xz_state_t st = get_state();
    return st == PS_XZ_LISTENING || st == PS_XZ_THINKING || st == PS_XZ_SPEAKING;
}
