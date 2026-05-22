# Rust stack definitions — DualKey

Implementation details for the **Rust** firmware (`rust/`). Shared product behavior: [product spec](../spec/product_spec.md).

---

## Stack

| Path | Stack |
|------|--------|
| [`rust/`](../../rust/) | `no_std` Rust; **esp-hal**, **esp-radio** (WiFi + BLE) |

---

## Code paths

| Area | Location |
|------|----------|
| Long-hold threshold | `LONG_HOLD_MS` in [`rust/src/button_panel.rs`](../../rust/src/button_panel.rs) |
| Buttons / gestures | [`rust/src/button_panel.rs`](../../rust/src/button_panel.rs) |
| WS2812 / status LED | [`rust/src/led_strip.rs`](../../rust/src/led_strip.rs) — `LedStripController` (color, ON/OFF, Toggle, Blink), blink phase task; main loop calls `frame()` |
| WiFi provisioning | [`rust/src/esp_prov/`](../../rust/src/esp_prov/) — protocomm over SoftAP + BLE GATT concurrently |
| BLE HID | [`rust/src/ble_hid/`](../../rust/src/ble_hid/) |
| MQTT + config HTTP | [`rust/src/mqtt/`](../../rust/src/mqtt/) |

**Provisioning:** SSID and BLE name **`PROV_DualKey`**. Protocol: sec1 (Curve25519 + AES-256-CTR), WiFi config + scan protobuf. App: ESP BLE Provisioning (**SoftAP** or **BLE** transport). Protocol modules (`sec1.rs`, `protocomm.rs`) are transport-agnostic. Details: [PROVISIONING_IMPL.md](PROVISIONING_IMPL.md).

**MQTT:** no_std-capable MQTT client; config from NVS (set via config page). Reconnect to broker when WiFi is restored after disconnect. When WiFi or the broker is unavailable, key press and LED state MQTT messages are **dropped** (not queued) until connected.

---

## MQTT topics (examples)

```text
# Key press (each physical press)
Topic:   dualkey/button/1/action
Payload: PRESS

# LED state (toggle state, retain optional)
Topic:   dualkey/led/1/state
Payload: ON  |  OFF
```

Home Assistant: [MQTT Button](https://www.home-assistant.io/integrations/button.mqtt/) for press; [MQTT Light](https://www.home-assistant.io/integrations/light.mqtt/) for LED state (including color when RGB).

---

## Resolved decisions (Rust)

| # | Decision | Status |
|---|----------|--------|
| 1 | **MQTT topic and payload format** | **Resolved.** Key: HA MQTT Button — payload **PRESS**. LED: HA MQTT Light — state **ON**/**OFF**. |

---

## References

| Resource | Link |
|----------|------|
| Rust on ESP Book | [docs](https://docs.espressif.com/projects/rust/book/) |
| no_std training | [docs](https://docs.esp-rs.org/no_std-training/) |
| esp32_rust_provisioning (ideas) | [GitHub](https://github.com/mzakharo/esp32_rust_provisioning) |
| Build / flash | [rust/README.md](../../rust/README.md), [env_setup.md](env_setup.md) |
