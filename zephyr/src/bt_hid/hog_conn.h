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

#endif /* HOG_CONN_H */
