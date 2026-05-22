/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Button events, boot timing, and STA IPv4 readiness → policy → explicit
 * commands (LED, Wi‑Fi join, provisioning, HID, MQTT).
 */

#include "app_coordinator.h"

#include <zephyr/autoconf.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/util.h>

#include <esp_wifi.h>

#include "buttons.h"
#include "bt_hid/dualkey_hid.h"
#include "dualkey_mqtt.h"
#include "dualkey_wifi_sta.h"
#include "esp_prov/esp_prov.h"
#include "led_app.h"
#include "mqtt_settings.h"

LOG_MODULE_REGISTER(app_coord, CONFIG_LOG_DEFAULT_LEVEL);

#define PROV_WQ_STACK_SIZE 6144

static K_THREAD_STACK_DEFINE(prov_wq_stack, PROV_WQ_STACK_SIZE);
static struct k_work_q prov_wq;
static struct k_work prov_work;

/** Boot-time STA join from NVS: WAIT_DELAY → optional connect → WAIT_IPV4 → DONE. */
enum {
	WB_WAIT_DELAY = 0,
	WB_WAIT_IPV4,
	WB_DONE,
};

static int s_wifi_boot_phase;
static uint32_t s_wifi_boot_deadline_ms;

static void wifi_boot_cancel(void)
{
	s_wifi_boot_phase = WB_DONE;
	dualkey_led_set_wifi_degraded(false);
}

static void wifi_boot_poll(void)
{
	uint32_t now = k_uptime_get_32();

	if (s_wifi_boot_phase == WB_DONE) {
		return;
	}
	if (app_provisioning_is_busy()) {
		wifi_boot_cancel();
		return;
	}

	if (s_wifi_boot_phase == WB_WAIT_DELAY) {
		if (now < s_wifi_boot_deadline_ms) {
			return;
		}
		if (dualkey_wifi_sta_ipv4_ready()) {
			s_wifi_boot_phase = WB_DONE;
			return;
		}
		if (!dualkey_wifi_sta_has_saved_credentials()) {
			s_wifi_boot_phase = WB_DONE;
			return;
		}
		if (dualkey_wifi_sta_connect_saved() != 0) {
			dualkey_led_set_wifi_degraded(true);
			s_wifi_boot_phase = WB_DONE;
			return;
		}
		s_wifi_boot_phase = WB_WAIT_IPV4;
		s_wifi_boot_deadline_ms = now + (uint32_t)CONFIG_DUALKEY_WIFI_BOOT_IPV4_TIMEOUT_MS;
		return;
	}

	if (s_wifi_boot_phase == WB_WAIT_IPV4) {
		if (dualkey_wifi_sta_ipv4_ready()) {
			dualkey_led_set_wifi_degraded(false);
			s_wifi_boot_phase = WB_DONE;
			return;
		}
		if (now >= s_wifi_boot_deadline_ms) {
			dualkey_led_set_wifi_degraded(true);
			s_wifi_boot_phase = WB_DONE;
		}
	}
}

bool app_provisioning_is_busy(void)
{
	return k_work_busy_get(&prov_work) != 0;
}

static void factory_reset_and_reboot(void)
{
	esp_err_t w = esp_wifi_restore();

	if (w != ESP_OK) {
		LOG_WRN("Factory reset: esp_wifi_restore() -> %d", (int)w);
	}
#if defined(DUALKEY_APP_LIFECYCLE_LOG)
	LOG_INF("Factory reset — clearing WiFi/MQTT/bonds, rebooting");
#endif
	dualkey_mqtt_settings_factory_reset();
	(void)bt_unpair(BT_ID_DEFAULT, BT_ADDR_LE_ANY);
	(void)settings_save();
	LOG_WRN("Factory reset: WiFi + MQTT + BLE bonds cleared — rebooting");
	sys_reboot(SYS_REBOOT_COLD);
}

void app_coordinator_on_provisioning_started(void)
{
	wifi_boot_cancel();
	dualkey_led_set_provisioning(true);
}

void app_coordinator_on_provisioning_finished(int esp_prov_result)
{
	/* Session ended: same hook for OK, session timeout, user cancel, or other errors. */
	(void)esp_prov_result;

	dualkey_led_set_provisioning(false);
	buttons_resync();
}

static void prov_work_handler(struct k_work *work)
{
	int result;

	ARG_UNUSED(work);

	app_coordinator_on_provisioning_started();
#if IS_ENABLED(CONFIG_BUTTONS_IRQ_PROV_CANCEL)
	buttons_provisioning_active_set(true);
#endif
	result = esp_prov_run_logged();
#if IS_ENABLED(CONFIG_BUTTONS_IRQ_PROV_CANCEL)
	buttons_provisioning_active_set(false);
#endif
	app_coordinator_on_provisioning_finished(result);
}

