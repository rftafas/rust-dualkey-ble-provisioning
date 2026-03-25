# rust-mqtt-dualkey

`no_std` Rust firmware for the **M5 Dual Key** (ESP32-S3): BLE HID keyboard (two keys), Wi-Fi (STA + optional provisioning), and MQTT-related hooks.

**License:** Apache-2.0 — see [LICENSE](LICENSE).

---

## Operation

| Gesture | Action |
|--------|--------|
| **Short press** (key 1 or 2) | BLE HID key; MQTT publish; toggles that key’s LED dim/bright on the strip |
| **Hold ~3 s** key **1** alone | Wi-Fi provisioning: SoftAP + BLE GATT (Espressif app). Stops BLE HID. SSID/name **`PROV_DualKey`**. Device reboots after save |
| **Hold ~3 s** key **2** alone | Clear BLE bond, new random BLE address, re-pair as **`DualKey`** |
| **Hold ~3 s** **both** keys | Factory reset: clear Wi-Fi + BLE bond in NVS, reboot |

Power switch must be **RUN** (keys are active-low: press = low). Slide switches are read for status only.

During **provisioning** or **BT re-pair**, MQTT / normal HTTP config server / BLE HID are not in normal service.

---

## LEDs (2× WS2812)

| Pixel | Meaning | Red | Yellow | Green |
|-------|---------|-----|--------|-------|
| **1** (key 1 side) | Wi-Fi | No credentials saved | Saved, not online (no IPv4) | Online |
| **2** (key 2 side) | Bluetooth HID | Not paired | Paired, not connected | Paired + connected |

**Both blink blue** — Wi-Fi provisioning active, or BT re-pair until a new bond exists.

---

## Important links

- **Project generator (no_std):** [esp-generate](https://github.com/esp-rs/esp-generate) — use this to scaffold the app (ESP32-S3, alloc, wifi, BLE, embassy). To align with the ecosystem, (re)generate then add our code; see [references/spec/env_setup.md](references/spec/env_setup.md) § Using esp-generate.
- **Hardware reference (C demo):** [M5DualKey-UserDemo](https://github.com/m5stack/M5DualKey-UserDemo) — ESP-IDF demo; pinout and behavior.
- **Rust on ESP:** [The Rust on ESP Book](https://docs.espressif.com/projects/rust/book/) — installation, toolchain, writing apps.
- **no_std on Espressif:** [Embedded Rust (no_std) training](https://docs.espressif.org/no_std-training/) — bare-metal flow.
- **MQTT on ESP32-S3 (no_std):** [esp32s3-no-std-async-mqtt-demo](https://github.com/JurajSadel/esp32s3-no-std-async-mqtt-demo) — reference for async MQTT; [esp32s3-no-std-async-tls-mqtt](https://github.com/sambenko/esp32s3-no-std-async-tls-mqtt) if you need TLS later.
- **HAL / WiFi+BLE:** [esp-rs/esp-hal](https://github.com/esp-rs/esp-hal), [esp-radio](https://github.com/esp-rs/esp-hal/tree/main/esp-radio) (esp-wifi is being deprecated).

Product spec and design docs: [references/spec/](references/spec/) ([product_spec.md](references/spec/product_spec.md), [env_setup.md](references/spec/env_setup.md)). Other: [references/README.md](references/README.md), [scratch/README.md](scratch/README.md) (tools).

---

## Build and flash

From the `app/` directory:

```bash
cargo build
cargo run   # or: espflash flash target/.../app
```

Requires the Espressif Rust toolchain (e.g. via `espup`) and `espflash`; see the Rust on ESP Book for setup.

---

## Testing (CI on GitHub)

On every **push** and **pull request** (branches `main` / `master`), GitHub Actions:

1. **Build** — Installs the ESP Xtensa Rust toolchain ([esp-rs/xtensa-toolchain](https://github.com/esp-rs/xtensa-toolchain)) and runs `cargo build` and `cargo build --release` in `app/`. This is the main automated check: if it compiles, the firmware is at least syntactically and type-correct.
2. **Format** — Runs `cargo fmt -- --check` with the stable toolchain to enforce consistent style.

No hardware is required in CI. Flashing and runtime testing (buttons, LEDs, MQTT, BLE) are done locally; see [references/spec/env_setup.md](references/spec/env_setup.md) for build and flash steps.
