/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "mqtt_settings.h"

#include <errno.h>
#include <string.h>

#include <zephyr/autoconf.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_MQTT
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

LOG_MODULE_REGISTER(mqtt_settings);

static struct dualkey_mqtt_config s_cfg;

static void defaults(void)
{
	memset(&s_cfg, 0, sizeof(s_cfg));
	s_cfg.port = 1883U;
	strncpy(s_cfg.client_id, "dualkey", sizeof(s_cfg.client_id) - 1);
}

static int mqtt_h_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	const char *next;
	int rc;

	if (settings_name_steq(name, "host", &next) && !next) {
		if (len >= sizeof(s_cfg.host)) {
			return -EINVAL;
		}
		rc = read_cb(cb_arg, s_cfg.host, len);
		if (rc >= 0) {
			s_cfg.host[len] = '\0';
		}
		return rc < 0 ? rc : 0;
	}

	if (settings_name_steq(name, "port", &next) && !next) {
		if (len != sizeof(s_cfg.port)) {
			return -EINVAL;
		}
		rc = read_cb(cb_arg, &s_cfg.port, sizeof(s_cfg.port));
		return rc < 0 ? rc : 0;
	}

	if (settings_name_steq(name, "user", &next) && !next) {
		if (len >= sizeof(s_cfg.user)) {
			return -EINVAL;
		}
		rc = read_cb(cb_arg, s_cfg.user, len);
		if (rc >= 0) {
			s_cfg.user[len] = '\0';
		}
		return rc < 0 ? rc : 0;
	}

	if (settings_name_steq(name, "pass", &next) && !next) {
		if (len >= sizeof(s_cfg.pass)) {
			return -EINVAL;
		}
		rc = read_cb(cb_arg, s_cfg.pass, len);
		if (rc >= 0) {
			s_cfg.pass[len] = '\0';
		}
		return rc < 0 ? rc : 0;
	}

	if (settings_name_steq(name, "client", &next) && !next) {
		if (len >= sizeof(s_cfg.client_id)) {
			return -EINVAL;
		}
		rc = read_cb(cb_arg, s_cfg.client_id, len);
		if (rc >= 0) {
			s_cfg.client_id[len] = '\0';
		}
		return rc < 0 ? rc : 0;
	}

	if (settings_name_steq(name, "tls", &next) && !next) {
		uint8_t v;

		if (len != sizeof(v)) {
			return -EINVAL;
		}
		rc = read_cb(cb_arg, &v, sizeof(v));
		if (rc < 0) {
			return rc;
		}
		s_cfg.tls = (v != 0U);
		return 0;
	}

	return -ENOENT;
}

static int mqtt_h_commit(void)
{
	return 0;
}

static int mqtt_h_export(int (*export_func)(const char *name, const void *value, size_t val_len))
{
	uint8_t tls = s_cfg.tls ? 1U : 0U;
	int err;

	err = export_func("dualkey/mqtt/host", s_cfg.host, strlen(s_cfg.host) + 1U);
	if (err) {
		return err;
	}
	err = export_func("dualkey/mqtt/port", &s_cfg.port, sizeof(s_cfg.port));
	if (err) {
		return err;
	}
	err = export_func("dualkey/mqtt/user", s_cfg.user, strlen(s_cfg.user) + 1U);
	if (err) {
		return err;
	}
	err = export_func("dualkey/mqtt/pass", s_cfg.pass, strlen(s_cfg.pass) + 1U);
	if (err) {
		return err;
	}
	err = export_func("dualkey/mqtt/client", s_cfg.client_id, strlen(s_cfg.client_id) + 1U);
	if (err) {
		return err;
	}
	return export_func("dualkey/mqtt/tls", &tls, sizeof(tls));
}

SETTINGS_STATIC_HANDLER_DEFINE(dualkey_mqtt, "dualkey/mqtt", NULL, mqtt_h_set, mqtt_h_commit,
			       mqtt_h_export);

int dualkey_mqtt_settings_init(void)
{
	int err;

	defaults();

	err = settings_subsys_init();
	if (err != 0 && err != -EALREADY) {
		LOG_ERR("settings_subsys_init: %d", err);
		return err;
	}

	err = settings_load_subtree("dualkey/mqtt");
	if (err != 0 && err != -ENOENT) {
		LOG_WRN("settings_load_subtree(dualkey/mqtt): %d", err);
	}

	return 0;
}

void dualkey_mqtt_settings_get(struct dualkey_mqtt_config *out)
{
	if (out == NULL) {
		return;
	}
	memcpy(out, &s_cfg, sizeof(*out));
}

int dualkey_mqtt_settings_set(const struct dualkey_mqtt_config *in)
{
	int err;

	if (in == NULL) {
		return -EINVAL;
	}

	memcpy(&s_cfg, in, sizeof(s_cfg));
	s_cfg.host[sizeof(s_cfg.host) - 1] = '\0';
	s_cfg.user[sizeof(s_cfg.user) - 1] = '\0';
	s_cfg.pass[sizeof(s_cfg.pass) - 1] = '\0';
	s_cfg.client_id[sizeof(s_cfg.client_id) - 1] = '\0';

	if (s_cfg.port == 0U) {
		s_cfg.port = 1883U;
	}

	err = settings_save_subtree("dualkey/mqtt");
	if (err != 0) {
		LOG_ERR("settings_save_subtree: %d", err);
	}
	return err;
}

bool dualkey_mqtt_settings_configured(void)
{
	return (s_cfg.host[0] != '\0') && (s_cfg.port != 0U);
}

void dualkey_mqtt_settings_factory_reset(void)
{
	defaults();
	if (settings_save_subtree("dualkey/mqtt") != 0) {
		LOG_WRN("factory_reset: MQTT settings save failed");
	}
}
