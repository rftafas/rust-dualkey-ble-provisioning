/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "dualkey_wifi_sta.h"

#include <string.h>

#include <esp_wifi.h>
#include <zephyr/autoconf.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_APP_CONTROLLER
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/wifi.h>
#include <zephyr/net/wifi_credentials.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(dualkey_wifi_sta);

static bool s_post_prov_ipv4_log_pending;

/*
 * Zephyr esp32_wifi_connect() returns -EALREADY if the driver STA state is already
 * CONNECTING/CONNECTED, and bails out before esp_wifi_set_config(). NVS would then
 * never receive the new SSID/PSK. Persist via ESP-IDF first so esp_wifi_get_config()
 * works after reboot even when net_mgmt connect hits that race.
 *
 * Authoritative SSID/PSK for boot is Zephyr's wifi_credentials (settings backend);
 * we mirror into wifi_credentials on every successful join path.
 */
static int idf_wcfg_to_wifi_credentials_personal(const wifi_config_t *wcfg,
						 struct wifi_credentials_personal *out)
{
	size_t slen = strnlen((const char *)wcfg->sta.ssid, sizeof(wcfg->sta.ssid));
	size_t plen = strnlen((const char *)wcfg->sta.password, sizeof(wcfg->sta.password));

	memset(out, 0, sizeof(*out));
	if (slen == 0U || slen > WIFI_SSID_MAX_LEN) {
		return -EINVAL;
	}

	out->header.type = (plen == 0U) ? WIFI_SECURITY_TYPE_NONE : WIFI_SECURITY_TYPE_PSK;
	memcpy(out->header.ssid, wcfg->sta.ssid, slen);
	out->header.ssid_len = slen;
	out->header.flags = WIFI_CREDENTIALS_FLAG_2_4GHz;

	if (plen > sizeof(out->password)) {
		return -EINVAL;
	}
	if (plen > 0U) {
		memcpy(out->password, wcfg->sta.password, plen);
		out->password_len = plen;
	}

	return 0;
}

static void migrate_idf_sta_to_wifi_credentials_once(void)
{
	static bool done;
	struct wifi_credentials_personal personal = { 0 };
	wifi_config_t wcfg = { 0 };
	int ret;

	if (done) {
		return;
	}
	if (!wifi_credentials_is_empty()) {
		done = true;
		return;
	}
	if (esp_wifi_get_config(WIFI_IF_STA, &wcfg) != ESP_OK) {
		return;
	}
	if (wcfg.sta.ssid[0] == '\0') {
		done = true;
		return;
	}

	ret = idf_wcfg_to_wifi_credentials_personal(&wcfg, &personal);
	if (ret != 0) {
		LOG_WRN("Wi-Fi: could not map esp_wifi STA config to wifi_credentials (%d)", ret);
		done = true;
		return;
	}

	ret = wifi_credentials_set_personal_struct(&personal);
	if (ret != 0) {
		LOG_WRN("Wi-Fi: migrate esp_wifi -> wifi_credentials failed: %d", ret);
		done = true;
		return;
	}

	LOG_INF("Wi-Fi: migrated STA profile from esp_wifi into Zephyr wifi_credentials");
	done = true;
}

static int esp_prov_creds_to_wifi_credentials_personal(const struct esp_wifi_credentials *c,
							size_t slen, size_t plen,
							struct wifi_credentials_personal *out)
{
	memset(out, 0, sizeof(*out));
	if (slen == 0U || slen > WIFI_SSID_MAX_LEN) {
		return -EINVAL;
	}

	out->header.type = (plen == 0U) ? WIFI_SECURITY_TYPE_NONE : WIFI_SECURITY_TYPE_PSK;
	memcpy(out->header.ssid, c->ssid, slen);
	out->header.ssid_len = slen;
	out->header.flags = WIFI_CREDENTIALS_FLAG_2_4GHz;

	if (plen > sizeof(out->password)) {
		return -EINVAL;
	}
	if (plen > 0U) {
		memcpy(out->password, c->psk, plen);
		out->password_len = plen;
	}

	return 0;
}

