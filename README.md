# DualKey — M5 Dual Key firmware

Firmware for the **M5 Dual Key** (ESP32-S3): two keys with WS2812 status LEDs, Wi-Fi provisioning (Espressif protocomm), MQTT, and BLE HID (0/1 to a host). Wi-Fi and Bluetooth can run together in normal operation.

**Stack (Rust):** `no_std` Rust with **esp-hal**, **esp-radio** (Wi-Fi + BLE), Embassy, and MQTT over Wi-Fi STA.

**License:** Apache-2.0 — see [LICENSE](LICENSE).

---

## Operation

| Gesture | Action |
|--------|--------|
| **Short press** (key 1 or 2) | BLE HID key; MQTT publish; toggles that key’s LED dim/bright on the strip |
| **Hold ~3 s** key **1** alone | Wi-Fi provisioning: SoftAP + BLE GATT (Espressif app). Stops BLE HID. SSID/name **`PROV_DualKey`**. Device reboots after save |
| **Hold ~3 s** key **2** alone | Clear BLE bond, new random BLE address, re-pair as **`DualKey`** |
| **Hold ~3 s** **both** keys | Factory reset: clear Wi-Fi + BLE bond in NVS, reboot |

Power switch must be **RUN** (keys are active-low: press = low).

During **provisioning** or **BT re-pair**, MQTT / normal HTTP config server / BLE HID are not in normal service.

Full behavior, MQTT topics, and LED mapping: [docs/spec/product_spec.md](docs/spec/product_spec.md) (stack details: [Rust](docs/rust/rust_definitions.md), [Zephyr](docs/zephyr/zephyr_definitions.md)).

---

## Implementations

| Stack | Path | Docs |
|-------|------|------|
| **Rust** (no_std) | [`rust/`](rust/) | [rust/README.md](rust/README.md) |
| **Zephyr RTOS** | [`zephyr/`](zephyr/) | [zephyr/README.md](zephyr/README.md) · [env_setup](docs/zephyr/env_setup.md) |

---

## Documentation

### Product (all stacks)

| Document | Description |
|----------|-------------|
| [docs/spec/product_spec.md](docs/spec/product_spec.md) | Shared behavior — gestures, MQTT, provisioning, LEDs, hardware |
| [docs/rust/rust_definitions.md](docs/rust/rust_definitions.md) | Rust — code paths, topics |
| [docs/zephyr/zephyr_definitions.md](docs/zephyr/zephyr_definitions.md) | Zephyr — Kconfig, modules, alignment |

### Rust

| Document | Description |
|----------|-------------|
| [rust/README.md](rust/README.md) | Build and flash |
| [docs/rust/env_setup.md](docs/rust/env_setup.md) | Toolchain (espup, espflash), troubleshooting |
| [docs/rust/PROVISIONING_IMPL.md](docs/rust/PROVISIONING_IMPL.md) | protocomm, GATT/SoftAP in `rust/src/esp_prov/` |
| [docs/rust/journal.md](docs/rust/journal.md) | Debug history |

AI onboarding: [docs/rust/rust-espressif-ai-starter-prompt.md](docs/rust/rust-espressif-ai-starter-prompt.md).

### Zephyr

| Document | Description |
|----------|-------------|
| [zephyr/README.md](zephyr/README.md) | Build, Kconfig, project layout |
| [docs/zephyr/env_setup.md](docs/zephyr/env_setup.md) | West workspace, `ZEPHYR_BASE`, build, flash |
| [docs/zephyr/journal.md](docs/zephyr/journal.md) | Debug history — integration and bring-up |

---

## Links

- **M5 Chain DualKey:** [docs.m5stack.com](https://docs.m5stack.com/en/chain/Chain_DualKey)
- **Hardware (C demo):** [M5DualKey-UserDemo](https://github.com/m5stack/M5DualKey-UserDemo)
- **Rust on ESP:** [The Rust on ESP Book](https://docs.espressif.com/projects/rust/book/)
- **Zephyr Getting Started:** [docs.zephyrproject.org](https://docs.zephyrproject.org/latest/develop/getting_started/index.html)
- **ESP BLE Provisioning app:** [Android](https://play.google.com/store/apps/details?id=com.espressif.provble) · [iOS](https://apps.apple.com/us/app/esp-ble-provisioning/id1473590141)
- **Home Assistant:** [MQTT Binary Sensor](https://www.home-assistant.io/integrations/binary_sensor.mqtt/) · [MQTT trigger](https://www.home-assistant.io/docs/automation/trigger/#mqtt-trigger)
