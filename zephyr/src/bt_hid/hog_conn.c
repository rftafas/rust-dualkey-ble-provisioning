/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * HID ACL: connection callbacks, SMP watchdog, pairing_confirm auth, adv restart.
 */

#include "hog_conn.h"
#include "hog_adv.h"

#include "app_hooks.h"
#include "dualkey_hid.h"
#include "led_app.h"

#include <errno.h>

#include <zephyr/autoconf.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/addr.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_PAIRING
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#if IS_ENABLED(CONFIG_BT_ESP32)
#include <esp_bt.h>
#endif

LOG_MODULE_REGISTER(hog_conn);

/* Minimum BT re-pair blue blink before hiding success (was CONFIG_DUALKEY_BT_PAIR_LED_MIN_MS). */
#define DUALKEY_BT_PAIR_LED_MIN_MS 2000

static struct bt_conn *hid_conn;
static atomic_t hid_adv_on;
static atomic_t hid_suspended;
static atomic_t pairing_mode;
static struct k_work_delayable smp_timeout_work;
/** Absolute uptime (k_uptime_get) deadline for BT re-pair mode; armed in hog_arm_pairing_session(). */
static int64_t s_pairing_deadline_ms;
/** When hog_arm_pairing_session() ran -- used to enforce DUALKEY_BT_PAIR_LED_MIN_MS after L2. */
static int64_t s_pairing_mode_since_ms;

static struct k_work_delayable pairing_success_led_off_work;

static struct k_work_delayable adv_restart_work;
static uint8_t adv_restart_retries;

static void pairing_timer_reschedule(void);

void hog_pairing_finalize(const char *cause)
{
	if (atomic_set(&pairing_mode, 0) != 0) {
		dualkey_led_set_bt_pairing(false);
		LOG_INF("BT pairing mode: ended (%s)", (cause != NULL) ? cause : "?");
	}
}

static void pairing_success_led_off_work_fn(struct k_work *work)
{
	ARG_UNUSED(work);

	hog_pairing_finalize("success -- peer bonded");
}

static void adv_restart_work_fn(struct k_work *work)
{
	ARG_UNUSED(work);

	if (atomic_get(&hid_suspended)) {
		adv_restart_retries = 0U;
		return;
	}
	if (!atomic_get(&pairing_mode) && !dualkey_hid_is_bonded()) {
		adv_restart_retries = 0U;
		return;
	}

	if (atomic_get(&hid_adv_on)) {
		(void)bt_le_adv_stop();
		atomic_set(&hid_adv_on, 0);
	}

	int ar = hog_adv_start();

	if (ar == 0) {
		atomic_set(&hid_adv_on, 1);
		adv_restart_retries = 0U;
		pairing_timer_reschedule();
		return;
	}

	if ((ar == -ENOMEM || ar == -EAGAIN) && adv_restart_retries < 8U) {
		adv_restart_retries++;
		LOG_WRN("HID adv restart retry %u in 200 ms (err=%d)", adv_restart_retries, ar);
		(void)k_work_reschedule(&adv_restart_work, K_MSEC(200));
		return;
	}

	LOG_WRN("HID adv restart deferred failed %d", ar);
	adv_restart_retries = 0U;
	pairing_timer_reschedule();
}