static int persist_sta_config_to_nvs(const struct esp_wifi_credentials *c, size_t slen, size_t plen)
{
	wifi_config_t wifi_config = { 0 };
	wifi_config_t verify = { 0 };

	memset(&wifi_config, 0, sizeof(wifi_config));
	memcpy(wifi_config.sta.ssid, c->ssid, slen);
	wifi_config.sta.ssid[slen] = '\0';
	wifi_config.sta.channel = 0U;

	if (plen == 0U) {
		wifi_config.sta.threshold.authmode = WIFI_AUTH_OPEN;
		wifi_config.sta.pmf_cfg.required = false;
	} else {
		memcpy(wifi_config.sta.password, c->psk, plen);
		wifi_config.sta.password[plen] = '\0';
		wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
		wifi_config.sta.pmf_cfg.required = false;
	}

	/*
	 * Ensure IDF stores the STA profile in NVS (flash), not RAM-only. Default is
	 * WIFI_STORAGE_FLASH when CONFIG_ESP_WIFI_NVS_ENABLED; call explicitly so a prior
	 * RAM storage mode cannot leave reboot without credentials.
	 */
	if (esp_wifi_set_storage(WIFI_STORAGE_FLASH) != ESP_OK) {
		LOG_WRN("esp_wifi_set_storage(WIFI_STORAGE_FLASH) failed -- continuing");
	}

	if (esp_wifi_set_config(WIFI_IF_STA, &wifi_config) != ESP_OK) {
		LOG_WRN("esp_wifi_set_config(STA) failed -- credentials may not persist across reboot");
		return -EIO;
	}

	if (esp_wifi_get_config(WIFI_IF_STA, &verify) != ESP_OK) {
		LOG_ERR("Wi-Fi: esp_wifi_get_config(STA) failed after set -- NVS store not verified");
		return -EIO;
	}
	if (strncmp((const char *)verify.sta.ssid, (const char *)wifi_config.sta.ssid,
		    sizeof(verify.sta.ssid)) != 0) {
		LOG_ERR("Wi-Fi: read-back SSID mismatch after esp_wifi_set_config (NVS not updated?)");
		return -EIO;
	}
	if (plen > 0U &&
	    strncmp((const char *)verify.sta.password, (const char *)wifi_config.sta.password,
		    sizeof(verify.sta.password)) != 0) {
		LOG_ERR("Wi-Fi: read-back PSK mismatch after esp_wifi_set_config");
		return -EIO;
	}

	LOG_INF("Wi-Fi: STA profile stored in NVS (esp_wifi_set_config + read-back OK)");
	return 0;
}

void dualkey_wifi_sta_mark_post_prov_ipv4_pending(void)
{
	s_post_prov_ipv4_log_pending = true;
}

void dualkey_wifi_sta_try_log_post_prov_ipv4_once(void)
{
	struct net_if *sta;
	const struct net_in_addr *addr4;
	struct net_in_addr nm;
	struct net_in_addr gw;
	char ips[NET_IPV4_ADDR_LEN];
	char nms[NET_IPV4_ADDR_LEN];
	char gws[NET_IPV4_ADDR_LEN];

	if (!s_post_prov_ipv4_log_pending) {
		return;
	}
	if (!dualkey_wifi_sta_ipv4_ready()) {
		return;
	}
	sta = net_if_get_wifi_sta();
	if (sta == NULL) {
		return;
	}
	addr4 = net_if_ipv4_get_global_addr(sta, NET_ADDR_ANY_STATE);
	if (addr4 == NULL) {
		return;
	}
	nm = net_if_ipv4_get_netmask_by_addr(sta, addr4);
	gw = net_if_ipv4_get_gw(sta);

	(void)net_addr_ntop(AF_INET, addr4, ips, sizeof(ips));
	(void)net_addr_ntop(AF_INET, &nm, nms, sizeof(nms));
	(void)net_addr_ntop(AF_INET, &gw, gws, sizeof(gws));

	LOG_INF("Wi-Fi: STA IPv4 after provisioning -- ip=%s mask=%s gw=%s", ips, nms, gws);
	s_post_prov_ipv4_log_pending = false;
}

bool dualkey_wifi_sta_ipv4_ready(void)
{
	struct net_if *sta = net_if_get_wifi_sta();

	if (sta == NULL) {
		return false;
	}
	/*
	 * DHCP addresses are often NET_ADDR_TENTATIVE until duplicate detection
	 * finishes; NET_ADDR_PREFERRED would miss them and the Wi-Fi LED stayed
	 * red/yellow despite a valid routable IPv4.
	 */
	return net_if_ipv4_get_global_addr(sta, NET_ADDR_ANY_STATE) != NULL;
}

