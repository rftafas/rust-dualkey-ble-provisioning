# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

# Default board (override: west build -b <board> or cmake -DBOARD=...).
# app.overlay targets ESP32-S3-DevKitC.
set(BOARD esp32s3_devkitc/esp32s3/procpu)

# Devicetree: application overlay (Zephyr default name app.overlay).
# See https://docs.zephyrproject.org/latest/develop/application/index.html#application
set(DTC_OVERLAY_FILE "${CMAKE_CURRENT_SOURCE_DIR}/app.overlay")

# esp-provisioning Zephyr module (clone or submodule under modules/esp-provisioning).
get_filename_component(ESP_PROVISIONING_MODULE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/modules/esp-provisioning" ABSOLUTE)
if(NOT EXISTS "${ESP_PROVISIONING_MODULE_DIR}/zephyr/module.yml")
	message(FATAL_ERROR
		"esp-provisioning module not found at ${ESP_PROVISIONING_MODULE_DIR}. "
		"See modules/README.md (git submodule add or clone).")
endif()
list(APPEND ZEPHYR_EXTRA_MODULES "${ESP_PROVISIONING_MODULE_DIR}")

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(dualkey_zephyr)

# Per-theme source folders (see src/README.md for the layout):
#   src/             -- main.c, dualkey_esp_prov_session.{c,h}
#   src/application/ -- app coordinator, watchdog, buttons (GPIO), LEDs
#   src/wifi/        -- Wi-Fi STA, MQTT, operation HTTP UI (NOT provisioning HTTP)
#   src/bt_hid/      -- BLE HID (HOG service, advertising, connection, dualkey HID)
# Wi-Fi provisioning is the esp-provisioning Zephyr module (modules/esp-provisioning).
# All headers use bare #include "foo.h"; each folder is on the include path so cross-theme
# includes (e.g. led_app.h from bt_hid) keep working without subfolder prefixes.
target_include_directories(app PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}/src
	${CMAKE_CURRENT_SOURCE_DIR}/src/application
	${CMAKE_CURRENT_SOURCE_DIR}/src/wifi
	${CMAKE_CURRENT_SOURCE_DIR}/src/bt_hid
	${ESP_PROVISIONING_MODULE_DIR}/src
)

target_sources(app PRIVATE
	src/main.c
	src/dualkey_esp_prov_session.c
	# src/application -- app control + GPIO + buttons + LEDs
	src/application/app_coordinator.c
	src/application/app_wdt.c
	src/application/buttons.c
	src/application/led_app.c
	# src/wifi -- Wi-Fi STA + MQTT client + operation HTTP UI (NOT provisioning HTTP)
	src/wifi/dualkey_wifi_sta.c
	src/wifi/mqtt_settings.c
	src/wifi/dualkey_mqtt.c
	src/wifi/mqtt_http.c
	# src/bt_hid -- BLE HID (operation-mode keyboard service)
	src/bt_hid/hog_gatt.c
	src/bt_hid/hog_adv.c
	src/bt_hid/hog_conn.c
	src/bt_hid/hog_identity.c
	src/bt_hid/dualkey_hid.c
)
