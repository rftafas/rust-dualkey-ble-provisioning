/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "dualkey_wifi_sta.h"

#include <string.h>

#include <esp_wifi.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/wifi_mgmt.h>

bool dualkey_wifi_sta_ipv4_ready(void)
{
	struct net_if *sta = net_if_get_wifi_sta();

	if (sta == NULL) {
		return false;
	}
	return net_if_ipv4_get_global_addr(sta, NET_ADDR_PREFERRED) != NULL;
}

bool dualkey_wifi_sta_has_saved_credentials(void)
{
	wifi_config_t wcfg = { 0 };

	if (esp_wifi_get_config(WIFI_IF_STA, &wcfg) != ESP_OK) {
		return false;
	}
	return wcfg.sta.ssid[0] != '\0';
}

int dualkey_wifi_sta_connect_credentials(const struct esp_wifi_credentials *c)
{
	struct net_if *sta = net_if_get_wifi_sta();
	struct wifi_connect_req_params params = { 0 };
	size_t slen;
	size_t plen;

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

	return net_mgmt(NET_REQUEST_WIFI_CONNECT, sta, &params, sizeof(params));
}

int dualkey_wifi_sta_connect_saved(void)
{
	wifi_config_t wcfg = { 0 };
	struct esp_wifi_credentials c = { 0 };
	size_t slen;
	size_t plen;

	if (esp_wifi_get_config(WIFI_IF_STA, &wcfg) != ESP_OK) {
		return -EIO;
	}
	slen = strnlen((const char *)wcfg.sta.ssid, sizeof(wcfg.sta.ssid));
	if (slen == 0U || slen >= sizeof(c.ssid)) {
		return -ENOENT;
	}
	memcpy(c.ssid, wcfg.sta.ssid, slen);
	c.ssid[slen] = '\0';

	plen = strnlen((const char *)wcfg.sta.password, sizeof(wcfg.sta.password));
	if (plen >= sizeof(c.psk)) {
		return -EINVAL;
	}
	memcpy(c.psk, wcfg.sta.password, plen);
	c.psk[plen] = '\0';

	return dualkey_wifi_sta_connect_credentials(&c);
}
