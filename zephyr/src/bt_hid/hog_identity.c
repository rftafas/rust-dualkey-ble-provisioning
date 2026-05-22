/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * BLE static-random identity persisted in settings (rotate on BT re-pair).
 */

#include "hog_identity.h"

#include <errno.h>
#include <string.h>

#include <zephyr/autoconf.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_BLE_HID
#include <zephyr/logging/log.h>
#include <zephyr/random/random.h>
#include <zephyr/settings/settings.h>

LOG_MODULE_DECLARE(dualkey_hid);

#define LOCAL_ADDR_LEN 6U

static uint8_t s_local_addr[LOCAL_ADDR_LEN];
static bool s_local_addr_valid;

static void random_static_addr(uint8_t addr[LOCAL_ADDR_LEN])
{
	sys_rand_get(addr, LOCAL_ADDR_LEN);
	/* BLE static random: two MSBs of the most significant byte must be 0b11. */
	addr[5] = (uint8_t)((addr[5] & 0x3FU) | 0xC0U);
}

static int local_addr_settings_set(const char *name, size_t len, settings_read_cb read_cb,
				   void *cb_arg)
{
	const char *next;
	int rc;

	if (!settings_name_steq(name, "local_addr", &next) || next) {
		return -ENOENT;
	}
	if (len != LOCAL_ADDR_LEN) {
		return -EINVAL;
	}
	rc = read_cb(cb_arg, s_local_addr, LOCAL_ADDR_LEN);
	if (rc < 0) {
		return rc;
	}
	s_local_addr_valid = true;
	return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(dualkey_hid_identity, "dualkey/hid", NULL, local_addr_settings_set,
			       NULL, NULL);

static int apply_identity_addr(const uint8_t addr[LOCAL_ADDR_LEN])
{
	bt_addr_le_t le = {
		.type = BT_ADDR_LE_RANDOM,
	};

	memcpy(le.a.val, addr, LOCAL_ADDR_LEN);
	return bt_id_reset(BT_ID_DEFAULT, &le, NULL);
}

int dualkey_hid_identity_init(void)
{
	int err;

	if (!s_local_addr_valid) {
		random_static_addr(s_local_addr);
		s_local_addr_valid = true;
		err = settings_save_one("dualkey/hid/local_addr", s_local_addr, LOCAL_ADDR_LEN);
		if (err != 0) {
			LOG_WRN("local_addr settings save: %d", err);
		}
	}

	err = apply_identity_addr(s_local_addr);
	if (err != 0) {
		LOG_ERR("bt_id_reset failed: %d", err);
		return err;
	}

	LOG_INF("BT identity: static random %02x:%02x:%02x:%02x:%02x:%02x",
		s_local_addr[5], s_local_addr[4], s_local_addr[3], s_local_addr[2],
		s_local_addr[1], s_local_addr[0]);
	return 0;
}

int dualkey_hid_identity_rotate(void)
{
	int err;

	random_static_addr(s_local_addr);
	s_local_addr_valid = true;

	err = settings_save_one("dualkey/hid/local_addr", s_local_addr, LOCAL_ADDR_LEN);
	if (err != 0) {
		LOG_WRN("local_addr rotate save: %d", err);
	}

	err = apply_identity_addr(s_local_addr);
	if (err != 0) {
		LOG_ERR("bt_id_reset after rotate: %d", err);
		return err;
	}

	LOG_INF("BT identity rotated: %02x:%02x:%02x:%02x:%02x:%02x",
		s_local_addr[5], s_local_addr[4], s_local_addr[3], s_local_addr[2],
		s_local_addr[1], s_local_addr[0]);
	return 0;
}
