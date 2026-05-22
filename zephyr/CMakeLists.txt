# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

# Default board (override: west build -b <board> or cmake -DBOARD=...).
# app.overlay targets ESP32-S3-DevKitC.
set(BOARD esp32s3_devkitc/esp32s3/procpu)

# Devicetree: application overlay (Zephyr default name app.overlay).
# See https://docs.zephyrproject.org/latest/develop/application/index.html#application
set(DTC_OVERLAY_FILE "${CMAKE_CURRENT_SOURCE_DIR}/app.overlay")

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(dualkey_zephyr)

# Per-theme source folders (see src/README.md for the layout):
#   src/             -- main.c only
#   src/application/ -- app coordinator, watchdog, buttons (GPIO), LEDs
#   src/wifi/        -- Wi-Fi STA, MQTT, operation HTTP UI (NOT provisioning HTTP)
#   src/bt_hid/      -- BLE HID (HOG service, advertising, connection, dualkey HID)
#   src/esp_prov/    -- Wi-Fi provisioning (SoftAP HTTP + BLE GATT, sec1, controller)
# All headers use bare #include "foo.h"; each folder is on the include path so cross-theme
# includes (e.g. led_app.h from bt_hid) keep working without subfolder prefixes.
target_include_directories(app PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}/src
	${CMAKE_CURRENT_SOURCE_DIR}/src/application
	${CMAKE_CURRENT_SOURCE_DIR}/src/wifi
	${CMAKE_CURRENT_SOURCE_DIR}/src/bt_hid
	${CMAKE_CURRENT_SOURCE_DIR}/src/esp_prov
)

# Zephyr 4.4 / Mbed TLS 4 + TF-PSA: esp_prov_sec1.c uses legacy APIs. Public mbedtls/ headers are
# trimmed; private headers and ecdh.h (hostap "removed" port) are not on the app target by default.
set(TF_PSA_BUILTIN_INCLUDE "${ZEPHYR_BASE}/../modules/crypto/tf-psa-crypto/drivers/builtin/include")
set(TF_PSA_CORE_INCLUDE "${ZEPHYR_BASE}/../modules/crypto/tf-psa-crypto/core")
set(HOSTAP_MBEDTLS_REMOVED "${ZEPHYR_BASE}/../modules/lib/hostap/port/mbedtls/removed")
set(HOSTAP_ECDH_C "${ZEPHYR_BASE}/../modules/lib/hostap/port/mbedtls/removed/ecdh.c")
target_include_directories(app PRIVATE ${TF_PSA_BUILTIN_INCLUDE} ${TF_PSA_CORE_INCLUDE} ${HOSTAP_MBEDTLS_REMOVED})
# ESP32-S3: Kconfig does not enable ESP32_BT_LE_CRYPTO_STACK_MBEDTLS (HCI Kconfig is scoped to other SoCs),
# so Zephyr never links hostap ecdh.c into tf-psa builtin — compile it here (same flags as legacy_support.cmake).
target_sources(app PRIVATE ${HOSTAP_ECDH_C})
set_source_files_properties(${HOSTAP_ECDH_C} PROPERTIES COMPILE_OPTIONS
	"-DTF_PSA_CRYPTO_CONFIG_CHECK_BYPASS;-DMBEDTLS_ECDH_C")

target_sources(app PRIVATE
	src/main.c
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
	src/bt_hid/dualkey_hid.c
	# src/esp_prov -- Wi-Fi provisioning (SoftAP HTTP + BLE GATT, sec1, controller)
	src/esp_prov/esp_prov_session.c
	src/esp_prov/esp_prov_run.c
	src/esp_prov/prov_controller.c
	src/esp_prov/esp_prov_pb.c
	src/esp_prov/esp_prov_sec1.c
	src/esp_prov/esp_prov_shared.c
	src/esp_prov/esp_prov_trace.c
	src/esp_prov/esp_prov_ble.c
)
