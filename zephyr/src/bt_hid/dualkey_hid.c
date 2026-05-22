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
#include "led_app.h"

#include <string.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

LOG_MODULE_REGISTER(dualkey_hid, CONFIG_LOG_DEFAULT_LEVEL);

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
#if defined(DUALKEY_APP_LIFECYCLE_LOG)
		LOG_INF("HID: no bond — connectable advertising off (long-hold key 1 to re-pair)");
#endif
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
#if defined(DUALKEY_APP_LIFECYCLE_LOG)
		LOG_INF("HID advertising as DualKey");
#endif
	}
}

void dualkey_hid_suspend_for_provisioning(void)
{
	hog_set_suspended(true);
	if (hog_pairing_mode()) {
		hog_set_pairing_mode(false);
		dualkey_led_set_bt_pairing(false);
	}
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
#if defined(DUALKEY_APP_LIFECYCLE_LOG)
		LOG_INF("HID advertising resumed");
#endif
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
		LOG_WRN("BT re-pair: provisioning active — ignored");
		return;
	}

	hog_stop_adv_and_disconnect();

	(void)bt_unpair(BT_ID_DEFAULT, BT_ADDR_LE_ANY);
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
#if defined(DUALKEY_APP_LIFECYCLE_LOG)
		LOG_INF("BT re-pair: advertising (bonds cleared)");
#endif
	} else {
		LOG_ERR("BT re-pair: adv start %d", err);
		hog_set_pairing_mode(false);
		dualkey_led_set_bt_pairing(false);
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

	hog_set_pairing_mode(false);
	dualkey_led_set_bt_pairing(false);
	hog_stop_adv_and_disconnect();

	if (hog_is_suspended()) {
		return;
	}

	err = bt_set_name("DualKey");
	if (err != 0) {
		LOG_WRN("bt_set_name DualKey failed %d", err);
	}

	if (hid_connectable_adv_start_if_eligible()) {
#if defined(DUALKEY_APP_LIFECYCLE_LOG)
		LOG_INF("BT re-pair: cancelled — advertising (bonded)");
#endif
	}
}
