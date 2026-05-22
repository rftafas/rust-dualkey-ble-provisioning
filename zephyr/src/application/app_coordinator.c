/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Button events, boot timing, and STA IPv4 readiness -> policy -> explicit
 * commands (LED, Wi-Fi join, provisioning, HID, MQTT).
 */

#include "app_coordinator.h"
#include "app_diag.h"

#include <zephyr/autoconf.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_APP_CONTROLLER
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include <esp_wifi.h>
#include <zephyr/net/wifi_credentials.h>

#include "buttons.h"
#include "bt_hid/dualkey_hid.h"
#include "bt_hid/hog_conn.h"
#include "dualkey_mqtt.h"
#include "dualkey_esp_prov_session.h"
#include "dualkey_wifi_sta.h"
#include "esp_prov.h"
#include "led_app.h"
#include "mqtt_http.h"

LOG_MODULE_REGISTER(app_coord);

/* Boot STA timing (were CONFIG_DUALKEY_WIFI_BOOT_*). */
#define DUALKEY_WIFI_BOOT_DELAY_MS       2500U
#define DUALKEY_WIFI_BOOT_IPV4_TIMEOUT_MS 30000U

#define PROV_WQ_STACK_SIZE 6144

static K_THREAD_STACK_DEFINE(app_coord_stack, CONFIG_DUALKEY_APP_THREAD_STACK_SIZE);
static struct k_thread app_coord_thread;

static K_THREAD_STACK_DEFINE(prov_wq_stack, PROV_WQ_STACK_SIZE);
static struct k_work_q prov_wq;
static struct k_work prov_work;
/** Set with provisioning LED for the whole UI/API session (start -> dualkey_esp_prov_session_run returns). */
static atomic_t s_prov_session_active;
/** Edge-detect BT re-pair so we stop/start operation services across all exit paths. */
static bool s_pairing_active_prev;

/**
 * Operation-mode services (MQTT client + MQTT-settings HTTP UI) run only outside
 * provisioning and BT re-pair. The coordinator owns the boundary so the subsystems
 * themselves stay decoupled from those modes.
 */
static void operation_services_stop(void)
{
	mqtt_http_stop();
	dualkey_mqtt_stop();
}

static void operation_services_start(void)
{
	dualkey_mqtt_start();
	mqtt_http_start();
}

/**
 * Modal-exit transition (Wi-Fi provisioning ends, BT re-pair ends): single INF line marking
 * the "back to normal" point. Boot path keeps the bare operation_services_start() because a
 * cold start is not a resume.
 */
static void resume_normal_operation(void)
{
	operation_services_start();
	LOG_INF("Resuming normal operation");
}

/**
 * Wi-Fi STA offline retry policy: independent of BLE state.
 *
 * While wifi_credentials has a saved profile but the STA does not have a usable
 * IPv4, the coordinator re-issues NET_REQUEST_WIFI_CONNECT_STORED at
 * s_retry_interval_ms cadence (passed from main.c). The first attempt is
 * delayed by DUALKEY_WIFI_BOOT_DELAY_MS after boot / after provisioning
 * exits so the radio settles before a join request.
 *
 * - s_wifi_next_attempt_ms: absolute k_uptime_get_32() deadline for the next
 *   connect_saved() call. Advanced only when an attempt actually runs.
 * - s_wifi_ipv4_watch_active / s_wifi_ipv4_watch_start_ms: armed after a
 *   connect_saved() that returned 0; if no IPv4 within
 *   DUALKEY_WIFI_BOOT_IPV4_TIMEOUT_MS, latch the yellow Wi-Fi pixel.
 * - s_wifi_boot_yellow_latch: same product behavior as before
 *   (connectivity_led_apply still consumes it).
 */