bool dualkey_wifi_sta_associated(void)
{
	struct net_if *sta = net_if_get_wifi_sta();
	struct wifi_iface_status st = { 0 };

	if (sta == NULL) {
		return false;
	}
	if (net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, sta, &st, sizeof(st)) != 0) {
		return false;
	}
	return (st.state >= WIFI_STATE_ASSOCIATED) && (st.state <= WIFI_STATE_COMPLETED);
}

void dualkey_wifi_sta_prepare_for_provisioning(void)
{
	struct net_if *sta = net_if_get_wifi_sta();
	int ret;

	if (sta == NULL) {
		return;
	}

	LOG_INF("Configuring Wi-Fi: prepare for SoftAP -- disconnect STA and wait idle");
	ret = net_mgmt(NET_REQUEST_WIFI_DISCONNECT, sta, NULL, 0);
	if (ret != 0) {
		LOG_DBG("prepare_for_provisioning: disconnect -> %d (ok if idle)", ret);
	}

	/* Disconnect returns before the ESP32 driver may finish leaving the BSS; SoftAP
	 * enable races otherwise and AP may not come up reliably in APSTA.
	 */
	for (unsigned w = 0U; w < 40U; w++) {
		if (!dualkey_wifi_sta_associated()) {
			return;
		}
		k_sleep(K_MSEC(50));
	}

	LOG_WRN("prepare_for_provisioning: STA still associated after 2 s -- continuing");
}

bool dualkey_wifi_sta_has_saved_credentials(void)
{
	migrate_idf_sta_to_wifi_credentials_once();
	return !wifi_credentials_is_empty();
}

int dualkey_wifi_sta_save_credentials(const struct esp_wifi_credentials *c)
{
	struct wifi_credentials_personal wcred = { 0 };
	size_t slen;
	size_t plen;
	int zret;

	if (c == NULL) {
		return -EINVAL;
	}

	slen = strnlen(c->ssid, sizeof(c->ssid));
	plen = strnlen(c->psk, sizeof(c->psk));
	if (slen == 0U || slen > 32U) {
		return -EINVAL;
	}

	LOG_DBG("Wi-Fi: saving credentials to Zephyr wifi_credentials (ssid_len=%u psk_len=%u)",
		(unsigned int)slen, (unsigned int)plen);

	zret = esp_prov_creds_to_wifi_credentials_personal(c, slen, plen, &wcred);
	if (zret != 0) {
		LOG_ERR("Wi-Fi: could not map credentials for wifi_credentials (%d)", zret);
		return zret;
	}

	zret = wifi_credentials_set_personal_struct(&wcred);
	if (zret != 0) {
		LOG_ERR("Wi-Fi: wifi_credentials_set_personal_struct failed: %d", zret);
		return zret;
	}

	LOG_DBG("Wi-Fi: credentials saved (Zephyr wifi_credentials / settings)");
	return 0;
}

int dualkey_wifi_sta_connect_credentials(const struct esp_wifi_credentials *c,
					 bool log_saving_credentials_milestone)
{
	struct net_if *sta = net_if_get_wifi_sta();
	struct wifi_connect_req_params params = { 0 };
	size_t slen;
	size_t plen;
	int zret;

	if (c == NULL) {
		return -EINVAL;
	}
	if (sta == NULL) {
		return -ENODEV;
	}

	slen = strnlen(c->ssid, sizeof(c->ssid));
	if (slen == 0U || slen > 32U) {
		return -EINVAL;
	}

	params.ssid = (const uint8_t *)c->ssid;
	params.ssid_length = (uint8_t)slen;
	params.channel = WIFI_CHANNEL_ANY;
	params.band = WIFI_FREQ_BAND_2_4_GHZ;

	plen = strnlen(c->psk, sizeof(c->psk));
	if (plen == 0U) {
		params.psk = (const uint8_t *)"";
		params.psk_length = 0U;
		params.security = WIFI_SECURITY_TYPE_NONE;
	} else {
		if (plen > 64U) {
			return -EINVAL;
		}
		params.psk = (const uint8_t *)c->psk;
		params.psk_length = (uint8_t)plen;
		params.security = WIFI_SECURITY_TYPE_PSK;
	}

	if (log_saving_credentials_milestone) {
		LOG_INF("Provisioning: saving credentials");
	}

	LOG_INF("Configuring Wi-Fi: persist STA + connect (ssid_len=%u psk_len=%u)",
		(unsigned int)slen, (unsigned int)plen);

	/* Save to both Zephyr wifi_credentials and ESP driver config. */
	zret = dualkey_wifi_sta_save_credentials(c);
	if (zret != 0) {
		return zret;
	}

	if (persist_sta_config_to_nvs(c, slen, plen) != 0) {
		LOG_WRN("Configuring Wi-Fi: esp_wifi_set_config(STA) mirror failed -- "
			"Zephyr wifi_credentials saved, continuing with connect");
	}

	{
		int wret = net_mgmt(NET_REQUEST_WIFI_CONNECT, sta, &params, sizeof(params));

		LOG_INF("Configuring Wi-Fi: net_mgmt NET_REQUEST_WIFI_CONNECT returned %d", wret);
		return wret;
	}
}

