/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * HOG GATT: notify attribute index + exported static service (notify path).
 */

#ifndef HOG_GATT_H
#define HOG_GATT_H

#include <zephyr/bluetooth/gatt.h>

#define HID_INPUT_NOTIFY_ATTR_IDX 5U

extern const struct bt_gatt_service_static dualkey_hog_svc;

#endif /* HOG_GATT_H */