static void smp_timeout_fn(struct k_work *work)
{
	ARG_UNUSED(work);

	if (!atomic_get(&pairing_mode)) {
		return;
	}

	const int64_t now = k_uptime_get();

	if (now >= s_pairing_deadline_ms) {
		(void)k_work_cancel_delayable(&smp_timeout_work);
		hog_pairing_finalize("timeout");
		hog_stop_adv_and_disconnect();
		if (!atomic_get(&hid_suspended) && dualkey_hid_is_bonded()) {
			int ar = hog_adv_start();

			if (ar != 0) {
				LOG_WRN("HID adv restart after pairing mode timeout failed %d", ar);
			} else {
				atomic_set(&hid_adv_on, 1);
			}
		}
		return;
	}

	if (hid_conn != NULL) {
		LOG_WRN("BT pairing: SMP timeout -- disconnect");
		(void)bt_conn_disconnect(hid_conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
		return;
	}

	pairing_timer_reschedule();
}

static void pairing_timer_reschedule(void)
{
	if (!atomic_get(&pairing_mode)) {
		return;
	}

	const int64_t now = k_uptime_get();
	const int64_t remain_mode = s_pairing_deadline_ms - now;
	uint32_t delay_ms;

	if (remain_mode <= 0) {
		delay_ms = 0U;
	} else if (hid_conn != NULL) {
		const int64_t stall = (int64_t)CONFIG_DUALKEY_BT_PAIR_SMP_STALL_MS;

		delay_ms = (uint32_t)MIN(stall, remain_mode);
	} else {
		delay_ms = (uint32_t)remain_mode;
	}

	if (delay_ms == 0U) {
		(void)k_work_reschedule(&smp_timeout_work, K_NO_WAIT);
	} else {
		delay_ms = MAX(delay_ms, 1U);
		(void)k_work_reschedule(&smp_timeout_work, K_MSEC(delay_ms));
	}
}

static void hid_auth_cancel(struct bt_conn *conn)
{
	ARG_UNUSED(conn);
	LOG_DBG("BT auth: cancel");
}

static void hid_pairing_confirm(struct bt_conn *conn)
{
	int err = bt_conn_auth_pairing_confirm(conn);

	if (err != 0) {
		LOG_WRN("bt_conn_auth_pairing_confirm failed %d", err);
	}
}

static struct bt_conn_auth_cb hid_auth_cb = {
	.pairing_confirm = hid_pairing_confirm,
	.cancel = hid_auth_cancel,
};

static void hid_connected(struct bt_conn *conn, uint8_t err)
{
	char peer[BT_ADDR_LE_STR_LEN];

	bt_addr_le_to_str(bt_conn_get_dst(conn), peer, sizeof(peer));

	if (err != 0U) {
		LOG_WRN("BT HID: connect failed peer=%s hci_err=0x%02x %s",
			peer, err, bt_hci_err_to_str(err));
		return;
	}

	LOG_INF("BT HID: connected peer=%s", peer);

	if (atomic_get(&hid_suspended)) {
		/* Do not disconnect: same ACL also carries the Espressif provisioning GATT --
		 * see journal "BLE prov drops immediately (HCI 0x16)".
		 */
		LOG_DBG("HID: ignore connection while provisioning (prov stack owns ACL)");
		return;
	}
	if (hid_conn != NULL) {
		(void)bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
		return;
	}
	hid_conn = bt_conn_ref(conn);
	if (atomic_get(&hid_adv_on)) {
		(void)bt_le_adv_stop();
		atomic_set(&hid_adv_on, 0);
	}
#if IS_ENABLED(CONFIG_BT_ESP32)
	(void)esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_CONN_HDL0, 9);
#endif
	if (bt_conn_set_security(conn, BT_SECURITY_L2) != 0) {
		LOG_WRN("bt_conn_set_security failed");
	}
	if (atomic_get(&pairing_mode)) {
		LOG_DBG("BT pairing: peer connected -- waiting for SMP");
		pairing_timer_reschedule();
	}
}

static void hid_disconnected(struct bt_conn *conn, uint8_t reason)
{
	char peer[BT_ADDR_LE_STR_LEN];

	bt_addr_le_to_str(bt_conn_get_dst(conn), peer, sizeof(peer));
	LOG_INF("BT HID: disconnected peer=%s reason=0x%02x %s",
		peer, reason, bt_hci_err_to_str(reason));

	if (conn == hid_conn) {
		bt_conn_unref(hid_conn);
		hid_conn = NULL;
	}
	(void)k_work_cancel_delayable(&adv_restart_work);
	(void)k_work_cancel_delayable(&smp_timeout_work);
	if (atomic_get(&pairing_mode) && !atomic_get(&hid_suspended)) {
		/* Immediate bt_le_adv_start() often returns -ENOMEM right after ACL teardown
		 * on ESP32; defer restart and always re-arm the pairing timer so LEDs/session
		 * do not stall with no watchdog.
		 */
		adv_restart_retries = 0U;
		pairing_timer_reschedule();
		(void)k_work_reschedule(&adv_restart_work, K_MSEC(80));
	} else if (!atomic_get(&pairing_mode) && !atomic_get(&hid_suspended) &&
		   dualkey_hid_is_bonded()) {
		/* Bonded host may reconnect; resume connectable advertising after disconnect. */
		adv_restart_retries = 0U;
		(void)k_work_reschedule(&adv_restart_work, K_MSEC(80));
	}
}

