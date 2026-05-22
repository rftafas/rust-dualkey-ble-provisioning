/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * WS2812: dual-pixel strip **renderer** (solid vs blink modals, per-key dim).
 * **Connectivity status hue** (same on both pixels) is commanded by **app_coordinator.c**
 * via **dualkey_led_set_status_hue()**; optional per-key colors from MQTT via
 * **dualkey_led_set_key_color()**.
 */

#ifndef LED_APP_H
#define LED_APP_H

#include <stdbool.h>
#include <stdint.h>

void dualkey_led_init(void);

void dualkey_led_poll(void);

void dualkey_led_set_provisioning(bool active);
void dualkey_led_set_bt_pairing(bool active);

/** Combined connectivity hue for both pixels (product spec red/yellow/orange/green). */
void dualkey_led_set_status_hue(uint8_t r, uint8_t g, uint8_t b);

/** Last color from HA MQTT Light rgb topic; applied when logical LED is ON. */
void dualkey_led_set_key_color(uint8_t key_idx, uint8_t r, uint8_t g, uint8_t b);

/** @deprecated Use dualkey_led_set_status_hue(); wifi_* only, bt_* ignored. */
void dualkey_led_set_connectivity_pixels(uint8_t wifi_r, uint8_t wifi_g, uint8_t wifi_b,
				       uint8_t bt_r, uint8_t bt_g, uint8_t bt_b);

void dualkey_led_set_key_logical(uint8_t key_idx, bool on);

bool dualkey_led_logical_get(uint8_t key_idx);

#endif /* LED_APP_H */
