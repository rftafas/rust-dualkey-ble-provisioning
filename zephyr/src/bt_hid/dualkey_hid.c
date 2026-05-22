/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * BLE HID public API: orchestrates hog_gatt, hog_adv, hog_conn.
 */

#include "dualkey_hid.h"

#include "app_diag.h"
#include "app_hooks.h"
#include "hog_adv.h"
#include "hog_conn.h"
#include "hog_gatt.h"
#include "hog_identity.h"
#include "led_app.h"

#include <string.h>

#include <zephyr/autoconf.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_BLE_HID
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

LOG_MODULE_REGISTER(dualkey_hid);

#define HID_KEY_0 0x27U
#define HID_KEY_1 0x1EU

static bool hid_eligible_for_connectable_adv(void)
{
	if (hog_is_suspended()) {
		return false;
	}
	if (hog_pairing_mode()) {
		return true;
	}
	return dualkey_hid_is_bonded();
}

/** Starts connectable legacy adv when bonded or pairing; no-op otherwise. */
static bool hid_connectable_adv_start_if_eligible(void)
{
	int err;

	if (!hid_eligible_for_connectable_adv()) {
		return false;
	}
	err = hog_adv_start();
	if (err != 0) {
		LOG_ERR("HID advertising failed %d", err);
		return false;
	}
	hog_set_adv_on(true);
	return true;
}

void dualkey_hid_init(void)
{
	hog_conn_init();
	if (hog_is_suspended()) {
		return;
	}
	if (hid_connectable_adv_start_if_eligible()) {
		LOG_INF("BT HID: advertising as DualKey (bonded host can reconnect)");
	} else {
		LOG_INF("BT HID: no saved bond -- advertising off (long-hold key 1 to pair)");
	}
}

void dualkey_hid_suspend_for_provisioning(void)
{
	hog_set_suspended(true);
	hog_pairing_finalize("provisioning started -- BT yields");
	hog_stop_adv_and_disconnect();
}

void dualkey_hid_resume_after_provisioning(void)
{
	int err;

	hog_set_suspended(false);
	err = bt_set_name("DualKey");
	if (err != 0) {
		LOG_WRN("bt_set_name DualKey failed %d", err);
	}
	if (hid_connectable_adv_start_if_eligible()) {
		LOG_INF("BT HID: advertising resumed (bonded host can reconnect)");
	}
}

void dualkey_hid_send_digit(bool digit_zero_for_button1)
{
	struct bt_conn *c = hog_hid_conn();
	uint8_t key = digit_zero_for_button1 ? HID_KEY_0 : HID_KEY_1;
	uint8_t rpt[8] = {0};

	if (c == NULL || hog_is_suspended()) {
		return;
	}
	if (bt_conn_get_security(c) < BT_SECURITY_L2) {
		return;
	}
	rpt[2] = key;
	(void)bt_gatt_notify(c, &dualkey_hog_svc.attrs[HID_INPUT_NOTIFY_ATTR_IDX], rpt, sizeof(rpt));
	k_sleep(K_MSEC(25));
	memset(rpt, 0, sizeof(rpt));
	(void)bt_gatt_notify(c, &dualkey_hog_svc.attrs[HID_INPUT_NOTIFY_ATTR_IDX], rpt, sizeof(rpt));
}

bool dualkey_hid_is_connected(void)
{
	return hog_hid_conn() != NULL && !hog_is_suspended();
}

static void bond_count_cb(const struct bt_bond_info *info, void *user_data)
{
	ARG_UNUSED(info);

	(*(unsigned int *)user_data)++;
}

bool dualkey_hid_is_bonded(void)
{
	unsigned int n = 0;

	bt_foreach_bond(BT_ID_DEFAULT, bond_count_cb, &n);
	return n > 0U;
}

bool dualkey_hid_pairing_mode_active(void)
{
	return hog_pairing_mode();
}

void dualkey_bt_repair_start(void)
{
	int err;

	if (app_provisioning_is_busy()) {
		LOG_WRN("BT re-pair: provisioning active -- ignored");
		return;
	}

	hog_stop_adv_and_disconnect();

	(void)bt_unpair(BT_ID_DEFAULT, BT_ADDR_LE_ANY);
	(void)dualkey_hid_identity_rotate();
	(void)settings_save();

	hog_set_pairing_mode(true);
	dualkey_led_set_bt_pairing(true);

	err = bt_set_name("DualKey");
	if (err != 0) {
		LOG_WRN("bt_set_name %d", err);
	}

	err = hog_adv_start();
	if (err == 0) {
		hog_set_adv_on(true);
		hog_arm_pairing_session();
		LOG_INF("BT pairing mode: waiting for host (advertising as 'DualKey' for %u s)",
			(unsigned int)(CONFIG_DUALKEY_BT_PAIR_MODE_TIMEOUT_MS / 1000U));
	} else {
		LOG_ERR("BT re-pair: adv start %d", err);
		hog_pairing_finalize("adv start failed");
	}
}

void dualkey_bt_repair_cancel(void)
{
	int err;

	if (!hog_pairing_mode()) {
		return;
	}
	if (app_provisioning_is_busy()) {
		LOG_WRN("BT re-pair: cancel ignored (provisioning active)");
		return;
	}

	hog_pairing_finalize("cancelled by user");
	hog_stop_adv_and_disconnect();

	if (hog_is_suspended()) {
		return;
	}

	err = bt_set_name("DualKey");
	if (err != 0) {
		LOG_WRN("bt_set_name DualKey failed %d", err);
	}

	if (hid_connectable_adv_start_if_eligible()) {
		LOG_INF("BT re-pair: cancelled -- advertising (bonded)");
	}
}

void dualkey_hid_periodic_ensure_adv(uint32_t retry_interval_ms)
{
	static uint32_t s_ble_next_attempt_ms;
	uint32_t now = k_uptime_get_32();
	int err;

	if (hog_is_suspended() || hog_pairing_mode()) {
		return;
	}
	if (!dualkey_hid_is_bonded()) {
		return;
	}
	if (dualkey_hid_is_connected()) {
		return;
	}
	if (hog_adv_is_on()) {
		return;
	}

	if ((int32_t)(now - s_ble_next_attempt_ms) < 0) {
		return;
	}

	s_ble_next_attempt_ms = now + retry_interval_ms;

	err = hog_adv_start();
	if (err == 0) {
		hog_set_adv_on(true);
		LOG_INF("BT HID: advertising restarted (bonded host can reconnect)");
	} else {
		LOG_DBG("HID adv periodic ensure: hog_adv_start rc=%d", err);
	}
}
