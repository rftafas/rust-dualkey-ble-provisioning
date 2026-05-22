# DualKey — M5 Dual Key firmware

Firmware for the **M5 Dual Key** (ESP32-S3): two keys with WS2812 status LEDs, Wi-Fi provisioning (Espressif protocomm), MQTT, and BLE HID (0/1 to a host). Wi-Fi and Bluetooth can run together in normal operation.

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

Full behavior, MQTT topics, and LED mapping: [docs/spec/product_spec.md](docs/spec/product_spec.md).

---

## Implementations

| Stack | Path | Build |
|-------|------|--------|
| **Rust** (no_std) | [`rust/app/`](rust/app) | [rust/README.md](rust/README.md) |
| **Zephyr RTOS** | *integration pending* | Local `zephyr/` tree; not yet committed to this repo (round B) |

---

## Documentation

- [docs/README.md](docs/README.md) — index
- [docs/spec/product_spec.md](docs/spec/product_spec.md) — product behavior
- [docs/rust/env_setup.md](docs/rust/env_setup.md) — Rust toolchain, build, flash

---

## Links

- **Hardware (C demo):** [M5DualKey-UserDemo](https://github.com/m5stack/M5DualKey-UserDemo)
- **Rust on ESP:** [The Rust on ESP Book](https://docs.espressif.com/projects/rust/book/)
- **ESP BLE Provisioning app:** [Android](https://play.google.com/store/apps/details?id=com.espressif.provble) · [iOS](https://apps.apple.com/us/app/esp-ble-provisioning/id1473590141)

---

## CI

On push/PR to `main` / `master`, GitHub Actions builds `rust/app` (release + dev) and runs `cargo fmt --check`. See [.github/workflows/ci.yml](.github/workflows/ci.yml).
