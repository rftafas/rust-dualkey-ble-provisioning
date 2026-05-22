/*
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef HOG_IDENTITY_H
#define HOG_IDENTITY_H

/**
 * Apply persisted static-random BLE address (generate + save if missing).
 * Call after bt_enable() and settings_load().
 */
int dualkey_hid_identity_init(void);

/** Draw a new static-random address, persist, and replace BT identity. */
int dualkey_hid_identity_rotate(void);

#endif /* HOG_IDENTITY_H */