/* #region radio-state log helper */
static const char *wifi_mode_name(int m)
{
	switch (m) {
	case ESP32_WIFI_MODE_NULL:
		return "NULL";
	case ESP32_WIFI_MODE_STA:
		return "STA";
	case ESP32_WIFI_MODE_AP:
		return "AP";
	case ESP32_WIFI_MODE_APSTA:
		return "APSTA";
	default:
		return "?";
	}
}

void dualkey_wifi_sta_log_radio_state(const char *tag)
{
	wifi_mode_t mode = ESP32_WIFI_MODE_NULL;
	int mrc = (int)esp_wifi_get_mode(&mode);
	struct net_if *sta = net_if_get_wifi_sta();
	struct net_if *sap = net_if_get_wifi_sap();
	wifi_ap_record_t apinfo;
	int aprc;
	int sta_admin_up = -1;
	int sta_iface_up = -1;
	int sap_admin_up = -1;
	int sap_iface_up = -1;
	int sta_carrier = -1;
	int sap_carrier = -1;

	memset(&apinfo, 0, sizeof(apinfo));
	aprc = (int)esp_wifi_sta_get_ap_info(&apinfo);

	if (sta != NULL) {
		sta_admin_up = (int)net_if_is_admin_up(sta);
		sta_iface_up = (int)net_if_is_up(sta);
		sta_carrier = (int)net_if_is_carrier_ok(sta);
	}
	if (sap != NULL) {
		sap_admin_up = (int)net_if_is_admin_up(sap);
		sap_iface_up = (int)net_if_is_up(sap);
		sap_carrier = (int)net_if_is_carrier_ok(sap);
	}

	LOG_DBG("%s mode=%s(%d,mrc=%d) STA{admin=%d up=%d carr=%d} "
		"SAP{admin=%d up=%d carr=%d} sta_get_ap_info rc=%d",
		(tag != NULL) ? tag : "?",
		wifi_mode_name((int)mode), (int)mode, mrc,
		sta_admin_up, sta_iface_up, sta_carrier,
		sap_admin_up, sap_iface_up, sap_carrier,
		aprc);
}
/* #endregion */

int dualkey_wifi_sta_connect_saved(void)
{
	struct net_if *sta = net_if_get_wifi_sta();
	int ret;

	if (sta == NULL) {
		return -ENODEV;
	}

	migrate_idf_sta_to_wifi_credentials_once();

	if (wifi_credentials_is_empty()) {
		return -ENOENT;
	}

#if IS_ENABLED(CONFIG_WIFI_CREDENTIALS_CONNECT_STORED)
	LOG_DBG("Configuring Wi-Fi: boot connect from saved credentials");
	LOG_DBG("Issuing net_mgmt(NET_REQUEST_WIFI_CONNECT_STORED)");
	/* #region radio-state checkpoint */
	dualkey_wifi_sta_log_radio_state("connect_saved pre-net_mgmt");
	/* #endregion */
	ret = net_mgmt(NET_REQUEST_WIFI_CONNECT_STORED, sta, NULL, 0);
	if (ret == 0) {
		LOG_DBG("net_mgmt(NET_REQUEST_WIFI_CONNECT_STORED) accepted "
			"(rc=0, async result via NET_EVENT_WIFI_CONNECT_RESULT)");
	} else {
		LOG_DBG("net_mgmt(NET_REQUEST_WIFI_CONNECT_STORED) sync failure rc=%d "
			"(no async result; e.g. -ENOENT no creds, -EALREADY in flight)", ret);
	}
	/* #region radio-state checkpoint */
	dualkey_wifi_sta_log_radio_state("connect_saved post-net_mgmt");
	/* #endregion */
	return ret;
#else
	return -ENOTSUP;
#endif
}