static uint32_t s_wifi_next_attempt_ms;
static bool s_wifi_ipv4_watch_active;
static uint32_t s_wifi_ipv4_watch_start_ms;
/** Boot/retry path: yellow Wi-Fi pixel until IPv4 or cleared when IPv4 appears (coordinator policy). */
static bool s_wifi_boot_yellow_latch;

/** Rate-limited: saved credentials but STA not associated (field / degraded connectivity). */
static bool s_wifi_saved_offline_degraded;
static uint32_t s_wifi_saved_offline_last_warn_ms;

/** STA reconnect + BLE HID adv-recovery cadence (from main.c app_coordinator_init arg). */
static uint32_t s_retry_interval_ms;

static void wifi_boot_cancel(void)
{
	/*
	 * Provisioning starts: the routine will reconfigure the radio (STA disconnect -> SoftAP).
	 * Defer the next STA join attempt by the boot delay so the stack settles after provisioning
	 * exits, and clear the IPv4 watch + yellow latch (LED policy is owned elsewhere).
	 */
	s_wifi_next_attempt_ms = k_uptime_get_32() + DUALKEY_WIFI_BOOT_DELAY_MS;
	s_wifi_ipv4_watch_active = false;
	s_wifi_boot_yellow_latch = false;
}

/**
 * Product spec combined status hue from live Wi-Fi IPv4 + BLE HID link (not NVS alone).
 */
static void connectivity_status_rgb(uint8_t *r, uint8_t *g, uint8_t *b)
{
	const bool wifi_ipv4 = dualkey_wifi_sta_ipv4_ready();
	const bool hid = dualkey_hid_is_connected();

	if (wifi_ipv4) {
		s_wifi_boot_yellow_latch = false;
	}

	if (wifi_ipv4 && hid) {
		*r = 0U;
		*g = 80U;
		*b = 0U;
	} else if (wifi_ipv4) {
		*r = 80U;
		*g = 40U;
		*b = 0U;
	} else if (hid) {
		*r = 80U;
		*g = 80U;
		*b = 0U;
	} else {
		*r = 80U;
		*g = 0U;
		*b = 0U;
	}
}

static void connectivity_led_apply(void)
{
	uint8_t r, g, b;

	connectivity_status_rgb(&r, &g, &b);
	dualkey_led_set_status_hue(r, g, b);
}

#if CONFIG_DUALKEY_LED_AUTO_OFF_MS > 0
struct auto_off_ctx {
	struct k_work_delayable work;
	uint8_t key_idx;
};

static struct auto_off_ctx s_auto_off[2];

static void auto_off_work_fn(struct k_work *work)
{
	struct k_work_delayable *dwork = k_work_delayable_from_work(work);
	struct auto_off_ctx *ctx = CONTAINER_OF(dwork, struct auto_off_ctx, work);
	uint8_t key_idx = ctx->key_idx;

	if (key_idx > 1U) {
		return;
	}
	if (!dualkey_led_logical_get(key_idx)) {
		return;
	}
	dualkey_led_set_key_logical(key_idx, false);
	dualkey_mqtt_publish_led(key_idx, false);
}

static void auto_off_arm(uint8_t key_idx)
{
	if (key_idx > 1U) {
		return;
	}
	(void)k_work_reschedule(&s_auto_off[key_idx].work, K_MSEC(CONFIG_DUALKEY_LED_AUTO_OFF_MS));
}

static void auto_off_init(void)
{
	for (uint8_t i = 0U; i < 2U; i++) {
		s_auto_off[i].key_idx = i;
		k_work_init_delayable(&s_auto_off[i].work, auto_off_work_fn);
	}
}
#else
static void auto_off_arm(uint8_t key_idx)
{
	ARG_UNUSED(key_idx);
}

static void auto_off_init(void)
{
}
#endif

