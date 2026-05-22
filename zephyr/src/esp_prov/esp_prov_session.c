/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Zephyr LOG wrapper for esp_prov_run(): provisioning status / outcome when
 * module prov_session log level allows it. Keeps generic main free of strings.
 */

#include "esp_prov.h"
#include "esp_prov_internal.h"
#include "dualkey_wifi_sta.h"

#include <string.h>

#include <zephyr/autoconf.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_PROVISIONING
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(prov_session, CONFIG_DUALKEY_LOG_LEVEL_PROVISIONING);

/** Deferred so AP disable + driver teardown finish before STA join (ESP32 APSTA). */
#define STA_AFTER_PROV_DELAY_MS 1500

static struct k_work_delayable s_sta_after_prov_dwork;
static struct esp_wifi_credentials s_sta_after_prov_creds;
static bool s_sta_after_prov_inited;

static void sta_after_prov_work_fn(struct k_work *work)
{
	int cr;

	ARG_UNUSED(work);

	LOG_INF("Configuring Wi-Fi: post-provision deferred join (system workqueue)");
	/* #region radio-state checkpoint */
	dualkey_wifi_sta_log_radio_state("post-prov dwork entry");
	/* #endregion */
	cr = dualkey_wifi_sta_connect_credentials(&s_sta_after_prov_creds, true);
	/* #region radio-state checkpoint */
	dualkey_wifi_sta_log_radio_state("post-prov dwork after connect_credentials");
	/* #endregion */
	if (cr != 0) {
		LOG_WRN("Configuring Wi-Fi: post-provision connect failed rc=%d", cr);
	} else {
		LOG_INF("Configuring Wi-Fi: post-provision connect issued (async join)");
	}
}

int esp_prov_run_logged(void)
{
	struct esp_wifi_credentials creds;
	int err;

	if (!s_sta_after_prov_inited) {
		k_work_init_delayable(&s_sta_after_prov_dwork, sta_after_prov_work_fn);
		s_sta_after_prov_inited = true;
	}
	(void)k_work_cancel_delayable(&s_sta_after_prov_dwork);

	LOG_INF("Provisioning started");
#if IS_ENABLED(CONFIG_ESP_PROV_DIAG_EXTENDED) || IS_ENABLED(CONFIG_ESP_PROV_DIAG_PACKETS)
	LOG_WRN("PROV TRACE: open the USB port used for console (app.overlay: usb_serial), not UART0");
#endif
#if IS_ENABLED(CONFIG_ESP_PROV_DIAG_PACKETS)
	LOG_DBG("PROV packet trace: expect [prov-c] style lines on GATT/HTTP PDU paths");
#endif

	/*
	 * BT HID and Wi-Fi STA are already quiesced by
	 * app_coordinator_on_provisioning_started() before this work item runs.
	 * Provisioning owns both radios from here until its finished callback.
	 */
	err = esp_prov_run(&creds);
	switch (err) {
	case ESP_PROV_OK:
		/*
		 * Save credentials to Zephyr wifi_credentials NOW -- before
		 * the deferred connect -- so they survive reboot even if the
		 * device loses power in the delay window.
		 */
		{
			int sret = dualkey_wifi_sta_save_credentials(&creds);
			size_t slen = strnlen(creds.ssid, sizeof(creds.ssid));

			if (sret != 0) {
				LOG_ERR("Provisioning: wifi_credentials save failed: %d", sret);
			}
			LOG_INF("Provisioning done: ssid=\"%s\" (ssid_len=%u) -- credentials saved, "
				"STA join in %u ms",
				creds.ssid, (unsigned int)slen, (unsigned int)STA_AFTER_PROV_DELAY_MS);
		}
		memcpy(&s_sta_after_prov_creds, &creds, sizeof(s_sta_after_prov_creds));
		dualkey_wifi_sta_mark_post_prov_ipv4_pending();
		(void)k_work_reschedule(&s_sta_after_prov_dwork, K_MSEC(STA_AFTER_PROV_DELAY_MS));
		break;
	case ESP_PROV_ERR_NOT_IMPLEMENTED:
		LOG_WRN("Provisioning not available (build or transport)");
		break;
	case ESP_PROV_ERR_CANCELLED:
		LOG_WRN("Provisioning cancelled");
		break;
	case ESP_PROV_ERR_TIMEOUT:
		LOG_WRN("Provisioning timed out");
		break;
	default:
		LOG_ERR("Provisioning failed: %d", err);
		break;
	}

	return err;
}
