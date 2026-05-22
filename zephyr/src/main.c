/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Application entry: bring-up subsystems, then delegate the main loop to the coordinator.
 */

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "app_coordinator.h"
#include "app_wdt.h"
#include "buttons.h"
#include "bt_hid/dualkey_hid.h"
#include "dualkey_mqtt.h"
#include "esp_prov/esp_prov.h"
#include "led_app.h"
#include "mqtt_http.h"
#include "mqtt_settings.h"

LOG_MODULE_REGISTER(app, CONFIG_LOG_DEFAULT_LEVEL);

int main(void)
{
	LOG_INF("Starting App");

	if (buttons_init() != 0) {
		return 0;
	}

	app_hw_watchdog_init();

	dualkey_led_init();

	if (dualkey_mqtt_settings_init() != 0) {
		LOG_WRN("MQTT settings init failed");
	}

	if (esp_prov_bt_enable() != 0) {
		LOG_ERR("Bluetooth enable failed");
	} else {
		dualkey_hid_init();
	}

	dualkey_mqtt_init();
	mqtt_http_init();

	buttons_resync();

	LOG_INF("main: init done (console alive)");

	app_coordinator_init();

#if defined(DUALKEY_APP_LIFECYCLE_LOG)
	LOG_INF("app: main loop running");
#endif

	while (true) {
		app_coordinator_run_step();
	}

	return 0;
}