static void connectivity_saved_not_online_warn(void)
{
	uint32_t now = k_uptime_get_32();

	if (app_provisioning_is_busy() || dualkey_hid_pairing_mode_active()) {
		s_wifi_saved_offline_degraded = false;
		return;
	}
	if (!dualkey_wifi_sta_has_saved_credentials()) {
		s_wifi_saved_offline_degraded = false;
		return;
	}
	if (dualkey_wifi_sta_ipv4_ready() || dualkey_wifi_sta_associated()) {
		s_wifi_saved_offline_degraded = false;
		return;
	}
	if (!s_wifi_saved_offline_degraded ||
	    (now - s_wifi_saved_offline_last_warn_ms >= 60000U)) {
		LOG_WRN("Wi-Fi: saved credentials but not connected to AP (retrying every %u ms)",
			(unsigned int)s_retry_interval_ms);
		s_wifi_saved_offline_last_warn_ms = now;
	}
	s_wifi_saved_offline_degraded = true;
}

/**
 * Wi-Fi STA offline poll: independent of BLE. Eligibility = saved credentials and !IPv4.
 *
 * Runs every coordinator iteration. Throttled by s_wifi_next_attempt_ms so an actual
 * NET_REQUEST_WIFI_CONNECT_STORED is issued at most once per s_retry_interval_ms while offline.
 */
static void wifi_sta_offline_poll(void)
{
	uint32_t now = k_uptime_get_32();

	if (dualkey_wifi_sta_ipv4_ready()) {
		s_wifi_boot_yellow_latch = false;
		s_wifi_ipv4_watch_active = false;
		return;
	}

	/* Global pauses: do not advance the timer while blocked. */
	if (app_provisioning_is_busy() || dualkey_hid_pairing_mode_active()) {
		return;
	}

	if (!dualkey_wifi_sta_has_saved_credentials()) {
		s_wifi_boot_yellow_latch = false;
		s_wifi_ipv4_watch_active = false;
		return;
	}

	/* IPv4 watch armed by a previous rc==0: latch yellow if DHCP never appeared. */
	if (s_wifi_ipv4_watch_active &&
	    (now - s_wifi_ipv4_watch_start_ms) >= DUALKEY_WIFI_BOOT_IPV4_TIMEOUT_MS) {
		s_wifi_boot_yellow_latch = true;
		s_wifi_ipv4_watch_active = false;
	}

	if ((int32_t)(now - s_wifi_next_attempt_ms) < 0) {
		return;
	}

	/*
	 * STA is already between associate and DHCP -- connection is in flight.
	 * Arm the IPv4 watch and skip re-issuing connect_saved() (which would
	 * return -EALREADY and set the yellow latch for no reason).
	 */
	if (dualkey_wifi_sta_associated()) {
		if (!s_wifi_ipv4_watch_active) {
			s_wifi_ipv4_watch_active = true;
			s_wifi_ipv4_watch_start_ms = now;
		}
		return;
	}

	{
		int brc = dualkey_wifi_sta_connect_saved();

		LOG_INF("Wi-Fi: STA connect requested -- re-check in %u ms",
			(unsigned int)s_retry_interval_ms);
		if (brc == 0) {
			LOG_DBG("connect_saved accepted (rc=0; awaiting NET_EVENT_WIFI_CONNECT_RESULT, "
				"next attempt only fires if no IPv4)");
		} else {
			LOG_DBG("connect_saved sync failure rc=%d", brc);
		}
		if (brc != 0) {
			s_wifi_boot_yellow_latch = true;
			s_wifi_ipv4_watch_active = false;
		} else if (!s_wifi_ipv4_watch_active) {
			s_wifi_ipv4_watch_active = true;
			s_wifi_ipv4_watch_start_ms = now;
		}
	}

	s_wifi_next_attempt_ms = now + s_retry_interval_ms;
}

bool app_provisioning_is_busy(void)
{
	return atomic_get(&s_prov_session_active) != 0;
}

