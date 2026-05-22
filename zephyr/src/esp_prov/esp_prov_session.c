/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Zephyr LOG wrapper for esp_prov_run(): provisioning status / outcome when
 * module esp_prov_sess log level allows it. Keeps generic main free of strings.
 */

#include "esp_prov.h"
#include "esp_prov_internal.h"
#include "dualkey_wifi_sta.h"

#include <string.h>

#include <zephyr/autoconf.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/wifi_mgmt.h>

LOG_MODULE_REGISTER(esp_prov_sess, CONFIG_LOG_DEFAULT_LEVEL);

/** Deferred so AP disable + driver teardown finish before STA join (ESP32 APSTA). */
#define STA_AFTER_PROV_DELAY_MS 1500

static struct k_work_delayable s_sta_after_prov_dwork;
static struct esp_wifi_credentials s_sta_after_prov_creds;
static bool s_sta_after_prov_inited;

static void sta_after_prov_work_fn(struct k_work *work)
{
	int cr;

	ARG_UNUSED(work);

	cr = dualkey_wifi_sta_connect_credentials(&s_sta_after_prov_creds);
	if (cr != 0) {
		LOG_WRN("STA connect after provisioning failed: %d", cr);
	}
}

/**
 * Drop STA link before a new provisioning session. After a successful run we may
 * have joined the home AP; BLE + SoftAP provisioning fights ESP32 coexistence
 * if STA is still associated (BLE disconnect churn, 0x13).
 */
static void dualkey_sta_disconnect_before_provisioning(void)
{
	struct net_if *sta = net_if_get_wifi_sta();
	int ret;

	if (sta == NULL) {
		return;
	}
	ret = net_mgmt(NET_REQUEST_WIFI_DISCONNECT, sta, NULL, 0);
	if (ret != 0) {
		LOG_DBG("STA disconnect before provisioning: %d (ok if already idle)", ret);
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
	dualkey_sta_disconnect_before_provisioning();

#if defined(ESP_PROV_USER_MILESTONES)
	LOG_INF("Provisioning started");
#endif
#if IS_ENABLED(CONFIG_ESP_PROV_DIAG_EXTENDED) || IS_ENABLED(CONFIG_ESP_PROV_DIAG_PACKETS)
	LOG_WRN("PROV TRACE: open the USB port used for console (app.overlay: usb_serial), not UART0");
#endif
#if IS_ENABLED(CONFIG_ESP_PROV_DIAG_PACKETS)
	printk("\r\n\r\n>>> PROV printk probe active — expect [prov-c] on every GATT/HTTP PDU <<<\r\n\r\n");
#endif

	/* Application policy before esp_prov_run: stop BLE HID / other radio users here. */

	err = esp_prov_run(&creds);
	switch (err) {
	case ESP_PROV_OK:
		memcpy(&s_sta_after_prov_creds, &creds, sizeof(s_sta_after_prov_creds));
		(void)k_work_reschedule(&s_sta_after_prov_dwork, K_MSEC(STA_AFTER_PROV_DELAY_MS));
#if defined(ESP_PROV_USER_MILESTONES)
		LOG_INF("Provisioning done: ssid=\"%s\" — STA join in %u ms (persist + reboot: app policy)",
			creds.ssid, (unsigned int)STA_AFTER_PROV_DELAY_MS);
#endif
		break;
	case ESP_PROV_ERR_NOT_IMPLEMENTED:
		LOG_WRN("Provisioning not available (build or transport)");
		break;
	case ESP_PROV_ERR_CANCELLED:
#if defined(ESP_PROV_USER_MILESTONES)
		LOG_INF("Provisioning cancelled");
#endif
		break;
	case ESP_PROV_ERR_TIMEOUT:
#if defined(ESP_PROV_USER_MILESTONES)
		LOG_INF("Provisioning timed out");
#endif
		break;
	default:
		LOG_ERR("Provisioning failed: %d", err);
		break;
	}

	return err;
}
