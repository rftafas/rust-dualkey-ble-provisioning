/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Application entry: bring-up subsystems; coordinator runs as its own thread.
 */

#include <zephyr/autoconf.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <stdint.h>

#define DUALKEY_CONNECTIVITY_RETRY_INTERVAL_MS 3000U

#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_APP_CONTROLLER
#include <zephyr/logging/log.h>

#include "app_coordinator.h"
#include "app_wdt.h"
#include "buttons.h"
#include "bt_hid/dualkey_hid.h"
#include "bt_hid/hog_identity.h"
#include "led_app.h"
#include "mqtt_settings.h"

LOG_MODULE_REGISTER(app);

int main(void)
{
	LOG_INF("Starting App");

	if (buttons_init() != 0) {
		return 0;
	}

	app_hw_watchdog_init();

	dualkey_led_init();

	/*
	 * MQTT broker/user/pass from Zephyr settings (flash). Subsystem lifecycle
	 * (dualkey_mqtt / mqtt_http worker threads) is owned by app_coordinator --
	 * they belong to operation mode and are stopped during provisioning / BT re-pair.
	 */
	if (dualkey_mqtt_settings_init() != 0) {
		LOG_WRN("MQTT settings init failed");
	}

	{
		int err = bt_enable(NULL);

		if (err != 0) {
			LOG_ERR("Bluetooth enable failed: %d", err);
		} else {
#if IS_ENABLED(CONFIG_SETTINGS)
			err = settings_load();
			if (err != 0) {
				LOG_WRN("settings_load failed: %d", err);
			}
#endif
			err = dualkey_hid_identity_init();
			if (err != 0) {
				LOG_WRN("BT identity init failed: %d", err);
			}
			dualkey_hid_init();
		}
	}

	buttons_resync();

	LOG_DBG("main: init done (console alive)");

	/*
	 * Policy thread: boot STA join from wifi_credentials, buttons, provisioning, LED.
	 * Coordinator also starts operation-mode services (MQTT + mqtt_http) and tears them
	 * down across provisioning / BT re-pair so those modes get a clean radio.
	 */
	app_coordinator_init(DUALKEY_CONNECTIVITY_RETRY_INTERVAL_MS);

	return 0;
}
