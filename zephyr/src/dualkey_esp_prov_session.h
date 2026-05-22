/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Product provisioning session: save credentials + deferred STA after esp_prov_run().
 */

#ifndef DUALKEY_ESP_PROV_SESSION_H
#define DUALKEY_ESP_PROV_SESSION_H

/**
 * Run esp_prov_run(), then on success save credentials and schedule deferred STA join.
 * Returns the same esp_prov_result codes as esp_prov_run().
 */
int dualkey_esp_prov_session_run(void);

#endif /* DUALKEY_ESP_PROV_SESSION_H */
