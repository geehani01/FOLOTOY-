// main/app_pasport_solat/ps_wifi.h -- Shared, reference-counted Wi-Fi station.
// Sync and the AI assistant both acquire it; the radio is switched off as soon
// as the last user releases it. Blocking calls: use from worker tasks only.
#pragma once

#include <stdbool.h>
#include <stdint.h>

void ps_wifi_init(void);                       // call once from app_main
bool ps_wifi_configured(void);                 // SSID set in menuconfig
// Connect (or join an existing connection). Returns true when connected; on
// false nothing is held and ps_wifi_release() must not be called.
bool ps_wifi_acquire(uint32_t timeout_ms);
void ps_wifi_release(void);
// Keep a background connection (modem sleep) without blocking, e.g. while the
// screen is on, so the status icon is live and users connect at once. Call it
// periodically with the wanted state: it never waits for the lock.
void ps_wifi_keep(bool on);
bool ps_wifi_connected(void);
// Signal of the current access point in dBm; 0 when not connected.
int ps_wifi_rssi(void);
