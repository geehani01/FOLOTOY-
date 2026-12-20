// main/app_pasport_solat/ps_wifi.c -- see ps_wifi.h.
#include "ps_wifi.h"

#include "esp_event.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <string.h>

static const char *TAG = "ps_wifi";

// While someone is waiting to connect: give up after this many drops (bad
// password, no router). Once connected and in use, reconnect forever.
#define WIFI_MAX_RETRIES 8
#define RETRY_MIN_MS     500
#define RETRY_MAX_MS     8000
#define BIT_CONNECTED BIT0
#define BIT_FAILED    BIT1

static SemaphoreHandle_t s_lock;
static EventGroupHandle_t s_events;
static esp_netif_t *s_netif;
static esp_event_handler_instance_t s_wifi_handler, s_ip_handler;
static int s_users;
static volatile bool s_keep;                  // background connection while the screen is on
static int s_retries;
static bool s_running;
static esp_timer_handle_t s_retry_timer;
static uint32_t s_retry_ms;

static void retry_cb(void *arg) {
    (void)arg;
    if (s_running) esp_wifi_connect();
}

static void retry_later(void) {
    if (s_retry_ms < RETRY_MIN_MS) s_retry_ms = RETRY_MIN_MS;
    esp_timer_stop(s_retry_timer);
    esp_timer_start_once(s_retry_timer, (uint64_t)s_retry_ms * 1000);
    s_retry_ms = s_retry_ms * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : s_retry_ms * 2;
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        xEventGroupClearBits(s_events, BIT_CONNECTED);
        ESP_LOGW(TAG, "disconnected: reason %d, signal %d dBm", d ? d->reason : -1,
                 d ? d->rssi : 0);
        if (!s_running) return;
        // In use (TANYA GEE, a sync): keep trying with back-off, never give up.
        if (s_users > 0 || s_keep || ++s_retries <= WIFI_MAX_RETRIES) retry_later();
        else xEventGroupSetBits(s_events, BIT_FAILED);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_retries = 0;
        s_retry_ms = RETRY_MIN_MS;
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            ESP_LOGI(TAG, "connected: signal %d dBm, channel %d", ap.rssi, ap.primary);
        }
        xEventGroupSetBits(s_events, BIT_CONNECTED);
    }
}

static bool base_init(void) {
    if (s_netif) return true;
    if (esp_netif_init() != ESP_OK) return false;
    const esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
    s_events = xEventGroupCreate();
    if (!s_events) return false;
    s_netif = esp_netif_create_default_wifi_sta();
    const esp_timer_create_args_t ta = { .callback = retry_cb, .name = "wifi_retry" };
    if (esp_timer_create(&ta, &s_retry_timer) != ESP_OK) return false;
    return s_netif != NULL;
}

static void radio_stop(void) {
    s_running = false;                          // stops retry_cb before the driver goes
    if (s_retry_timer) esp_timer_stop(s_retry_timer);
    if (s_wifi_handler) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_handler);
        s_wifi_handler = NULL;
    }
    if (s_ip_handler) {
        esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_ip_handler);
        s_ip_handler = NULL;
    }
    // Stop first and let the driver task settle before deinit: deinit straight after
    // stop logged "timeout when WiFi un-init" on this board.
    esp_wifi_disconnect();
    esp_wifi_stop();
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_wifi_deinit();
    xEventGroupClearBits(s_events, BIT_CONNECTED | BIT_FAILED);
    s_running = false;
    ESP_LOGI(TAG, "Wi-Fi off");
}

static bool radio_start(void) {
    if (!base_init()) return false;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&cfg) != ESP_OK) return false;
    s_running = true;
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL,
                                        &s_wifi_handler);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL,
                                        &s_ip_handler);
    wifi_config_t wc = { 0 };
    strlcpy((char *)wc.sta.ssid, CONFIG_PS_WIFI_SSID, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, CONFIG_PS_WIFI_PASSWORD, sizeof(wc.sta.password));
    // Find the strongest access point with this name on any channel (mesh/repeaters).
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    wc.sta.failure_retry_cnt = 2;
    wc.sta.pmf_cfg.capable = true;
    s_retries = 0;
    s_retry_ms = RETRY_MIN_MS;
    xEventGroupClearBits(s_events, BIT_CONNECTED | BIT_FAILED);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);        // credentials come from Kconfig
    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK ||
        esp_wifi_set_config(WIFI_IF_STA, &wc) != ESP_OK || esp_wifi_start() != ESP_OK) {
        return false;
    }
    // Modem sleep only while the connection is merely kept in the background; in
    // use (WebSocket/HTTPS) power save made the router drop the C3.
    esp_wifi_set_ps(s_users > 0 ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM);
    return true;
}

void ps_wifi_init(void) {
    static StaticSemaphore_t buf;
    if (!s_lock) s_lock = xSemaphoreCreateMutexStatic(&buf);
}

bool ps_wifi_configured(void) {
    return CONFIG_PS_WIFI_SSID[0] != '\0';
}

bool ps_wifi_acquire(uint32_t timeout_ms) {
    if (!ps_wifi_configured() || !s_lock) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_users == 0 && !s_running) {
        if (!radio_start()) {
            radio_stop();
            xSemaphoreGive(s_lock);
            return false;
        }
    }
    const EventBits_t bits = xEventGroupWaitBits(s_events, BIT_CONNECTED | BIT_FAILED, pdFALSE,
                                                 pdFALSE, pdMS_TO_TICKS(timeout_ms));
    const bool ok = (bits & BIT_CONNECTED) != 0;
    if (ok && s_users++ == 0) esp_wifi_set_ps(WIFI_PS_NONE);
    else if (!ok && s_users == 0 && !s_keep) radio_stop();
    xSemaphoreGive(s_lock);
    if (!ok) ESP_LOGW(TAG, "connect failed");
    return ok;
}

void ps_wifi_release(void) {
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_users > 0 && --s_users == 0 && s_running) {
        if (s_keep) esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
        else radio_stop();
    }
    xSemaphoreGive(s_lock);
}

void ps_wifi_keep(bool on) {
    s_keep = on;
    if (!ps_wifi_configured() || !s_lock) return;
    // Never wait: ps_wifi_acquire() holds the lock while it connects. Whoever holds
    // it sees s_keep afterwards; the caller simply tries again a second later.
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) return;
    if (on && !s_running) {
        if (!radio_start()) radio_stop();
    } else if (!on && s_users == 0 && s_running) {
        radio_stop();
    }
    xSemaphoreGive(s_lock);
}

int ps_wifi_rssi(void) {
    wifi_ap_record_t ap;
    if (!ps_wifi_connected() || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return 0;
    return ap.rssi;
}

bool ps_wifi_connected(void) {
    return s_events && s_running && (xEventGroupGetBits(s_events) & BIT_CONNECTED);
}
