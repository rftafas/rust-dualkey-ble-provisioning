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

**MQTT topics (1-based keys, HA):**

```text
dualkey/button/1/action   PRESS   (button 1)
dualkey/button/2/action   PRESS   (button 2)
dualkey/led/1/state       ON/OFF  (retain)
dualkey/led/2/state       ON/OFF  (retain)
dualkey/led/1/rgb         R,G,B   (subscribe, HA Light)
dualkey/led/2/rgb         R,G,B
```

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

See [env_setup.md](env_setup.md) for West workspace, `ZEPHYR_BASE`, build, and flash.

Board: **`esp32s3_devkitc/esp32s3/procpu`** with [`zephyr/app.overlay`](../../zephyr/app.overlay) for M5 Dual Key pins.

---

## Alignment with common product spec

Summary after 2026-05-22 alignment (baseline: [product spec](../spec/product_spec.md)). **Hardware validation on DualKey is still pending** — build-only verification so far.

| Area | Status |
|------|--------|
| Status LED combined hue | **Aligned** — `connectivity_status_rgb()` + `dualkey_led_set_status_hue()` |
| Provisioning reboot | **Aligned** — `sys_reboot()` on all prov exit paths |
| BT re-pair new address | **Aligned** — `hog_identity.c` + settings |
| Prov cancel button 1 only | **Aligned** — sw0 / key 0 only |
| LED auto-off 1 min | **Aligned** — `CONFIG_DUALKEY_LED_AUTO_OFF_MS` |
| MQTT HA Button + Light | **Aligned** — topics, retain, rgb subscribe |
| Factory reset scope | **Aligned** — Wi‑Fi + BLE bond only (MQTT settings kept) |
| MQTT TLS | **Gap (v1)** — stored in settings; connect skipped if enabled |

---

## References

| Resource | Link |
|----------|------|
| Product spec (baseline) | [product_spec.md](../spec/product_spec.md) |
| Zephyr Getting Started | [docs](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) |
| Zephyr boards (Espressif) | [docs](https://docs.zephyrproject.org/latest/boards/index.html#vendor-espressif) |
| esp-provisioning module manual | [`zephyr/modules/esp-provisioning/references/component.md`](../../zephyr/modules/esp-provisioning/references/component.md) |
| Debug journal | [journal.md](journal.md) |
