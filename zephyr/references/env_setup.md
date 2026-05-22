# Environment setup (Zephyr, ESP32-S3)

Use this as a checklist. Commands shown for **PowerShell** on Windows; adapt paths for Linux or macOS.

Firmware sources live under [`../src/`](../src/). Product behavior: [product_spec.md](product_spec.md). Provisioning module: [`../modules/esp-provisioning/references/component.md`](../modules/esp-provisioning/references/component.md).

## 0. Follow Zephyr’s Getting Started

**Zephyr patch hygiene (upstream OS):** follow [Contributing](https://docs.zephyrproject.org/latest/contribute/index.html), run `scripts/checkpatch.pl` on patches before submitting, and do not edit the Zephyr tree in this workspace unless you explicitly allow it (see `.cursor/rules/`). Application-only changes stay in this repo.

Zephyr’s toolchain and SDK versions change between releases. Use the official guide as the source of truth:

- [Getting Started Guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html)

Install **west**, the **Zephyr SDK** (version required by your Zephyr checkout), and host dependencies (**CMake**, **Ninja**, **Python 3**, **Git**) as documented there.

## 1. Prerequisites

- **Python 3**: [python.org](https://www.python.org/downloads/) — used by `west` and Zephyr’s build system.
- **Git**: [git-scm.com](https://git-scm.com/).
- **CMake** and **Ninja**: per Zephyr Getting Started.
- **west**: `pip install west` (or a venv as recommended in the guide).

## 2. West workspace (default: manifest in `zephyr/`)

The **West topdir** is the directory that contains **`.west/`**, **`zephyr/`**, and **`modules/`**. In the **default** Zephyr layout, **`.west/config`** sets **`manifest.path = zephyr`**, so the active manifest is **`zephyr/west.yml`** (module pins for whatever commit you have checked out in **`zephyr/`**). This app is usually a **sibling** of **`zephyr/`** (e.g. `zephyrprojects/esp-ble-provisioning`).

Pin the **Zephyr OS version** with **`git checkout <tag-or-branch>`** inside **`zephyr/`**, then run **`west update`** so modules match. Do not rely on hand-editing **`zephyr/west.yml`** for version bumps — it is upstream-owned and tied to the **`zephyr/`** tree revision.

After **`west update`**, do not commit **`.west/`**.

### A. New workspace (Zephyr Getting Started)

```powershell
mkdir C:\Projetos\zephyr-work && Set-Location C:\Projetos\zephyr-work
west init -m https://github.com/zephyrproject-rtos/zephyr --mr v4.2.0 .
west update
git clone https://github.com/<org>/esp-ble-provisioning.git
```

Build **from inside the app** (`west` walks up to find `.west/`):

```powershell
Set-Location .\esp-ble-provisioning
west zephyr-export
west build -b esp32s3_devkitc/esp32s3/procpu -p always .
west flash
```

### B. Custom root `west.yml` (optional)

Some teams keep a **`west.yml` at the workspace root** and set **`manifest.path = .`** so **`zephyr`** is a normal West project. This app does **not** require that layout; use Zephyr/West docs if you adopt it.

### Repair: `local configuration file not found`

Recreate or fix the workspace per the [Getting Started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html). The manifest repository path in **`.west/config`** must point at the project that contains the active **`west.yml`** (for default installs, **`zephyr`**).

## 3. Board target (ESP32-S3)

Until a dedicated **M5 Dual Key** board exists in upstream Zephyr, this app uses **[`app.overlay`](../app.overlay)** (pinned in [`CMakeLists.txt`](../CMakeLists.txt) via `DTC_OVERLAY_FILE`) on a generic ESP32-S3 dev kit:

| Zephyr board (PROCPU) | Notes |
|----------------------|--------|
| `esp32s3_devkitc/esp32s3/procpu` | ESP32-S3-DevKitC; default `BOARD` in [`CMakeLists.txt`](../CMakeLists.txt); [`app.overlay`](../app.overlay) pin map. |

The overlay maps the **two keys** (GPIO0, GPIO17) and **WS2812** (`worldsemi,ws2812-spi` on SPI2, MOSI GPIO21; GPIO40 power enable via `gpio-hog`) from [product_spec.md](product_spec.md). UART is not used for app I/O; GPIO17 is key 2, not UART1. Kconfig is consolidated in [`prj.conf`](../prj.conf); see [journal.md](journal.md) if overlays seem ignored.

See [Zephyr boards — Espressif](https://docs.zephyrproject.org/latest/boards/index.html#vendor-espressif) for flashing and **procpu** qualifiers.

## 4. Build and flash

**App sibling of `zephyr/`** (§2A): **`cd`** into this repo, then:

```powershell
Set-Location <west-topdir>\zephyr-esp-ble-provisioning
west zephyr-export
west build -b esp32s3_devkitc/esp32s3/procpu -p always .
west flash
```

**App next to the west topdir** (e.g. topdir is **`C:\Projetos\zephyr`**, app is **`C:\Projetos\zephyr-esp-ble-provisioning`**): run **`west`** from the topdir and pass the app path:

```powershell
Set-Location C:\Projetos\zephyr
west zephyr-export
west build -b esp32s3_devkitc/esp32s3/procpu -p always ..\zephyr-esp-ble-provisioning
west flash
```

**`build/`** ends up under the app (see [`.gitignore`](../.gitignore)).

**Other layout** (app not under the same topdir): **`cd`** to where **`.west`** lives, then **`west build … <path-to-this-repo>`** (and **`west flash -d <path-to-this-repo>\build`** if needed):

```powershell
Set-Location C:\Projetos\zephyrproject
west zephyr-export
west build -b esp32s3_devkitc/esp32s3/procpu -p always C:\path\to\zephyr-esp-ble-provisioning
west flash -d C:\path\to\zephyr-esp-ble-provisioning\build
```

- **`-p always`** (or `-p auto`) — rebuild when configuration changes.
- **`west flash` / monitor** — Depends on USB and board drivers. [`app.overlay`](../app.overlay) routes the console to **USB Serial/JTAG** (on-chip CDC); open that COM port for `printk` / log. [`prj.conf`](../prj.conf) enables **minimal log** and serial console support; disable for WS2812-only builds. Flashing uses esptool.

### Serial port (Windows)

If the default port is wrong:

```powershell
$env:ESPPORT = "COM6"
west flash
```

Or use the board-specific `west` options documented for your hardware.

## 5. Logging and UART

[prj.conf](../prj.conf) enables **`CONFIG_LOG_MODE_MINIMAL`**, **console**, and **`CONFIG_SERIAL`** while WiFi provisioning and gestures are under development. The **USB CDC** port from the overlay carries that console. For a production build without serial, set `CONFIG_LOG=n`, `CONFIG_CONSOLE=n`, `CONFIG_SERIAL=n`, `CONFIG_UART_CONSOLE=n` and rely on **WS2812** (see Zephyr logging docs if you re-enable only RTT or another backend).

## Troubleshooting

See **[journal.md](journal.md)**—our lab notebook for problems, causes, and fixes (workspace, build, devicetree overlays, Windows `esptool.py` / `PATHEXT`, serial port, UART vs bring-up `prj.conf`, SDK paths, and whatever we discover next).

For protocol and WiFi/BLE behavior while debugging, see [product_spec.md](product_spec.md) and [`../modules/esp-provisioning/references/journal.md`](../modules/esp-provisioning/references/journal.md).