static void factory_reset_and_reboot(void)
{
	esp_err_t w = esp_wifi_restore();

	if (w != ESP_OK) {
		LOG_WRN("Factory reset: esp_wifi_restore() -> %d", (int)w);
	}
#if defined(DUALKEY_APP_LIFECYCLE_LOG)
	LOG_INF("Factory reset — clearing WiFi + bonds, rebooting");
#endif
	(void)wifi_credentials_delete_all();
	(void)bt_unpair(BT_ID_DEFAULT, BT_ADDR_LE_ANY);
	(void)settings_save();
	LOG_WRN("Factory reset: WiFi + BLE bonds cleared — rebooting");
	sys_reboot(SYS_REBOOT_COLD);
}

/** After HID disconnect, wait before handing off to provisioning (avoids bt_le_adv_start -ENOMEM). */
#define HID_ACL_DRAIN_TIMEOUT_MS 1500U

void app_coordinator_on_provisioning_started(void)
{
	/*
	 * Set session-active FIRST so wifi_sta_offline_poll() and
	 * dualkey_hid_periodic_ensure_adv() both gate immediately; no retry
	 * or adv-restart work fires during the quiesce sequence below.
	 */
	atomic_set(&s_prov_session_active, 1);
	wifi_boot_cancel();

	/* 1. Stop normal operation services (MQTT/HTTP sockets). */
	LOG_INF("App: stopping normal operation for provisioning");
	operation_services_stop();

	/*
	 * 2. Stop BT HID: suspend adv + drop any HID ACL.
	 * Provisioning owns the BLE radio from this point until
	 * app_coordinator_on_provisioning_finished() calls resume.
	 */
	LOG_INF("App: stopping BT HID for provisioning");
	dualkey_hid_suspend_for_provisioning();
	LOG_INF("App: draining HID ACL (max %u ms) before provisioning",
		(unsigned int)HID_ACL_DRAIN_TIMEOUT_MS);
	hog_wait_hid_acl_cleared(HID_ACL_DRAIN_TIMEOUT_MS);
	LOG_INF("App: HID ACL drain done");

	/*
	 * 3. Stop Wi-Fi STA: disconnect and wait until not associated so the
	 * SoftAP/APSTA bring-up inside provisioning does not race a live BSS.
	 */
	LOG_INF("App: stopping Wi-Fi STA for provisioning");
	dualkey_wifi_sta_prepare_for_provisioning();

	LOG_INF("App: radio quiesced -- handing off to provisioning");
	dualkey_led_set_provisioning(true);
}

void app_coordinator_on_provisioning_finished(int esp_prov_result)
{
	/* Session ended: same hook for OK, session timeout, user cancel, or other errors. */
	(void)esp_prov_result;

	dualkey_led_set_provisioning(false);
	atomic_set(&s_prov_session_active, 0);

	/*
	 * Product spec: provisioning always reboots on exit (success, timeout, cancel).
	 * SoftAP/BLE stack resources are not fully reclaimable in-process.
	 */
	LOG_INF("Provisioning session ended — rebooting");
	k_sleep(K_MSEC(150));
	sys_reboot(SYS_REBOOT_COLD);
}

static void prov_work_handler(struct k_work *work)
{
	int result;

	ARG_UNUSED(work);

	/* LED + session flag were set before submit; only the blocking API runs here. */
	result = dualkey_esp_prov_session_run();
#if IS_ENABLED(CONFIG_BUTTONS_IRQ_PROV_CANCEL)
	buttons_provisioning_active_set(false);
#endif
	app_coordinator_on_provisioning_finished(result);
}

/**
 * Short press: normal operation only -- suspended during Wi-Fi provisioning and during
 * BT re-pair (no key LED / MQTT from short press until those modes end).
 */
static void policy_key_short_press(uint8_t key_idx)
{
	bool next_on;

	if (key_idx > 1U) {
		return;
	}
	if (app_provisioning_is_busy() || dualkey_hid_pairing_mode_active()) {
		return;
	}

	next_on = !dualkey_led_logical_get(key_idx);
	dualkey_led_set_key_logical(key_idx, next_on);

	dualkey_mqtt_publish_press(key_idx);
	dualkey_mqtt_publish_led(key_idx, dualkey_led_logical_get(key_idx));
	auto_off_arm(key_idx);
}

