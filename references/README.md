# References

Documentation and product spec for the M5 Dual Key Rust firmware.

## Design and setup docs (in `spec/`)

All design and setup markdown docs live under **spec/**:

- **Product spec** — [spec/product_spec.md](spec/product_spec.md) (scope, hardware, MQTT, provisioning, BLE HID).
- **Environment setup** — [spec/env_setup.md](spec/env_setup.md) (toolchain, espup, espflash, build, troubleshooting).
- **BLE provisioning (technical)** — [spec/PROVISIONING_IMPL.md](spec/PROVISIONING_IMPL.md) (protocomm, GATT UUIDs, ESP-IDF parity, code paths).

**Project start (this repo)** — [rust-kickstart-with-ai.md](rust-kickstart-with-ai.md): onboarding, layout, build/flash, hardware notes.

Add new design docs under `spec/` as needed.

## Other

- **Important links** — [repository root README](../README.md) (M5DualKey-UserDemo, Rust on ESP, training).
- Use this folder for datasheets and pinouts; keep `product_spec.md` aligned with shipping behavior.
