/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Thin Wi‑Fi STA helpers (no product policy). The app coordinator decides when
 * to call these; they only map credentials ↔ Zephyr net_mgmt / IDF get_config.
 */

#ifndef DUALKEY_WIFI_STA_H
#define DUALKEY_WIFI_STA_H

#include <stdbool.h>

#include "esp_prov/esp_prov.h"

bool dualkey_wifi_sta_has_saved_credentials(void);
bool dualkey_wifi_sta_ipv4_ready(void);

/** Issue NET_REQUEST_WIFI_CONNECT for the STA interface (async join). */
int dualkey_wifi_sta_connect_credentials(const struct esp_wifi_credentials *c);

/** Load STA config from NVS (esp_wifi_get_config) and connect. */
int dualkey_wifi_sta_connect_saved(void);

#endif /* DUALKEY_WIFI_STA_H */
