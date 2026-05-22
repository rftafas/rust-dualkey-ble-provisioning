/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * MQTT (fixed topics): PRESS per button (trigger); LED ON/OFF retained (HA binary sensor).
 */

#ifndef DUALKEY_MQTT_H
#define DUALKEY_MQTT_H

#include <stdbool.h>
#include <stdint.h>

/**
 * Start the MQTT worker thread. Idempotent. Operation-mode subsystem: do not call while
 * provisioning or BT re-pair is active -- the coordinator owns the lifecycle.
 */
void dualkey_mqtt_start(void);

/**
 * Stop the MQTT worker thread and join it. Aborts the broker socket so blocking polls wake
 * promptly. Safe to call when not running. Returns once the thread has terminated.
 */
void dualkey_mqtt_stop(void);

/** Queue publish (drops if offline, queue full, or provisioning). QoS0, no queue past msgq. */
void dualkey_mqtt_publish_press(uint8_t key_idx);

void dualkey_mqtt_publish_led(uint8_t key_idx, bool on);

#endif /* DUALKEY_MQTT_H */