/**
 * Short press: normal operation only — suspended during Wi‑Fi provisioning and during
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
}

static void handle_button_events(button_event_t *events, size_t n_ev)
{
	bool long_press_btn0;

	/*
	 * Suppress press-edge "short" handling only after a long-hold key0 that actually
	 * starts provisioning — not when LONG_0 is ignored (e.g. BT pairing active).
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
				LOG_INF("Wi‑Fi provisioning gesture ignored — BT pairing active "
					"(long-hold key 1 to cancel pairing)");
				break;
			}
			if (k_work_busy_get(&prov_work) != 0) {
				LOG_WRN("Provisioning already running");
				break;
			}
#if defined(DUALKEY_APP_LIFECYCLE_LOG)
			LOG_INF("Starting WiFi provisioning session");
#endif
#if IS_ENABLED(CONFIG_BUTTONS_IRQ_PROV_CANCEL)
			buttons_provisioning_active_set(true);
#endif
			k_work_submit_to_queue(&prov_wq, &prov_work);
			break;
		case BUTTON_EV_SINGLE_LONG_1:
			if (app_provisioning_is_busy()) {
				LOG_INF("BT re-pair gesture ignored — Wi‑Fi provisioning active");
				break;
			}
			if (dualkey_hid_pairing_mode_active()) {
				LOG_INF("Cancelling BT pairing — long-hold key 1");
				dualkey_bt_repair_cancel();
			} else {
#if defined(DUALKEY_APP_LIFECYCLE_LOG)
				LOG_INF("BT re-pair / pairing mode");
#endif
				dualkey_bt_repair_start();
			}
			break;
		case BUTTON_EV_BOTH_LONG:
			factory_reset_and_reboot();
			break;
		case BUTTON_EV_PRESS_EDGE_0:
			if (k_work_busy_get(&prov_work) != 0) {
				if (esp_prov_user_cancel_may_run()) {
					LOG_INF("Cancel: short press key 0 (provisioning active)");
					esp_prov_cancel();
				} else {
					LOG_INF("Cancel: ignored — wait for session ready + cooldown "
						"(see \"Provisioning session ready\" log)");
				}
				break;
			}
			if (!long_press_btn0) {
#if IS_ENABLED(CONFIG_DUALKEY_LOG_KEY_PRESS)
				if (dualkey_hid_pairing_mode_active()) {
					LOG_INF("key: short press 0 — ignored (BT pairing)");
				} else {
					LOG_INF("key: short press 0");
				}
#endif
				policy_key_short_press(0U);
				if (!app_provisioning_is_busy() && !dualkey_hid_pairing_mode_active()) {
					dualkey_hid_send_digit(true);
				}
			}
			break;
		case BUTTON_EV_PRESS_EDGE_1:
			if (k_work_busy_get(&prov_work) != 0) {
				if (esp_prov_user_cancel_may_run()) {
					LOG_INF("Cancel: short press key 1 (provisioning active)");
					esp_prov_cancel();
				} else {
					LOG_INF("Cancel: ignored — wait for session ready + cooldown "
						"(see \"Provisioning session ready\" log)");
				}
			} else {
				if (dualkey_hid_pairing_mode_active()) {
					LOG_INF("Cancelling BT pairing — short press key 1");
					dualkey_bt_repair_cancel();
					break;
				}
#if IS_ENABLED(CONFIG_DUALKEY_LOG_KEY_PRESS)
				LOG_INF("key: short press 1");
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

void app_coordinator_init(void)
{
	k_work_queue_start(&prov_wq, prov_wq_stack, K_THREAD_STACK_SIZEOF(prov_wq_stack),
			   K_PRIO_PREEMPT(10), NULL);
	k_work_init(&prov_work, prov_work_handler);

	s_wifi_boot_phase = WB_WAIT_DELAY;
	s_wifi_boot_deadline_ms = k_uptime_get_32() + (uint32_t)CONFIG_DUALKEY_WIFI_BOOT_DELAY_MS;
}

void app_coordinator_run_step(void)
{
	static button_event_t events[8];
	size_t n_ev;
	const bool gestures = true;

	buttons_poll(BUTTONS_POLL_MS, gestures, events, ARRAY_SIZE(events), &n_ev);
	handle_button_events(events, n_ev);
	wifi_boot_poll();
	dualkey_led_poll();
	k_sleep(K_MSEC(BUTTONS_POLL_MS));
}
