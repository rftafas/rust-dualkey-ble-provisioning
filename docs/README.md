# Documentation

Product and implementation docs for the M5 Dual Key (DualKey) firmware.

## Product (all implementations)

| Document | Description |
|----------|-------------|
| [spec/product_spec.md](spec/product_spec.md) | Shared product behavior — gestures, MQTT, provisioning, LEDs, hardware |
| [rust/rust_definitions.md](rust/rust_definitions.md) | Rust stack — code paths, topics, build links |
| [zephyr/zephyr_definitions.md](zephyr/zephyr_definitions.md) | Zephyr stack — Kconfig, modules, alignment gaps |

## Rust (`rust/`)

| Document | Description |
|----------|-------------|
| [rust/env_setup.md](rust/env_setup.md) | Toolchain (espup, espflash), build, flash, troubleshooting |
| [rust/PROVISIONING_IMPL.md](rust/PROVISIONING_IMPL.md) | protocomm, GATT/SoftAP, code paths in `rust/src/esp_prov/` |
| [rust/journal.md](rust/journal.md) | Debug history — what we tried and whether it worked |

Kickstart / AI onboarding: [rust/rust-espressif-ai-starter-prompt.md](rust/rust-espressif-ai-starter-prompt.md).

## Zephyr (`zephyr/` app + `docs/zephyr/`)

| Document | Description |
|----------|-------------|
| [zephyr/env_setup.md](zephyr/env_setup.md) | West workspace, junction, build, flash, overlay |
| [zephyr/journal.md](zephyr/journal.md) | Debug history — integration and bring-up |
| [zephyr/zephyr_definitions.md](zephyr/zephyr_definitions.md) | Stack-specific implementation details |

## Repository

- [Root README](../README.md) — product overview and implementation index
- [rust/README.md](../rust/README.md) — build and flash (Rust)
- [zephyr/README.md](../zephyr/README.md) — app overview (Zephyr)
