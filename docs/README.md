# Documentation

Product and implementation docs for the M5 Dual Key (DualKey) firmware.

## Product (all implementations)

| Document | Description |
|----------|-------------|
| [spec/product_spec.md](spec/product_spec.md) | Scope, hardware, MQTT, provisioning, BLE HID, operating modes |

## Rust (`rust/`)

| Document | Description |
|----------|-------------|
| [rust/env_setup.md](rust/env_setup.md) | Toolchain (espup, espflash), build, flash, troubleshooting |
| [rust/PROVISIONING_IMPL.md](rust/PROVISIONING_IMPL.md) | protocomm, GATT/SoftAP, code paths in `rust/src/esp_prov/` |
| [rust/journal.md](rust/journal.md) | Debug history — what we tried and whether it worked |

Kickstart / AI onboarding: [rust/rust-espressif-ai-starter-prompt.md](rust/rust-espressif-ai-starter-prompt.md).

## Zephyr (`zephyr/`)

| Document | Description |
|----------|-------------|
| [zephyr/env_setup.md](zephyr/env_setup.md) | `ZEPHYRPROJECTS`, West classic layout, manifest migration, IDE multi-root |

Implementation journal: [`zephyr/references/journal.md`](../zephyr/references/journal.md) in the app tree.

## Repository

- [Root README](../README.md) — product overview and implementation index
- [rust/README.md](../rust/README.md) — build and flash (Rust)
