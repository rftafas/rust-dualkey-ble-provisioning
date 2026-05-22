/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Persistent MQTT broker settings (Zephyr settings / NVS).
 */

#ifndef MQTT_SETTINGS_H
#define MQTT_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/autoconf.h>

#define DUALKEY_MQTT_HOST_MAX       CONFIG_DUALKEY_MQTT_HOST_MAX
#define DUALKEY_MQTT_USER_MAX       CONFIG_DUALKEY_MQTT_USER_MAX
#define DUALKEY_MQTT_PASS_MAX       CONFIG_DUALKEY_MQTT_PASS_MAX
#define DUALKEY_MQTT_CLIENT_ID_MAX  CONFIG_DUALKEY_MQTT_CLIENT_ID_MAX

struct dualkey_mqtt_config {
	char host[DUALKEY_MQTT_HOST_MAX];
	uint16_t port;
	char user[DUALKEY_MQTT_USER_MAX];
	char pass[DUALKEY_MQTT_PASS_MAX];
	char client_id[DUALKEY_MQTT_CLIENT_ID_MAX];
	bool tls;
};

/** Init settings subsystem (idempotent) and load dualkey/mqtt from NVS. */
int dualkey_mqtt_settings_init(void);

void dualkey_mqtt_settings_get(struct dualkey_mqtt_config *out);

/** Replace RAM copy and persist. */
int dualkey_mqtt_settings_set(const struct dualkey_mqtt_config *in);

/** True when host is non-empty and port is non-zero. */
bool dualkey_mqtt_settings_configured(void);

/** Clear MQTT config in RAM and NVS (factory reset). */
void dualkey_mqtt_settings_factory_reset(void);

#endif /* MQTT_SETTINGS_H */
