/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * WS2812: dual-pixel strip **renderer** (solid vs blink modals, per-key dim).
 * **Connectivity base RGB** (Wi-Fi / BT pixels) is commanded by **app_coordinator.c**
 * via **dualkey_led_set_connectivity_pixels**; this module does not
 * query Wi-Fi or HID. Optional **CONFIG_DUALKEY_LED_COMMAND_TRACE**: LOG_INF on API entry.
 */

#ifndef LED_APP_H
#define LED_APP_H

#include <stdbool.h>
#include <stdint.h>

void dualkey_led_init(void);

/** Call from main loop ~BUTTONS_POLL_MS (updates strip from last commanded state). */
void dualkey_led_poll(void);

void dualkey_led_set_provisioning(bool active);
void dualkey_led_set_bt_pairing(bool active);

/**
 * Base RGB for both status pixels (Wi-Fi key 0, BT key 1). Called from
 * app_coordinator connectivity policy (single render per update).
 */
void dualkey_led_set_connectivity_pixels(uint8_t wifi_r, uint8_t wifi_g, uint8_t wifi_b,
				       uint8_t bt_r, uint8_t bt_g, uint8_t bt_b);

/** Set logical LED state for key 0 or 1 (drives strip dimming vs base hues). */
void dualkey_led_set_key_logical(uint8_t key_idx, bool on);

/** Logical on/off used for MQTT (not WS2812 hue / blink). */
bool dualkey_led_logical_get(uint8_t key_idx);

#endif /* LED_APP_H */
