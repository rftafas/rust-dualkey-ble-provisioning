# ESP BLE provisioning (Zephyr) — DualKey

Zephyr RTOS application for the **M5 Stack Chain DualKey** (ESP32-S3): Wi‑Fi provisioning via the Espressif **ESP BLE Provisioning** stack, MQTT, BLE HID, and WS2812 status. Shared product behavior and pinout: [`docs/spec/product_spec.md`](../docs/spec/product_spec.md). Stack details: [`docs/zephyr/zephyr_definitions.md`](../docs/zephyr/zephyr_definitions.md).

---

## Local Kconfig (`Kconfig`)

Application options live in the repo root **`Kconfig`** (included by the build). They appear in **`menuconfig`** / **`guiconfig`** under grouped menus. **`prj.conf`** sets symbols with `CONFIG_*=y` / `CONFIG_*=n` / `CONFIG_*=<value>`.

| Menu | What it controls |
|------|------------------|
| **Wi‑Fi provisioning (Espressif protocomm)** | Module menu (**`CONFIG_ESP_PROVISIONING`**, **`CONFIG_ESP_PROV_*`**): session timeout, BLE idle-after-disconnect, HTTP **Connection: close** after `/proto-ver`, worker stack sizes, diagnostics tier. Normative API/Kconfig: [`modules/esp-provisioning/references/component.md`](modules/esp-provisioning/references/component.md). Product **`prj.conf`** overrides (e.g. 5 min timeout, idle disconnect off). |
| **SoftAP IPv4 (provisioning)** | SoftAP address, netmask, and DHCP pool base — keep consistent with **`prj.conf`** DHCP/captive-portal options. |
| **Physical buttons** | Second key ignored on bare dev kits (**`BUTTONS_IGNORE_KEY2`**), GPIO IRQ cancel during provisioning (**`BUTTONS_IRQ_PROV_CANCEL`**), debounce (**`BUTTONS_DEBOUNCE_MS`**), optional IRQ debug. |
| **Hardware watchdog (SoC MWDT)** | **`APP_HW_WATCHDOG`** and feed interval / timeout (**`APP_HW_WATCHDOG_*`**). |
| **DualKey LED / BLE HID** | BT re-pair timeouts and LED behavior (**`DUALKEY_BT_*`**), advertising name in AD (**`DUALKEY_BT_ADV_NAME_IN_AD`**), blue blink period (**`DUALKEY_LED_BLINK_MS`**), boot Wi‑Fi delay and DHCP wait (**`DUALKEY_WIFI_*`**), coordinator thread stack (**`DUALKEY_APP_THREAD_STACK_SIZE`**). |
| **Application diagnostics (DualKey)** | **`DUALKEY_APP_LOG_LEVEL`** (optional key-press / lifecycle content), LED command trace, noisy connectivity frame log. |
| **MQTT and HTTP (STA config)** | Broker string lengths, MQTT buffers/stack/queue, HTTP config server port and stack. |
| **DualKey — subsystems and logging** | Per-subsystem Zephyr log compile levels (**`DUALKEY_LOG_LEVEL_*`**: provisioning, pairing, MQTT+HTTP, BLE HID, app controller, platform). See comments in **`Kconfig`** for the ERR/WRN/INF/DBG audience model. |

Zephyr’s own options remain in **`prj.conf`** (networking, BLE, Wi‑Fi, heap, etc.). For deep protocol taps, the README previously noted: merge **`trace-app.conf`** (`west build -- -DEXTRA_CONF_FILE=trace-app.conf`) or enable diagnostics in **`prj.conf`**; SoftAP DNS/TCP **MSG_PEEK** taps require **Packet sniffing** / developer transport as described in **`Kconfig`** help.

---

## Operation

| Mode | How to enter | Behavior |
|------|----------------|----------|
| **Normal** | Default after boot | Two keys toggle logical LED state; **WS2812** shows **per-pixel** connectivity (pixel 0 ≈ Wi‑Fi STA, pixel 1 ≈ BLE HID). With Wi‑Fi up, the device publishes MQTT (**press** + retained **ON/OFF** — see product spec). With BLE HID connected (and not provisioning/pairing), **key 1** sends **`0`**, **key 2** sends **`1`**. Wi‑Fi and Bluetooth can be active together. |
| **Wi‑Fi provisioning** | **Button 1 alone** — long hold (~3 s, threshold from firmware) | **SoftAP** SSID **`PROV_DualKey`** and **BLE** provisioning run together; use the **ESP BLE Provisioning** app (**SoftAP** or **BLE** transport), PoP **`abcd1234`**. LEDs blink **blue** on both pixels. **Whichever transport finishes first wins.** Session ends with **reboot** on success, **5 min** timeout, or cancel (e.g. button 1 short press per product spec). |
| **Bluetooth re-pair** | **Button 2 alone** — long hold (~3 s) | Clears BLE bond, new random address, HID advertises **`DualKey`**. Blue blink until bonded; **no full reboot** on success. Stalled SMP can disconnect after ~**30 s** (tunable via **`DUALKEY_BT_PAIR_SMP_STALL_MS`**). |
| **Factory reset** | **Both buttons** — long hold (~3 s) | Clears Wi‑Fi credentials, MQTT settings, BLE bond; **reboots**. |

