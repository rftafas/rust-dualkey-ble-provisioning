# ESP BLE provisioning (Zephyr) — DualKey

Zephyr RTOS application for the **M5 Stack Chain DualKey** (ESP32-S3): WiFi provisioning via the Espressif **ESP BLE Provisioning** stack, MQTT, BLE HID, and WS2812 status — as described in [`references/product_spec.md`](references/product_spec.md).

**Base board:** [`app.overlay`](app.overlay) layers on **ESP32-S3-DevKitC** (`esp32s3_devkitc/esp32s3/procpu`). It maps DualKey-style GPIOs (keys, WS2812, power) onto that dev kit. **Two keys** (M5 DualKey): both used for gestures unless you set **`CONFIG_BUTTONS_IGNORE_KEY2`** for a bare board without GPIO17 wired.

**Provisioning logging (sniff / hex):** **off** in default **`prj.conf`** (`CONFIG_ESP_PROV_*` protocol taps set to **`n`**). For bring-up, set those options to **`y`** in **`prj.conf`** or merge **`trace-app.conf`** (`west build -- -DEXTRA_CONF_FILE=trace-app.conf`). SoftAP DNS/TCP **MSG_PEEK** taps need **`CONFIG_ESP_PROV_DEVELOPER_TRANSPORT=y`** and **`CONFIG_ESP_PROV_SOFTAP_NET_HEX=y`**.

**WS2812:** During Wi‑Fi provisioning or BT re-pair, **both** pixels blink the same blue; per-key brightness applies in normal status mode and short-press toggles.

**Current state:** DualKey **button gestures** in [`src/buttons.c`](src/buttons.c) and **WiFi provisioning**: key **0** long hold runs [`esp_prov_run()`](src/esp_prov/esp_prov.h). Full protocomm lives under [`src/esp_prov/`](src/esp_prov/). Product behavior: [`references/product_spec.md`](references/product_spec.md).

## Requirements

- [Zephyr Getting Started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html): **west**, **Zephyr SDK**, **CMake**, **Ninja**, **Python 3**, **Git**, and host tools (including **dtc** on Windows).
- **ESP32-S3-DevKitC** (`esp32s3_devkitc/esp32s3/procpu`), matching this tree’s devicetree overlay.

## West workspace

This app expects a **standard Zephyr West workspace**: **`.west/config`** points the manifest at **`zephyr/west.yml`** (the file inside the **`zephyr/`** clone). The West topdir is the directory that contains **`.west/`**, **`zephyr/`**, and **`modules/`**; this app is usually a **sibling** of **`zephyr/`** (e.g. `zephyrprojects/esp-ble-provisioning`).

Bootstrap (follow [Zephyr Getting Started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html); empty folder → workspace):

```powershell
Set-Location C:\path\to\workspace
west init -m https://github.com/zephyrproject-rtos/zephyr --mr v4.2.0 .
west update
git clone <your-remote-url> esp-ble-provisioning
```

Pin the **Zephyr OS version** with **`git checkout <tag>`** in **`zephyr/`** (then **`west update`** so modules match), not by editing **`zephyr/west.yml`** by hand.

Then:

```powershell
Set-Location esp-ble-provisioning
west zephyr-export
```

## Build and flash

Devicetree and hardware mapping live in [`app.overlay`](app.overlay). The build pins that file via [`CMakeLists.txt`](CMakeLists.txt) (`DTC_OVERLAY_FILE`), as in Zephyr’s [application development](https://docs.zephyrproject.org/latest/develop/application/index.html#application) docs.

```powershell
west build -b esp32s3_devkitc/esp32s3/procpu .
west flash
```

**Serial log:** The overlay sets **`zephyr,console`** to the on-chip **USB Serial/JTAG** device. Open the **USB CDC** COM port (same cable as flash), usually **115200 8N1**—not the separate UART0 pins (GPIO43/44).

Use `west build --pristine` (or `-p always`) after large config or devicetree changes.

## Repository layout

| Path | Purpose |
|------|---------|
| [`src/main.c`](src/main.c) | Application entry (placeholder). |
| [`prj.conf`](prj.conf) | Zephyr Kconfig (GPIO, Wi‑Fi APSTA, BLE, provisioning, MQTT, …). |
| [`app.overlay`](app.overlay) | Devicetree: DualKey keys, WS2812 power, SPI WS2812 strip. |
| [`references/`](references/) | Product spec, provisioning, [journal.md](references/journal.md) (lab notebook), [env_setup.md](references/env_setup.md). |
| `../zephyr/west.yml` | Upstream West manifest (module pins); OS version = **`zephyr/`** Git checkout + **`west update`**. |

## Further reading

- [`references/env_setup.md`](references/env_setup.md) — detailed setup (Windows-oriented).
- [`references/journal.md`](references/journal.md) — lab notebook: issues we hit and how we fixed them.
- [`references/provisioning.md`](references/provisioning.md) — provisioning protocol notes.
- [`references/product_spec.md`](references/product_spec.md) — full product behavior and hardware.

## Zephyr upstream clone (optional)

If you keep a **separate Zephyr git clone** for patches you intend to submit upstream (e.g. `C:\Projetos\zephyr`), use that tree when preparing pull requests: branch from `main`, commit there, and push to your fork.

To **build this app** against that clone instead of the Zephyr copy under your west workspace, point the build at it:

```powershell
$env:ZEPHYR_BASE = "C:\Projetos\zephyr"
west build -p always .
```

You still need HAL/modules on the linker/compiler path—either use a west workspace whose `west update` matches that Zephyr revision, or rely on a full workspace where `ZEPHYR_BASE` overrides only the RTOS tree. Keep the two Zephyr checkouts in sync (same revision) when testing changes you plan to upstream.

## License

SPDX-License-Identifier: **Apache-2.0** (see file headers in source).