static void handle_button_events(button_event_t *events, size_t n_ev)
{
	bool long_press_btn0;

	/*
	 * Suppress press-edge "short" handling only after a long-hold key0 that actually
	 * starts provisioning -- not when LONG_0 is ignored (e.g. BT pairing active).
	 */
	long_press_btn0 = false;
	for (size_t i = 0; i < n_ev; i++) {
		if (events[i] == BUTTON_EV_SINGLE_LONG_0 && !dualkey_hid_pairing_mode_active()) {
			long_press_btn0 = true;
			break;
		}
	}

	for (size_t i = 0; i < n_ev; i++) {
		switch (events[i]) {
		case BUTTON_EV_SINGLE_LONG_0:
			if (dualkey_hid_pairing_mode_active()) {
				LOG_INF("Wi-Fi provisioning gesture ignored -- BT pairing active "
					"(long-hold key 1 to cancel pairing)");
				break;
			}
			if (app_provisioning_is_busy()) {
				LOG_WRN("Provisioning already running");
				break;
			}
			LOG_WRN("Starting WiFi provisioning session");
#if IS_ENABLED(CONFIG_BUTTONS_IRQ_PROV_CANCEL)
			buttons_provisioning_active_set(true);
#endif
			app_coordinator_on_provisioning_started();
			/* Zephyr: returns 1 (or 2) when queued, 0 if already queued, negative errno on error. */
			{
				int wq_rc = k_work_submit_to_queue(&prov_wq, &prov_work);

				if (wq_rc < 0) {
					LOG_ERR("Provisioning work queue submit failed: %d", wq_rc);
#if IS_ENABLED(CONFIG_BUTTONS_IRQ_PROV_CANCEL)
					buttons_provisioning_active_set(false);
#endif
					app_coordinator_on_provisioning_finished(ESP_PROV_ERR_INTERNAL);
				}
			}
			break;
		case BUTTON_EV_SINGLE_LONG_1:
			if (app_provisioning_is_busy()) {
				LOG_INF("BT re-pair gesture ignored -- Wi-Fi provisioning active");
				break;
			}
			if (dualkey_hid_pairing_mode_active()) {
				LOG_INF("Cancelling BT pairing -- long-hold key 1");
				dualkey_bt_repair_cancel();
			} else {
				dualkey_bt_repair_start();
			}
			break;
		case BUTTON_EV_BOTH_LONG:
			factory_reset_and_reboot();
			break;
		case BUTTON_EV_PRESS_EDGE_0:
			if (app_provisioning_is_busy()) {
				LOG_INF("Cancel: short press key 0 (provisioning active)");
				esp_prov_cancel();
				break;
			}
			if (!long_press_btn0) {
#if IS_ENABLED(CONFIG_DUALKEY_LOG_KEY_PRESS)
				if (dualkey_hid_pairing_mode_active()) {
					LOG_DBG("key: short press 0 -- ignored (BT pairing)");
				} else {
					LOG_DBG("key: short press 0");
				}
#endif
				policy_key_short_press(0U);
				if (!app_provisioning_is_busy() && !dualkey_hid_pairing_mode_active()) {
					dualkey_hid_send_digit(true);
				}
			}
			break;
		case BUTTON_EV_PRESS_EDGE_1:
			if (app_provisioning_is_busy()) {
				LOG_DBG("Short press key 2 ignored during Wi-Fi provisioning "
					"(cancel is button 1 only)");
				break;
			} else {
				if (dualkey_hid_pairing_mode_active()) {
					LOG_INF("Cancelling BT pairing -- short press key 1");
					dualkey_bt_repair_cancel();
					break;
				}
#if IS_ENABLED(CONFIG_DUALKEY_LOG_KEY_PRESS)
				LOG_DBG("key: short press 1");
#endif
				policy_key_short_press(1U);
				if (!app_provisioning_is_busy() && !dualkey_hid_pairing_mode_active()) {
					dualkey_hid_send_digit(false);
				}
			}
			break;
		}
	}
}

