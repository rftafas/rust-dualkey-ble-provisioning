/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Thin Wi-Fi STA helpers (no product policy). The app coordinator decides when
 * to call these; they only map credentials <-> Zephyr net_mgmt / IDF get_config.
 */

#ifndef DUALKEY_WIFI_STA_H
#define DUALKEY_WIFI_STA_H

#include <stdbool.h>

#include "esp_prov/esp_prov.h"

bool dualkey_wifi_sta_has_saved_credentials(void);
/** True when STA has a non-link-local IPv4 (any addr state, e.g. DHCP tentative). */
bool dualkey_wifi_sta_ipv4_ready(void);

/** True when Zephyr reports STA between associated and completed (for LED policy). */
bool dualkey_wifi_sta_associated(void);

/**
 * Persist STA credentials to Zephyr wifi_credentials (settings/flash) immediately.
 * Does NOT issue a connect -- safe to call while SoftAP is still up.
 */
int dualkey_wifi_sta_save_credentials(const struct esp_wifi_credentials *c);

/**
 * Persist STA profile then issue NET_REQUEST_WIFI_CONNECT (async join).
 * @param log_saving_credentials_milestone If true, and provisioning diagnostics are User or
 *        higher (ESP_PROV_DIAG_LEVEL), emit LOG_INF "Provisioning: saving credentials".
 */
int dualkey_wifi_sta_connect_credentials(const struct esp_wifi_credentials *c,
					bool log_saving_credentials_milestone);

/** Connect from stored wifi_credentials (NET_REQUEST_WIFI_CONNECT_STORED). */
int dualkey_wifi_sta_connect_saved(void);

/**
 * Disconnect STA and wait until not associated (bounded wait). Call before SoftAP
 * provisioning so APSTA bring-up is not racing a still-connected STA.
 */
void dualkey_wifi_sta_prepare_for_provisioning(void);

/** After successful provisioning, call once -- logs one INF with ip/mask/gw when STA gets IPv4. */
void dualkey_wifi_sta_mark_post_prov_ipv4_pending(void);
void dualkey_wifi_sta_try_log_post_prov_ipv4_once(void);

/* #region radio-state log helper */
/** Diagnostic: log esp_wifi_get_mode, STA/AP iface up, esp_wifi_sta_get_ap_info rc.
 *  Tag is a short label so we can match checkpoints across the post-prov flow.
 *  Callable from any thread context that may LOG_INF (no ISR).
 */
void dualkey_wifi_sta_log_radio_state(const char *tag);
/* #endregion */

#endif /* DUALKEY_WIFI_STA_H */
