/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * BLE HID keyboard (0/1) + advertising; suspends during WiFi provisioning GATT.
 */

#ifndef DUALKEY_HID_H
#define DUALKEY_HID_H

#include <stdbool.h>
#include <stdint.h>

/**
 * Call after bt_enable() and settings_load() (see main.c). Registers HID connection callbacks.
 * Connectable advertising starts only when a bond exists or BT re-pair mode is active
 * (otherwise the radio stays quiet to save power until the user starts re-pair).
 */
void dualkey_hid_init(void);

/** Stop HID adv + disconnect HID link before provisioning GATT registers. */
void dualkey_hid_suspend_for_provisioning(void);

/** Restore HID connectable adv after provisioning if bonded or in re-pair mode. */
void dualkey_hid_resume_after_provisioning(void);

/** Button 1 -> digit 0; button 2 -> digit 1 (when connected + encrypted). */
void dualkey_hid_send_digit(bool digit_zero_for_button1);

bool dualkey_hid_is_connected(void);

/** True if any SMP bond exists for the default identity (NVS). */
bool dualkey_hid_is_bonded(void);

/** Button 2 long-hold: clear bonds, pairing mode, blue LED via led_app. */
void dualkey_bt_repair_start(void);

/** Exit BT re-pair: second long-hold key 1, or **short press key 1** (coordinator). Adv only if bonded. */
void dualkey_bt_repair_cancel(void);

bool dualkey_hid_pairing_mode_active(void);

/**
 * Periodic poll: while bonded, not connected, not in pairing mode, not suspended,
 * and connectable advertising is off, restart HID advertising. Call from the app
 * coordinator with the same retry_interval_ms passed to app_coordinator_init().
 *
 * Independent of Wi-Fi state — does not read STA / IPv4 / association status.
 * Internally throttled by an absolute next-attempt deadline so frequent calls are
 * cheap; only one bt_le_adv_start() per interval at most.
 */
void dualkey_hid_periodic_ensure_adv(uint32_t retry_interval_ms);

#endif /* DUALKEY_HID_H */
