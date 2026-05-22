# Zephyr firmware — build and flash

Zephyr RTOS application for the M5 Dual Key (ESP32-S3). Build and flash from this directory.

West workspace, `ZEPHYR_BASE`, and toolchain: [docs/zephyr/env_setup.md](../docs/zephyr/env_setup.md).

**Provisioning module:** [esp-provisioning-zephyr](https://github.com/rftafas/esp-provisioning-zephyr) as a git submodule at [`modules/esp-provisioning/`](modules/esp-provisioning/). After clone: `git submodule update --init --recursive`.

---

## Quick start

Requires `ZEPHYR_BASE` set (see env_setup). From this directory:

```powershell
cd zephyr
west build -b esp32s3_devkitc/esp32s3/procpu -p always
west flash
```

- **Serial log:** USB CDC on the DevKit USB port (**115200 8N1**), not UART0 on GPIO43/44 — see [`app.overlay`](app.overlay).
- **Pristine rebuild:** `-p always` (or `west build -t pristine`) after large Kconfig or devicetree changes.
- **Trace config:** `west build -b esp32s3_devkitc/esp32s3/procpu -- -DEXTRA_CONF_FILE=trace-app.conf`

---

## Build target and devicetree

| Item | Detail |
|------|--------|
| **Board** | `esp32s3_devkitc/esp32s3/procpu` (default in [`CMakeLists.txt`](CMakeLists.txt)) |
| **Overlay** | [`app.overlay`](app.overlay) — DualKey keys (GPIO0, GPIO17), WS2812 on SPI2 MOSI GPIO21, power GPIO40 |
| **Bare dev kit** | `CONFIG_BUTTONS_IGNORE_KEY2=y` in [`prj.conf`](prj.conf) if GPIO17 is unwired; disable on real DualKey hardware |

Pinout and product behavior: [docs/spec/product_spec.md](../docs/spec/product_spec.md).

---

## Local Kconfig (`Kconfig`)

Application options appear in **`menuconfig`** / **`guiconfig`**. **`prj.conf`** sets `CONFIG_*` values.

| Menu | What it controls |
|------|------------------|
| **Wi‑Fi provisioning (Espressif protocomm)** | Module menu (`CONFIG_ESP_PROVISIONING`, `CONFIG_ESP_PROV_*`); see [`modules/esp-provisioning/references/component.md`](modules/esp-provisioning/references/component.md) |
| **SoftAP IPv4 (provisioning)** | SoftAP address, netmask, DHCP pool — keep aligned with **`prj.conf`** |
| **Physical buttons** | `BUTTONS_IGNORE_KEY2`, debounce, provisioning cancel |
| **Hardware watchdog** | `APP_HW_WATCHDOG_*` |
| **DualKey LED / BLE HID** | BT re-pair timeouts, advertising name, Wi‑Fi boot delay, coordinator stack |
| **Application diagnostics** | `DUALKEY_APP_LOG_LEVEL`, LED trace, connectivity frame log |
| **MQTT and HTTP (STA config)** | Broker strings, buffers, HTTP config server |
| **DualKey — subsystems and logging** | Per-subsystem log levels (`DUALKEY_LOG_LEVEL_*`) |

Zephyr core options (networking, BLE, Wi‑Fi, heap) stay in **`prj.conf`**.

---

## Project layout

| Path | Purpose |
|------|---------|
| [`src/`](src/) | Application (coordinator, Wi‑Fi, MQTT, BLE HID, buttons, LEDs) |
| [`modules/esp-provisioning/`](modules/esp-provisioning/) | Provisioning Zephyr module (submodule) |
| [`prj.conf`](prj.conf) | Zephyr + app Kconfig fragments |
| [`Kconfig`](Kconfig) | App-local menus |
| [`app.overlay`](app.overlay) | Devicetree overlay (pinned via `DTC_OVERLAY_FILE` in CMake) |
| [`CMakeLists.txt`](CMakeLists.txt) | Board default, `ZEPHYR_EXTRA_MODULES`, sources |

---

## Further reading

- [docs/zephyr/zephyr_definitions.md](../docs/zephyr/zephyr_definitions.md) — code paths, alignment with product spec
- [docs/zephyr/journal.md](../docs/zephyr/journal.md) — bring-up and integration notes
- [modules/esp-provisioning/references/component.md`](modules/esp-provisioning/references/component.md) — provisioning API and protocol
- [modules/esp-provisioning/references/journal.md`](modules/esp-provisioning/references/journal.md) — module debugging
