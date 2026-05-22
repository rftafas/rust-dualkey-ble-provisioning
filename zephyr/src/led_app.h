/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * WS2812: dual-pixel strip controller (per-pixel WiFi vs BT base hues, solid vs blink,
 * per-key dim) + modal blue for provisioning / BT pairing. **dualkey_led_poll()** applies
 * connectivity-derived colors. Callers pass explicit logical on/off (**slave**); pairing /
 * WiFi hue policy (degraded command, modals) lives in **app_coordinator.c**.
 * Optional **CONFIG_DUALKEY_LED_COMMAND_TRACE**: LOG_INF on each **dualkey_led_*** API entry.
 */

#ifndef LED_APP_H
#define LED_APP_H

#include <stdbool.h>
#include <stdint.h>

void dualkey_led_init(void);

/** Call from main loop ~BUTTONS_POLL_MS. */
void dualkey_led_poll(void);

void dualkey_led_set_provisioning(bool active);
void dualkey_led_set_bt_pairing(bool active);

/**
 * Coordinator command: Wi‑Fi pixel shows yellow (degraded) when set and STA has no
 * global IPv4 yet; cleared automatically once IPv4 is preferred, or by coordinator.
 */
void dualkey_led_set_wifi_degraded(bool degraded);

/** Set logical LED state for key 0 or 1 (drives strip dimming vs Wi‑Fi/BT base hues). */
void dualkey_led_set_key_logical(uint8_t key_idx, bool on);

/** Logical on/off used for MQTT (not WS2812 hue / blink). */
bool dualkey_led_logical_get(uint8_t key_idx);

#endif /* LED_APP_H */
