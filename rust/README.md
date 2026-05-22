# Rust firmware (no_std)

`no_std` Rust application for the M5 Dual Key (ESP32-S3): BLE HID, Wi-Fi (STA + provisioning), MQTT.

**Cargo project:** [`app/`](app/) — build and flash from that directory.

## Build and flash

```powershell
cd rust/app
cargo build
cargo run
```

Requires the Espressif Rust toolchain (`espup`) and `espflash`. See [docs/rust/env_setup.md](../docs/rust/env_setup.md).

## Documentation

- [Product spec](../docs/spec/product_spec.md)
- [Environment setup](../docs/rust/env_setup.md)
- [Provisioning implementation](../docs/rust/PROVISIONING_IMPL.md)
- [Repository root README](../README.md)