static void hid_security_changed(struct bt_conn *conn, bt_security_t level, enum bt_security_err err)
{
	ARG_UNUSED(conn);

	if (!err && level >= BT_SECURITY_L2) {
		(void)k_work_cancel_delayable(&adv_restart_work);
		adv_restart_retries = 0U;
		(void)k_work_cancel_delayable(&smp_timeout_work);
		if (atomic_get(&pairing_mode)) {
			(void)settings_save();

#if DUALKEY_BT_PAIR_LED_MIN_MS > 0
			{
				const int64_t now = k_uptime_get();
				int64_t elapsed = now - s_pairing_mode_since_ms;
				int64_t wait = (int64_t)DUALKEY_BT_PAIR_LED_MIN_MS - elapsed;

				if (wait > 0) {
					(void)k_work_reschedule(&pairing_success_led_off_work, K_MSEC((uint32_t)wait));
				} else {
					hog_pairing_finalize("success -- peer bonded");
				}
			}
#else
			hog_pairing_finalize("success -- peer bonded");
#endif
		}
	}
}

BT_CONN_CB_DEFINE(hid_conn_cb) = {
	.connected = hid_connected,
	.disconnected = hid_disconnected,
	.security_changed = hid_security_changed,
};

void hog_stop_adv_and_disconnect(void)
{
	(void)k_work_cancel_delayable(&adv_restart_work);
	adv_restart_retries = 0U;
	(void)k_work_cancel_delayable(&smp_timeout_work);
	(void)k_work_cancel_delayable(&pairing_success_led_off_work);
	if (atomic_get(&hid_adv_on)) {
		(void)bt_le_adv_stop();
		atomic_set(&hid_adv_on, 0);
	}
	if (hid_conn != NULL) {
		(void)bt_conn_disconnect(hid_conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
	}
}

void hog_arm_pairing_session(void)
{
	if (!atomic_get(&pairing_mode)) {
		return;
	}

	adv_restart_retries = 0U;
	s_pairing_mode_since_ms = k_uptime_get();
	s_pairing_deadline_ms = k_uptime_get() + (int64_t)CONFIG_DUALKEY_BT_PAIR_MODE_TIMEOUT_MS;
	pairing_timer_reschedule();
}

bool hog_pairing_mode(void)
{
	return atomic_get(&pairing_mode) != 0;
}

void hog_set_pairing_mode(bool on)
{
	atomic_set(&pairing_mode, on ? 1 : 0);
}

bool hog_is_suspended(void)
{
	return atomic_get(&hid_suspended) != 0;
}

void hog_set_suspended(bool suspended)
{
	atomic_set(&hid_suspended, suspended ? 1 : 0);
}

struct bt_conn *hog_hid_conn(void)
{
	return hid_conn;
}

void hog_wait_hid_acl_cleared(unsigned int timeout_ms)
{
	uint32_t t0 = k_uptime_get_32();

	while (hid_conn != NULL) {
		if ((k_uptime_get_32() - t0) >= timeout_ms) {
			LOG_WRN("HID: ACL still up after %u ms (provisioning BLE adv may fail)", timeout_ms);
			return;
		}
		k_sleep(K_MSEC(10));
	}
}

bool hog_adv_is_on(void)
{
	return atomic_get(&hid_adv_on) != 0;
}

void hog_set_adv_on(bool on)
{
	atomic_set(&hid_adv_on, on ? 1 : 0);
}

void hog_conn_init(void)
{
	k_work_init_delayable(&smp_timeout_work, smp_timeout_fn);
	k_work_init_delayable(&adv_restart_work, adv_restart_work_fn);
	k_work_init_delayable(&pairing_success_led_off_work, pairing_success_led_off_work_fn);

	if (bt_conn_auth_cb_register(&hid_auth_cb) != 0) {
		LOG_WRN("bt_conn_auth_cb_register failed");
	}
}
