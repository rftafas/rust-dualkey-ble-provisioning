/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * DualKey physical buttons: GPIO (devicetree aliases sw0/sw1).
 *
 * Architecture: this module is the **only** authority for sampling GPIO and emitting gesture
 * events (press edge, single-key long hold, both long). It does **not** decide
 * provisioning, MQTT, HID, or factory reset -- **main.c** maps **button_event_t**
 * values to product policy.
 */

#ifndef BUTTONS_H
#define BUTTONS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Suggested main-loop sleep / poll period (ms). */
#define BUTTONS_POLL_MS 50U

/** Short press key 0 or key 1 while provisioning is running: esp_prov_cancel() from main thread.
 *  Long-hold: key 0 alone -> WiFi provisioning; key 1 alone -> BT re-pair; both -> factory reset.
 *  During BT re-pair: short press key 1 -> cancel re-pair (same outcome as second long-hold key 1).
 *  GPIO/fault ISR: esp_prov_cancel_isr() only (no socket calls in ISR). */
#define BUTTONS_LONG_HOLD_MS 3000U

/**
 * Optional: CONFIG_BUTTONS_IGNORE_KEY2 ignores sw1 in the gesture FSM (see Kconfig).
 */

typedef enum {
	BUTTON_EV_PRESS_EDGE_0,
	BUTTON_EV_PRESS_EDGE_1,
	BUTTON_EV_SINGLE_LONG_0,
	BUTTON_EV_SINGLE_LONG_1,
	BUTTON_EV_BOTH_LONG,
} button_event_t;

/**
 * Configure GPIO for both keys. Call once at startup.
 *
 * @return 0 on success, negative errno on failure.
 */
int buttons_init(void);

/**
 * Mark whether Wi-Fi provisioning (esp_prov_run) is active -- used by GPIO IRQ cancel
 * when CONFIG_BUTTONS_IRQ_PROV_CANCEL is enabled. Call from the provisioning worker
 * around dualkey_esp_prov_session_run(): true before, false after. No-op when IRQ cancel is off.
 */
void buttons_provisioning_active_set(bool active);

/**
 * Sample GPIO and reset FSM baseline (e.g. after a modal session such as provisioning).
 */
void buttons_resync(void);

/**
 * Read keys, advance gesture state, append new events.
 *
 * @param poll_interval_ms Time since last poll (usually BUTTONS_POLL_MS).
 * @param gestures_enabled If false, only track edges and clear hold state.
 * @param events_out Caller buffer; must hold at least @a events_cap entries.
 * @param n_events_out Written event count.
 */
void buttons_poll(uint32_t poll_interval_ms, bool gestures_enabled, button_event_t *events_out,
		  size_t events_cap, size_t *n_events_out);

#ifdef __cplusplus
}
#endif

#endif /* BUTTONS_H */
