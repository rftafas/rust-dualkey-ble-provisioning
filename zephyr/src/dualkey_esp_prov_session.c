/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Product provisioning session: save credentials, deferred STA join after SoftAP teardown.
 * Session start/outcome logs are emitted inside esp_prov_run() (module esp_prov_session).
 */

#include "dualkey_esp_prov_session.h"
#include "dualkey_wifi_sta.h"
#include "esp_prov.h"

#include <string.h>

#include <zephyr/autoconf.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_ESP_PROV_LOG_LEVEL
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(esp_prov_session);

#define STA_AFTER_PROV_DELAY_MS 1500

static struct k_work_delayable s_sta_after_prov_dwork;
static struct esp_wifi_credentials s_sta_after_prov_creds;
static bool s_sta_after_prov_inited;

static void sta_after_prov_work_fn(struct k_work *work)
{
	int cr;

	ARG_UNUSED(work);

	LOG_INF("Configuring Wi-Fi: post-provision deferred join (system workqueue)");
	dualkey_wifi_sta_log_radio_state("post-prov dwork entry");
	cr = dualkey_wifi_sta_connect_credentials(&s_sta_after_prov_creds, true);
	dualkey_wifi_sta_log_radio_state("post-prov dwork after connect_credentials");
	if (cr != 0) {
		LOG_WRN("Configuring Wi-Fi: post-provision connect failed rc=%d", cr);
	} else {
		LOG_INF("Configuring Wi-Fi: post-provision connect issued (async join)");
	}
}

int dualkey_esp_prov_session_run(void)
{
	struct esp_wifi_credentials creds;
	int err;

	if (!s_sta_after_prov_inited) {
		k_work_init_delayable(&s_sta_after_prov_dwork, sta_after_prov_work_fn);
		s_sta_after_prov_inited = true;
	}
	(void)k_work_cancel_delayable(&s_sta_after_prov_dwork);

#if IS_ENABLED(CONFIG_ESP_PROV_DIAG_EXTENDED) || IS_ENABLED(CONFIG_ESP_PROV_DIAG_PACKETS)
	LOG_WRN("PROV TRACE: open the USB port used for console (app.overlay: usb_serial), not UART0");
#endif
#if IS_ENABLED(CONFIG_ESP_PROV_DIAG_PACKETS)
	LOG_DBG("PROV packet trace: expect [prov-c] style lines on GATT/HTTP PDU paths");
#endif

	err = esp_prov_run(&creds);
	switch (err) {
	case ESP_PROV_OK:
		{
			int sret = dualkey_wifi_sta_save_credentials(&creds);

			if (sret != 0) {
				LOG_ERR("Provisioning: wifi_credentials save failed: %d", sret);
			}
			LOG_INF("Provisioning product: credentials saved; deferred STA join in %u ms",
				(unsigned int)STA_AFTER_PROV_DELAY_MS);
		}
		memcpy(&s_sta_after_prov_creds, &creds, sizeof(s_sta_after_prov_creds));
		dualkey_wifi_sta_mark_post_prov_ipv4_pending();
		(void)k_work_reschedule(&s_sta_after_prov_dwork, K_MSEC(STA_AFTER_PROV_DELAY_MS));
		break;
	default:
		break;
	}

	return err;
}
