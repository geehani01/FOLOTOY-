// main/app_pasport_solat/ps_sync.c -- see ps_sync.h.
#include "ps_sync.h"

#include "ps_wifi.h"
#include "solat_json.h"

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

static const char *TAG = "ps_sync";

#define WIFI_TIMEOUT_MS   20000
#define SNTP_TIMEOUT_MS   15000
#define HTTP_TIMEOUT_MS   15000
#define BODY_MAX          16384      // one month is ~6 KB
#define API_BASE          "https://api.waktusolat.app/v2/solat/"

static bool sync_time(void) {
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_PS_SNTP_SERVER);
    if (esp_netif_sntp_init(&cfg) != ESP_OK) return false;
    const bool ok = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(SNTP_TIMEOUT_MS)) == ESP_OK;
    esp_netif_sntp_deinit();
    return ok && solat_clock_plausible((int64_t)time(NULL));
}

// Returns a malloc'd NUL-terminated body (caller frees), or NULL.
static char *http_get(const char *url, size_t *len_out) {
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .buffer_size = 2048,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NULL;
    char *body = NULL;
    if (esp_http_client_open(c, 0) != ESP_OK) goto done;
    (void)esp_http_client_fetch_headers(c);
    const int status = esp_http_client_get_status_code(c);
    if (status != 200) {
        ESP_LOGW(TAG, "HTTP status %d", status);
        goto done;
    }
    body = malloc(BODY_MAX + 1);
    if (!body) goto done;
    size_t len = 0;
    for (;;) {
        const int n = esp_http_client_read(c, body + len, BODY_MAX - len);
        if (n < 0) { free(body); body = NULL; goto done; }
        if (n == 0) break;
        len += (size_t)n;
        if (len >= BODY_MAX) { free(body); body = NULL; goto done; }   // unexpectedly large
    }
    body[len] = '\0';
    *len_out = len;
done:
    esp_http_client_cleanup(c);
    return body;
}

void ps_sync_run(const char *zone, const solat_month_t *have, ps_sync_progress_cb progress,
                 ps_sync_output_t *out) {
    memset(out, 0, sizeof(*out));
    if (!ps_wifi_configured()) {
        out->result = PS_SYNC_NO_CONFIG;
        return;
    }
    if (progress) progress(PS_STEP_WIFI);
    if (!ps_wifi_acquire(WIFI_TIMEOUT_MS)) {
        ESP_LOGW(TAG, "Wi-Fi connect failed");
        out->result = PS_SYNC_WIFI_FAIL;
        return;
    }

    if (progress) progress(PS_STEP_TIME);
    out->time_synced = sync_time();
    const int64_t now = (int64_t)time(NULL);
    ESP_LOGI(TAG, "SNTP %s", out->time_synced ? "ok" : "failed");
    if (!solat_clock_plausible(now)) {
        ps_wifi_release();
        out->result = PS_SYNC_NO_CLOCK;
        return;
    }

    if (progress) progress(PS_STEP_DOWNLOAD);
    int year, month;
    solat_target_month(have, now, &year, &month);
    char url[96];
    snprintf(url, sizeof(url), API_BASE "%s?year=%d&month=%d", zone, year, month);
    ESP_LOGI(TAG, "GET %s", url);
    size_t len = 0;
    char *body = http_get(url, &len);
    ps_wifi_release();                            // Wi-Fi off as soon as nobody needs it
    if (!body) {
        out->result = PS_SYNC_HTTP_FAIL;
        return;
    }
    const solat_json_err_t perr = solat_json_parse_month(body, len, &out->month);
    free(body);
    if (perr != SOLAT_JSON_OK || !solat_month_matches(&out->month, zone, year, month)) {
        ESP_LOGW(TAG, "bad data (parse=%d)", (int)perr);
        out->result = PS_SYNC_BAD_DATA;
        return;
    }
    out->result = PS_SYNC_OK;
}
