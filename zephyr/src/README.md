# `src/` layout

The application source is split by **subsystem theme**, not by file type. `src/` itself
contains `main.c` and **`dualkey_esp_prov_session.c`** / **`dualkey_esp_prov_session.h`**
(product session on top of **`esp_prov_run()`** from the **esp-provisioning** module). Everything
else lives in one of three themed folders. All headers use bare `#include "foo.h"` (no folder
prefixes) — `CMakeLists.txt` puts every theme folder plus `modules/esp-provisioning/src` on
the include path for `esp_prov.h`.

## `src/main.c`

Boot entry point: watchdog, MQTT settings, LEDs, buttons, **`bt_enable()`** +
**`settings_load()`** (when **`CONFIG_SETTINGS`**) before **`dualkey_hid_init()`**, then the
application coordinator thread. Nothing else lives directly in `src/` except the session wrapper
below.

## `src/dualkey_esp_prov_session.{c,h}`

**`dualkey_esp_prov_session_run()`**: on **`ESP_PROV_OK`**, saves credentials to
`wifi_credentials` and schedules deferred STA join after provisioning (see
`dualkey_wifi_sta_*`). Generic session logs are emitted inside **`esp_prov_run()`** in the module.

## `src/application/`

App control plane plus on-board peripherals. **No radio code here.**

| File                         | Role                                                          |
| ---------------------------- | ------------------------------------------------------------- |
| `app_coordinator.{c,h}`      | Owns the prov / Wi-Fi / BLE-HID lifecycle state machine.      |
| `app_wdt.{c,h}`              | Hardware watchdog feeder thread.                              |
| `app_diag.h`                 | Diagnostics-mode hooks (test plug surface).                   |
| `app_hooks.h`                | Thin extension points so subsystems don't depend on the coord. |
| `buttons.{c,h}`              | GPIO buttons (debounce, long-press); prov cancel IRQ + debounce. |
| `led_app.{c,h}`              | Status LED state machine (idle / prov / connected / error).    |

## `src/wifi/`

Wi-Fi station, MQTT client, and the **operation-mode** HTTP UI. Provisioning HTTP lives in the
**esp-provisioning** module (`modules/esp-provisioning`), not here — different interface
(SoftAP), Kconfig (`CONFIG_ESP_PROV_*`), and lifetime.

| File                         | Role                                                          |
| ---------------------------- | ------------------------------------------------------------- |
| `dualkey_wifi_sta.{c,h}`     | Wi-Fi STA bring-up, credential apply, radio-state checkpoints. |
| `dualkey_mqtt.{c,h}`         | MQTT client (publish/subscribe, reconnect).                   |
| `mqtt_settings.{c,h}`        | Persisted MQTT broker/topic settings (Zephyr settings/NVS).    |
| `mqtt_http.{c,h}`            | HTTP UI on STA :CONFIG_DUALKEY_HTTP_PORT for editing settings. |

## `src/bt_hid/`

BLE HID-over-GATT (HOG) — operation-mode keyboard service. Connection, advertising,
GATT characteristics, and the dualkey HID logic on top.

| File                         | Role                                                          |
| ---------------------------- | ------------------------------------------------------------- |
| `hog_gatt.{c,h}`             | HID Service / report map / report characteristics.            |
| `hog_adv.{c,h}`              | HOG-specific advertising payload + start/stop.                 |
| `hog_conn.{c,h}`             | Pairing, bonding, connection lifecycle for the HID role.      |
| `dualkey_hid.{c,h}`          | Application-level keystroke encoding and report generation.    |

## Wi-Fi provisioning (out of tree)

Espressif-style Wi-Fi provisioning (**esp-provisioning** Zephyr module under
`modules/esp-provisioning/`). See [modules/README.md](../modules/README.md) for clone/submodule
setup and [component.md](../modules/esp-provisioning/references/component.md) for API/Kconfig.
Application includes **`esp_prov.h`**; cancel/debounce is in **`buttons.c`** / **`app_coordinator.c`**
(not in the module).

## Why themes, not file types

A new contributor reading `src/wifi/` should see only Wi-Fi-domain code. The folder
boundary is also our **review boundary**: changes that touch HID under `bt_hid/`
should never need to edit anything in `wifi/`, and vice versa. The only theme that
intentionally talks to several others is `application/`, which composes them.
