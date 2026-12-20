// main/app_pasport_solat/ps_xz.h -- TANYA GEE: the xiaozhi.me voice agent on the device.
//
// The device talks straight to xiaozhi.me (no computer needed):
//   1. HTTPS check-in (OTA endpoint). A new device gets a 6-digit code; the user
//      adds it to their agent at xiaozhi.me, then the server returns the
//      WebSocket address and token.
//   2. Hold OK: microphone -> Opus (16 kHz, 60 ms) -> WebSocket.
//   3. Release OK: the agent's answer comes back as text + Opus speech.
// The device also offers MCP tools so the agent can read today's JAKIM prayer
// times (ps_xz_set_context()), read the device status and change the volume and
// screen brightness by voice (ps_xz_set_setting_handler()).
//
// A single worker task does all blocking work; it exists only while the TANYA
// GEE screen is in use (plus a short linger) so its stack and the TLS buffers
// are returned to the heap afterwards. All functions are non-blocking.
#pragma once

#include "xz_proto.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    PS_XZ_OFF = 0,
    PS_XZ_CONNECTING,    // Wi-Fi, check-in or WebSocket in progress
    PS_XZ_ACTIVATING,    // waiting for the user to enter the code at xiaozhi.me
    PS_XZ_READY,
    PS_XZ_LISTENING,     // OK held, microphone streaming
    PS_XZ_THINKING,      // waiting for the answer
    PS_XZ_SPEAKING,
    PS_XZ_ERROR,
} ps_xz_state_t;

typedef enum {
    PS_XZ_ERR_NONE = 0,
    PS_XZ_ERR_NO_WIFI_CONFIG,  // no SSID in menuconfig
    PS_XZ_ERR_NO_WIFI,
    PS_XZ_ERR_CHECKIN,         // OTA / activation server unreachable or refused
    PS_XZ_ERR_SERVER,          // WebSocket failed or closed
    PS_XZ_ERR_AUDIO,
    PS_XZ_ERR_TOO_SHORT,
    PS_XZ_ERR_NO_MEM,
    PS_XZ_ERR_NO_ANSWER,
} ps_xz_err_t;

typedef struct {
    ps_xz_state_t state;
    ps_xz_err_t err;
    int level;                    // 0..100, microphone or speech loudness
    char code[XZ_CODE_MAX];       // activation code while ACTIVATING
    char question[XZ_Q_MAX];
    char answer[XZ_A_MAX];
    char emotion[16];             // from the agent ("happy", "thinking", ...)
    uint32_t text_seq;            // changes whenever question/answer/code change
} ps_xz_status_t;

bool ps_xz_init(void);                      // call once from app_main (after ps_wifi_init)
bool ps_xz_configured(void);                // Wi-Fi SSID present
void ps_xz_enable(bool on);                 // TANYA GEE screen shown / left
void ps_xz_set_context(const char *text);   // prayer-time summary for the MCP tool
void ps_xz_talk_begin(void);                // OK pressed (interrupts speech)
void ps_xz_talk_end(void);                  // OK released
void ps_xz_new_chat(void);                  // end the conversation, start fresh
void ps_xz_get_status(ps_xz_status_t *out);
bool ps_xz_busy(void);                      // listening, thinking or speaking

// Volume / brightness changed by voice. Called on the voice worker task: the
// handler must only store or enqueue, never block or touch LVGL.
typedef enum { PS_XZ_SET_VOLUME = 0, PS_XZ_SET_BRIGHTNESS } ps_xz_setting_t;
typedef void (*ps_xz_setting_cb_t)(ps_xz_setting_t what, int value);
void ps_xz_set_setting_handler(ps_xz_setting_cb_t cb);
// Current levels reported by the status tool (percent; battery -1 = unknown).
void ps_xz_set_levels(int volume, int brightness, int battery);
