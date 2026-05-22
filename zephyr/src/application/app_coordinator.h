/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Application coordinator: single policy owner. Inputs (buttons, time, link
 * state) are interpreted here; outputs are explicit commands to LED, Wi-Fi
 * join, provisioning, HID, MQTT -- subsystems stay slaves without product rules.
 */

#ifndef APP_COORDINATOR_H
#define APP_COORDINATOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "buttons.h"

bool app_provisioning_is_busy(void);

/**
 * Start provisioning work queue and the app coordinator thread (policy loop:
 * buttons, boot Wi-Fi, connectivity LED). Does not block.
 *
 * @param retry_interval_ms Periodic STA reconnect + BLE HID adv-recovery cadence (main.c owns value).
 */
void app_coordinator_init(uint32_t retry_interval_ms);

/**
 * Wi-Fi provisioning -- single product contract (controller / UI -> LED -> stack API):
 *
 * 1. **Start** (e.g. long-hold key 0): call **app_coordinator_on_provisioning_started()**
 *    so the strip shows provisioning (blue blink) and **app_provisioning_is_busy()** is true.
 * 2. **Run** the blocking API on the provisioning workqueue: **dualkey_esp_prov_session_run()**
 *    only (calls **esp_prov_run()** then product save / deferred STA; returns when the session
 *    completes, hits wall-clock timeout, or is cancelled).
 * 3. **End**: **app_coordinator_on_provisioning_finished(esp_prov_result)** -- clears the
 *    provisioning modal for **every** terminal outcome (success, timeout, cancel, error).
 *
 * Do not call **dualkey_esp_prov_session_run()** without that start/finish pairing; do not turn the
 * provisioning LED on/off elsewhere for this flow.
 */
void app_coordinator_on_provisioning_started(void);
void app_coordinator_on_provisioning_finished(int esp_prov_result);

#endif /* APP_COORDINATOR_H */
