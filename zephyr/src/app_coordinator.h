/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Application coordinator: single policy owner. Inputs (buttons, time, link
 * state) are interpreted here; outputs are explicit commands to LED, Wi‑Fi
 * join, provisioning, HID, MQTT — subsystems stay slaves without product rules.
 */

#ifndef APP_COORDINATOR_H
#define APP_COORDINATOR_H

#include <stdbool.h>
#include <stddef.h>

#include "buttons.h"

bool app_provisioning_is_busy(void);

void app_coordinator_init(void);

/** One main-loop iteration: poll buttons, apply policy, refresh LED strip, sleep. */
void app_coordinator_run_step(void);

/**
 * Wi‑Fi provisioning session lifecycle (runs on prov workqueue thread).
 * Started before esp_prov_run_logged(); finished after it returns with **esp_prov_result**
 * (ESP_PROV_OK, ESP_PROV_ERR_TIMEOUT, ESP_PROV_ERR_CANCELLED, etc.).
 *
 * The routine is "done" whenever **esp_prov_run_logged** returns; the application
 * then applies product policy (e.g. clear provisioning modal LED for both success
 * and timeout unless you branch on **esp_prov_result**).
 */
void app_coordinator_on_provisioning_started(void);
void app_coordinator_on_provisioning_finished(int esp_prov_result);

#endif /* APP_COORDINATOR_H */
