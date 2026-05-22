/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * MQTT to Home Assistant (fixed topics): button PRESS + LED ON/OFF.
 */

#ifndef DUALKEY_MQTT_H
#define DUALKEY_MQTT_H

#include <stdbool.h>
#include <stdint.h>

void dualkey_mqtt_init(void);

/** Queue publish (drops if offline, queue full, or provisioning). QoS0, no queue past msgq. */
void dualkey_mqtt_publish_press(uint8_t key_idx);

void dualkey_mqtt_publish_led(uint8_t key_idx, bool on);

#endif /* DUALKEY_MQTT_H */
