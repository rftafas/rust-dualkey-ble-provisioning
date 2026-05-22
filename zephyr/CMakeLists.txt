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

target_include_directories(app PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}/src
	${CMAKE_CURRENT_SOURCE_DIR}/src/bt_hid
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
	src/dualkey_wifi_sta.c
	src/app_coordinator.c
	src/app_wdt.c
	src/buttons.c
	src/led_app.c
	src/mqtt_settings.c
	src/dualkey_mqtt.c
	src/mqtt_http.c
	src/bt_hid/hog_gatt.c
	src/bt_hid/hog_adv.c
	src/bt_hid/hog_conn.c
	src/bt_hid/dualkey_hid.c
	src/esp_prov/esp_prov_session.c
	src/esp_prov/esp_prov_run.c
	src/esp_prov/prov_controller.c
	src/esp_prov/esp_prov_pb.c
	src/esp_prov/esp_prov_sec1.c
	src/esp_prov/esp_prov_shared.c
	src/esp_prov/esp_prov_trace.c
	src/esp_prov/esp_prov_ble.c
)
