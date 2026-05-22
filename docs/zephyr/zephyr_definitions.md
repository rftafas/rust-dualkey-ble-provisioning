# Zephyr stack definitions — DualKey

Implementation details for the **Zephyr** firmware (`zephyr/`). Shared product behavior: [product spec](../spec/product_spec.md).

---

## Stack

- **Zephyr RTOS**; application code under [`zephyr/src/`](../../zephyr/src/).
- Wi‑Fi (STA + SoftAP for provisioning), **Bluetooth LE** (provisioning GATT + HID), **MQTT** client (Zephyr networking), **HTTP** server for the MQTT config page, **settings** / NVS-like storage for credentials and MQTT options.

---

## Code paths

| Area | Location |
|------|----------|
| App coordinator / modes | [`zephyr/src/application/app_coordinator.c`](../../zephyr/src/application/app_coordinator.c) |
| Buttons / long-hold | [`zephyr/src/application/buttons.c`](../../zephyr/src/application/buttons.c) |
| Status LED | [`zephyr/src/application/led_app.c`](../../zephyr/src/application/led_app.c) |
| Provisioning session | [`zephyr/src/dualkey_esp_prov_session.c`](../../zephyr/src/dualkey_esp_prov_session.c) — wraps **`esp_prov_run()`** |
| WiFi STA | [`zephyr/src/wifi/dualkey_wifi_sta.c`](../../zephyr/src/wifi/dualkey_wifi_sta.c) |
| MQTT + config HTTP | [`zephyr/src/wifi/dualkey_mqtt.c`](../../zephyr/src/wifi/dualkey_mqtt.c), `mqtt_http.c`, `mqtt_settings.c` |
| BLE HID | [`zephyr/src/bt_hid/`](../../zephyr/src/bt_hid/) |

**Provisioning module** (protocol, API, Kconfig, SoftAP sequence): [`zephyr/modules/esp-provisioning/references/component.md`](../../zephyr/modules/esp-provisioning/references/component.md). Cancel via **`esp_prov_cancel()`** / **`esp_prov_cancel_isr()`**, debounced in **`buttons.c`** (see module journal *Cancel API*).

SSID/BLE name **`PROV_DualKey`** (`CONFIG_ESP_PROV_SOFTAP_SSID`).

**MQTT:** Zephyr MQTT client; config from NVS (set via config page). Reconnect when WiFi is restored. Messages **dropped** (not queued) when WiFi or broker unavailable.

---

## Logging (serial / integrator)

Severity follows **audience**: **ERR** = hard failures; **WRN** = field attention; **INF** = integrator timeline; **DBG** = developer detail.

| Subsystem | Kconfig | Typical sources |
|-----------|---------|-----------------|
| Provisioning | `CONFIG_ESP_PROV_LOG_LEVEL` | `modules/esp-provisioning/src/*`, `dualkey_esp_prov_session.c` |
| Pairing | `DUALKEY_LOG_LEVEL_PAIRING` | `hog_conn.c` |
| MQTT + config HTTP | `DUALKEY_LOG_LEVEL_MQTT` | `dualkey_mqtt.c`, `mqtt_http.c`, `mqtt_settings.c` |
| BLE HID | `DUALKEY_LOG_LEVEL_BLE_HID` | `hog_gatt.c`, `hog_adv.c`, `dualkey_hid.c` |
| App controller | `DUALKEY_LOG_LEVEL_APP_CONTROLLER` | `main.c`, `app_coordinator.c`, `dualkey_wifi_sta.c` |
| Platform | `DUALKEY_LOG_LEVEL_PLATFORM` | `buttons.c`, `led_app.c`, `app_wdt.c` |

**`CONFIG_LOG_MAX_LEVEL`** must be ≥ the highest level in use. **`DUALKEY_APP_LOG_LEVEL`** toggles optional content strings, not numeric levels.

---

## Build and environment

See [env_setup.md](env_setup.md) for West workspace, junction, build, and flash.

Board: **`esp32s3_devkitc/esp32s3/procpu`** with [`zephyr/app.overlay`](../../zephyr/app.overlay) for M5 Dual Key pins.

---

## Alignment with common product spec

The [common product spec](../spec/product_spec.md) is **Rust-authoritative** where stacks differ. Track Zephyr gaps here until firmware matches.

| Area | Common spec (target) | Current Zephyr | Alignment |
|------|----------------------|----------------|-----------|
| Status LED hue | Combined table — both pixels same hue from live Wi‑Fi IPv4 + HID | Per-pixel Wi‑Fi vs BT hues in `led_app.c` | **Align Zephyr to common** |
| MQTT HA model | [MQTT Button](https://www.home-assistant.io/integrations/button.mqtt/) + [MQTT Light](https://www.home-assistant.io/integrations/light.mqtt/) | Automation trigger + binary_sensor topics | **Align Zephyr to common** |
| LED auto-off | 1 min from last toggle | Removed in firmware (see [journal.md](journal.md)) | **Restore or re-implement** |
| Factory reset | Clears Wi‑Fi + BLE bond | Also clears MQTT settings subtree | **Extend common or narrow Zephyr** — decide when aligning |

---

## References

| Resource | Link |
|----------|------|
| Zephyr Getting Started | [docs](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) |
| Zephyr boards (Espressif) | [docs](https://docs.zephyrproject.org/latest/boards/index.html#vendor-espressif) |
| esp-provisioning module manual | [`zephyr/modules/esp-provisioning/references/component.md`](../../zephyr/modules/esp-provisioning/references/component.md) |
| Debug journal | [journal.md](journal.md) |
