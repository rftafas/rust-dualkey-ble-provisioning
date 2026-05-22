/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * HID connectable advertising: GAP appearance, UUID16, optional name in AD.
 */

#include "hog_adv.h"

#include <zephyr/autoconf.h>
#include <zephyr/bluetooth/assigned_numbers.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/byteorder.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

static const uint8_t sd_name_dualkey[] = "DualKey";

static const struct bt_data ad_hid[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
	BT_DATA_BYTES(BT_DATA_GAP_APPEARANCE, BT_BYTES_LIST_LE16(BT_APPEARANCE_HID_KEYBOARD)),
	BT_DATA_BYTES(BT_DATA_UUID16_ALL, BT_UUID_16_ENCODE(BT_UUID_HIDS_VAL),
		      BT_UUID_16_ENCODE(BT_UUID_BAS_VAL)),
#if IS_ENABLED(CONFIG_DUALKEY_BT_ADV_NAME_IN_AD)
	BT_DATA(BT_DATA_NAME_COMPLETE, sd_name_dualkey, sizeof(sd_name_dualkey) - 1),
#endif
};

static struct bt_data sd_hid[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, sd_name_dualkey, sizeof(sd_name_dualkey) - 1),
};

int hog_adv_start(void)
{
	return bt_le_adv_start(BT_LE_ADV_CONN_FAST_1, ad_hid, ARRAY_SIZE(ad_hid), sd_hid,
			       ARRAY_SIZE(sd_hid));
}