/**
 * Stop/start operation services around BT re-pair. Edge-detected here so all exit paths
 * (gesture cancel, SMP timeout, successful pair) are handled uniformly without sprinkling
 * hooks across hog_conn.c.
 */
static void pairing_mode_track(void)
{
	bool active = dualkey_hid_pairing_mode_active();

	if (active == s_pairing_active_prev) {
		return;
	}
	s_pairing_active_prev = active;

	if (active) {
		operation_services_stop();
	} else if (!app_provisioning_is_busy()) {
		resume_normal_operation();
	}
}

/** One iteration: poll buttons, policy, periodic STA + BLE retries, LED strip, sleep. */
static void app_coordinator_iteration(void)
{
	static button_event_t events[8];
	size_t n_ev;
	const bool gestures = true;

	buttons_poll(BUTTONS_POLL_MS, gestures, events, ARRAY_SIZE(events), &n_ev);
	handle_button_events(events, n_ev);
	pairing_mode_track();
	/*
	 * Do not poll STA iface / IPv4 while SoftAP+BLE provisioning (or BT re-pair modal)
	 * is active -- periodic net_mgmt + IPv4 checks every ~50 ms contend with the radio
	 * and have been observed to prevent provisioning from completing reliably.
	 *
	 * The two periodic retries (wifi_sta_offline_poll / dualkey_hid_periodic_ensure_adv)
	 * are independent: each owns its own next-attempt deadline and does not branch on
	 * the other subsystem's link state. Order here is incidental.
	 */
	if (!app_provisioning_is_busy() && !dualkey_hid_pairing_mode_active()) {
		wifi_sta_offline_poll();
		dualkey_hid_periodic_ensure_adv(s_retry_interval_ms);
		dualkey_wifi_sta_try_log_post_prov_ipv4_once();
		connectivity_saved_not_online_warn();
		connectivity_led_apply();
	}
	dualkey_led_poll();
	k_sleep(K_MSEC(BUTTONS_POLL_MS));
}

static void app_coordinator_task(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

#if defined(DUALKEY_APP_LIFECYCLE_LOG)
	LOG_DBG("app: coordinator task running");
#endif

	while (true) {
		app_coordinator_iteration();
	}
}

void app_coordinator_init(uint32_t retry_interval_ms)
{
	s_retry_interval_ms = retry_interval_ms;

	k_work_queue_start(&prov_wq, prov_wq_stack, K_THREAD_STACK_SIZEOF(prov_wq_stack),
			   K_PRIO_PREEMPT(10), NULL);
	k_work_init(&prov_work, prov_work_handler);
	auto_off_init();

	k_thread_create(&app_coord_thread, app_coord_stack,
			K_THREAD_STACK_SIZEOF(app_coord_stack), app_coordinator_task, NULL, NULL, NULL,
			K_PRIO_PREEMPT(9), 0, K_NO_WAIT);
	k_thread_name_set(&app_coord_thread, "app-coordinator");

	/*
	 * First STA join attempt is delayed by the boot settle window; subsequent retries
	 * use s_retry_interval_ms while offline.
	 */
	s_wifi_next_attempt_ms = k_uptime_get_32() + DUALKEY_WIFI_BOOT_DELAY_MS;
	s_wifi_ipv4_watch_active = false;
	s_wifi_boot_yellow_latch = false;

	/*
	 * Boot enters operation mode by default (provisioning / BT re-pair are user-gestured).
	 * Each worker self-gates on STA IPv4 / configured broker, so this start is safe even
	 * before Wi-Fi boot connect completes.
	 */
	operation_services_start();
}
