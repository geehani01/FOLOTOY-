// main/app_pasport_solat/ps_audio.c -- see ps_audio.h.
#include "ps_audio.h"

#include "bsp_audio.h"
#include "solat_input.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "ps_audio";

#define SAMPLE_RATE  16000
#define CHUNK        320          // 20 ms: a stop request is noticed within one chunk
#define AMPLITUDE    9000
#define VOLUME_DEFAULT 70

#define CMD_BEEP     1u
#define CMD_STOP     2u

static TaskHandle_t s_task;
static SemaphoreHandle_t s_codec;   // one user of the codec at a time (beep / AI)
static volatile bool s_playing;
static volatile int s_volume = VOLUME_DEFAULT;   // user setting, 10..100

static void audio_task(void *arg) {
    (void)arg;
    static int16_t buf[CHUNK];
    uint32_t cmd = 0;
    for (;;) {
        if (!cmd) xTaskNotifyWait(0, UINT32_MAX, &cmd, portMAX_DELAY);
        if (cmd != CMD_BEEP) { cmd = 0; continue; }
        cmd = 0;
        // The AI assistant may be recording or speaking: wait for it (prayer
        // beeps matter), but give up after a while.
        if (xSemaphoreTake(s_codec, pdMS_TO_TICKS(20000)) != pdTRUE) continue;
        s_playing = true;
        bsp_audio_set_volume((uint8_t)s_volume);   // the setting may have changed
        uint32_t pos = 0;
        size_t n;
        while ((n = solat_beep_render(buf, CHUNK, pos, SAMPLE_RATE, AMPLITUDE)) > 0) {
            if (xTaskNotifyWait(0, UINT32_MAX, &cmd, 0) == pdTRUE) break;   // stop / restart
            if (bsp_audio_write(buf, n * sizeof(int16_t)) != ESP_OK) {
                ESP_LOGW(TAG, "audio write failed");
                break;
            }
            pos += (uint32_t)n;
        }
        // Push a short silence so the codec does not hold the last level.
        for (size_t i = 0; i < CHUNK; i++) buf[i] = 0;
        (void)bsp_audio_write(buf, sizeof(buf));
        s_playing = false;
        xSemaphoreGive(s_codec);
    }
}

esp_err_t ps_audio_init(void) {
    esp_err_t err = bsp_audio_init();
    if (err == ESP_OK) err = bsp_audio_set_format(SAMPLE_RATE, 16, 1);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "audio unavailable: %s", esp_err_to_name(err));
        return err;
    }
    bsp_audio_set_volume((uint8_t)s_volume);
    s_codec = xSemaphoreCreateMutex();
    if (!s_codec) return ESP_ERR_NO_MEM;
    if (xTaskCreate(audio_task, "ps_audio", 3072, NULL, 4, &s_task) != pdPASS) {
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void ps_audio_beep(void) {
    if (s_task) xTaskNotify(s_task, CMD_BEEP, eSetValueWithOverwrite);
}

void ps_audio_stop(void) {
    if (s_task) xTaskNotify(s_task, CMD_STOP, eSetValueWithOverwrite);
}

bool ps_audio_playing(void) {
    return s_playing;
}

bool ps_audio_ready(void) {
    return s_codec != NULL;
}

bool ps_audio_lock(uint32_t timeout_ms) {
    return s_codec && xSemaphoreTake(s_codec, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void ps_audio_unlock(void) {
    if (s_codec) xSemaphoreGive(s_codec);
}

void ps_audio_set_volume(int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    s_volume = percent;
}

int ps_audio_volume(void) {
    return s_volume;
}
