# `src/` layout

The application source is split by **subsystem theme**, not by file type. `src/` itself
contains only `main.c`; everything else lives in one of four themed folders. All headers
use bare `#include "foo.h"` (no folder prefixes) — `CMakeLists.txt` puts every theme
folder on the include path, so cross-theme includes (e.g. `led_app.h` from `bt_hid/`)
keep working unchanged.

## `src/main.c`

Boot entry point. Wires up watchdog, settings/NVS, LEDs, buttons, and hands control to
the application coordinator. Nothing else lives directly in `src/`.

## `src/application/`

App control plane plus on-board peripherals. **No radio code here.**

| File                         | Role                                                          |
| ---------------------------- | ------------------------------------------------------------- |
| `app_coordinator.{c,h}`      | Owns the prov / Wi-Fi / BLE-HID lifecycle state machine.      |
| `app_wdt.{c,h}`              | Hardware watchdog feeder thread.                              |
| `app_diag.h`                 | Diagnostics-mode hooks (test plug surface).                   |
| `app_hooks.h`                | Thin extension points so subsystems don't depend on the coord. |
| `buttons.{c,h}`              | GPIO buttons (debounce, long-press, hold-to-reset).            |
| `led_app.{c,h}`              | Status LED state machine (idle / prov / connected / error).    |

## `src/wifi/`

Wi-Fi station, MQTT client, and the **operation-mode** HTTP UI. Provisioning HTTP is
**deliberately not** here — it lives under `esp_prov/` and is tied to a different
network interface (SoftAP vs. STA), Kconfig surface, and lifetime.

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

## `src/esp_prov/`

Espressif-style Wi-Fi provisioning. Two transports (BLE GATT and SoftAP HTTP) over the
same protocomm + sec1 session. **The provisioning HTTP server is here, not in `wifi/`.**

| File                         | Role                                                          |
| ---------------------------- | ------------------------------------------------------------- |
| `prov_controller.{c,h}`      | Provisioning entry/exit, transport selection, retry policy.   |
| `esp_prov.h`                 | Public surface used by `application/`.                        |
| `esp_prov_internal.h`        | Internal-only declarations shared across `esp_prov_*.c`.      |
| `esp_prov_session.c`         | Sec1 session state, deferred Wi-Fi join post-prov.            |
| `esp_prov_sec1.c`            | Sec1 crypto (mbedTLS entropy + CTR-DRBG, ECDH, AES-CTR).       |
| `esp_prov_pb.{c,h}`          | Protobuf framing helpers used by both transports.             |
| `esp_prov_ble.c`             | BLE GATT transport (custom GATT service + protocomm endpoints). |
| `esp_prov_run.c`             | SoftAP HTTP transport (provisioning-only HTTP server).        |
| `esp_prov_shared.c`          | Cross-transport helpers (cancel cooldown, packet IDs).        |
| `esp_prov_trace.c`           | Tracing hooks: PDU summary line + (gated) payload hex dump.   |

## Why themes, not file types

A new contributor reading `src/wifi/` should see only Wi-Fi-domain code. The folder
boundary is also our **review boundary**: changes that touch HID under `bt_hid/`
should never need to edit anything in `wifi/`, and vice versa. The only theme that
intentionally talks to several others is `application/`, which composes them.
