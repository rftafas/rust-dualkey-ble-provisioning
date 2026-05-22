/*
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef HOG_CONN_H
#define HOG_CONN_H

#include <stdbool.h>

struct bt_conn;

void hog_conn_init(void);

void hog_stop_adv_and_disconnect(void);

/** Arm 5 min pairing session deadline and (re)start the delayable watchdog. */
void hog_arm_pairing_session(void);

bool hog_pairing_mode(void);

void hog_set_pairing_mode(bool on);

bool hog_is_suspended(void);

void hog_set_suspended(bool on);

struct bt_conn *hog_hid_conn(void);

/** Wait until HID ACL is gone (poll); used after hog_stop_adv_and_disconnect() before provisioning BLE adv. */
void hog_wait_hid_acl_cleared(unsigned int timeout_ms);

bool hog_adv_is_on(void);

void hog_set_adv_on(bool on);

/**
 * Atomically clear pairing_mode and, if this call is the one that actually
 * flipped the flag (atomic_set returns previous value != 0), turn off the
 * BT-pairing LED and emit one "BT pairing mode: ended (<cause>)" LOG_INF.
 * Race-safe: concurrent timeout / cancel / SMP-success callers all call here;
 * only the first transition logs. cause string examples:
 *   "success -- peer bonded", "timeout", "cancelled by user",
 *   "provisioning started -- BT yields".
 */
void hog_pairing_finalize(const char *cause);

#endif /* HOG_CONN_H */
