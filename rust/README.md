# Rust firmware — build and flash

`no_std` Rust application for the M5 Dual Key (ESP32-S3). Build and flash from this directory.

**Product behavior** (gestures, MQTT, provisioning, BLE HID): [docs/spec/product_spec.md](../docs/spec/product_spec.md), [rust_definitions.md](../docs/rust/rust_definitions.md), and [root README](../README.md).

---

## Prerequisites

Install the Espressif Rust toolchain (`espup`), `espflash`, and the `esp` toolchain. Full checklist: [docs/rust/env_setup.md](../docs/rust/env_setup.md).

---

## Quick start

```powershell
cd rust
cargo build
cargo run
```

- **`cargo run`** builds, flashes the connected ESP32-S3, and opens the serial monitor.
- Specific port: `$env:ESPFLASH_PORT="COM6"; cargo run`
- Release build: `cargo build --release`

---

## Dev ergonomics

**Log level** — firmware uses **`ESP_LOG`** (not `RUST_LOG`). Default `info` is set in [`.cargo/config.toml`](.cargo/config.toml):

```powershell
$env:ESP_LOG = "debug"
```

**IDE** — open [`dualkey-provisioning.code-workspace`](../dualkey-provisioning.code-workspace) in Cursor/VS Code for rust-analyzer and the default build task (`Ctrl+Shift+B` → `cargo build` in this folder).

---

## Project layout

| Path | Purpose |
|------|---------|
| [`src/`](src/) | Firmware modules (BLE HID, provisioning, MQTT, buttons, LEDs) |
| [`build.rs`](build.rs) | Linker script resolution (`linkall.x`, `rom_functions.x`) |
| [`.cargo/config.toml`](.cargo/config.toml) | Target, `espflash` runner, `ESP_LOG`, `build-std` |
| [`rust-toolchain.toml`](rust-toolchain.toml) | Pins the `esp` toolchain |
| [`wokwi.toml`](wokwi.toml) | Wokwi simulation config |

---

## CI

On push/PR to `main` / `master`, GitHub Actions builds this crate (release + dev) and runs `cargo fmt --check`. See [`.github/workflows/ci.yml`](../.github/workflows/ci.yml).

---

## Further reading

- [docs/rust/env_setup.md](../docs/rust/env_setup.md) — toolchain install, troubleshooting
- [docs/rust/PROVISIONING_IMPL.md](../docs/rust/PROVISIONING_IMPL.md) — protocomm / GATT / SoftAP code paths