Provisioning logging (protocol hex, SoftAP wire taps) is **off** in default **`prj.conf`**. Enable only for bring-up.

Further detail: [`docs/spec/product_spec.md`](../docs/spec/product_spec.md) (gestures, MQTT, LED mapping, QR JSON). Zephyr implementation gaps: [`docs/zephyr/zephyr_definitions.md`](../docs/zephyr/zephyr_definitions.md).

---

## Hardware

| Item | Detail |
|------|--------|
| **Product** | **M5 Stack Chain DualKey** (e.g. SKU C147): **ESP32-S3FN8**, two mechanical keys, two **WS2812** RGB pixels (one logical LED per key). |
| **Pinout (product)** | **KEY_1** GPIO **0**, **KEY_2** GPIO **17**, **WS2812 data** GPIO **21**, **WS2812_PWR** GPIO **40** (LED power). Sources: [M5 Chain DualKey docs](https://docs.m5stack.com/en/chain/Chain_DualKey), [M5DualKey-UserDemo](https://github.com/m5stack/M5DualKey-UserDemo). |
| **This repository’s build target** | **`esp32s3_devkitc/esp32s3/procpu`** with **[`app.overlay`](app.overlay)**: maps DualKey-style GPIOs onto **ESP32-S3-DevKitC**. Console is **USB Serial/JTAG** (CDC on the USB port), not UART0 on GPIO43/44. **`CONFIG_BUTTONS_IGNORE_KEY2=y`** if GPIO17 is unwired on a bare dev kit; on real DualKey hardware leave the second key enabled. |

WS2812 is driven via **SPI** (`worldsemi,ws2812-spi` in the overlay). During Wi‑Fi provisioning or BT re-pair, **both** pixels blink the same blue; in normal status mode, per-key brightness reflects toggle state on top of connectivity hue.

---

## Links

### Documentation (this repo)

| Document | Description |
|----------|-------------|
| [`../docs/spec/product_spec.md`](../docs/spec/product_spec.md) | Shared product behavior, buttons/LEDs, MQTT, hardware |
| [`../docs/zephyr/zephyr_definitions.md`](../docs/zephyr/zephyr_definitions.md) | Zephyr stack — code paths, Kconfig, alignment |
| [`modules/esp-provisioning/references/component.md`](modules/esp-provisioning/references/component.md) | Provisioning module — API, Kconfig, protocol |
| [`modules/esp-provisioning/references/journal.md`](modules/esp-provisioning/references/journal.md) | Provisioning module — debugging notes |
| [`../docs/zephyr/env_setup.md`](../docs/zephyr/env_setup.md) | West workspace, build, flash |
| [`../docs/zephyr/journal.md`](../docs/zephyr/journal.md) | Bring-up journal and fixes |

### Zephyr & Espressif

| Resource | URL |
|----------|-----|
| Zephyr Getting Started | [docs.zephyrproject.org — Getting Started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) |
| Zephyr application development (overlays, `DTC_OVERLAY_FILE`) | [Application development](https://docs.zephyrproject.org/latest/develop/application/index.html#application) |
| ESP-IDF Wi‑Fi provisioning (protocol context) | [Espressif Wi‑Fi provisioning](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/wifi_provisioning.html) |
| ESP BLE Provisioning — Android | [Google Play](https://play.google.com/store/apps/details?id=com.espressif.provble) |
| ESP BLE Provisioning — iOS | [App Store](https://apps.apple.com/us/app/esp-ble-provisioning/id1473590141) |
| esp-idf-provisioning-android | [GitHub](https://github.com/espressif/esp-idf-provisioning-android) |

### M5 Stack & Home Assistant (product integration)

| Resource | URL |
|----------|-----|
| M5 Chain DualKey | [docs.m5stack.com — Chain DualKey](https://docs.m5stack.com/en/chain/Chain_DualKey) |
| M5DualKey-UserDemo (pinout reference) | [GitHub — M5DualKey-UserDemo](https://github.com/m5stack/M5DualKey-UserDemo) |
| Home Assistant MQTT Binary Sensor | [MQTT Binary Sensor](https://www.home-assistant.io/integrations/binary_sensor.mqtt/) |
| Home Assistant MQTT trigger | [Automation MQTT trigger](https://www.home-assistant.io/docs/automation/trigger/#mqtt-trigger) |

---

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

Optional trace config merge:

```powershell
west build -- -DEXTRA_CONF_FILE=trace-app.conf
```

## Repository layout

| Path | Purpose |
|------|---------|
| [`src/main.c`](src/main.c) | Application entry. |
| [`prj.conf`](prj.conf) | Zephyr + app Kconfig fragments. |
| [`Kconfig`](Kconfig) | App-local menus and options (see [Local Kconfig](#local-kconfig-kconfig)). |
| [`app.overlay`](app.overlay) | Devicetree: DualKey keys, WS2812 power, SPI WS2812 strip. |
| [`../docs/zephyr/`](../docs/zephyr/) | Env setup, journal, stack definitions |
| `../zephyr/west.yml` | Upstream West manifest (module pins); OS version = **`zephyr/`** Git checkout + **`west update`**. |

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
