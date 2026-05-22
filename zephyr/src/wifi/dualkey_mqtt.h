/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * MQTT (HA topics): PRESS per button; LED ON/OFF retained; rgb subscribe for HA Light.
 */

#ifndef DUALKEY_MQTT_H
#define DUALKEY_MQTT_H

#include <stdbool.h>
#include <stdint.h>

void dualkey_mqtt_start(void);
void dualkey_mqtt_stop(void);

/** Queue publish (drops if offline, queue full, or provisioning). QoS0. */
void dualkey_mqtt_publish_press(uint8_t key_idx);

void dualkey_mqtt_publish_led(uint8_t key_idx, bool on);

#endif /* DUALKEY_MQTT_H */
