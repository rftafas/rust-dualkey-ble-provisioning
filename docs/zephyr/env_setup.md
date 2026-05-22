# Environment setup (Zephyr, ESP32-S3)

Windows checklist (PowerShell). Product behavior: [product spec](../spec/product_spec.md).

This app is a **freestanding Zephyr application** ([Application Development](https://docs.zephyrproject.org/latest/develop/application/index.html)): source lives in [`zephyr/`](../../zephyr/) in this monorepo, while the **West workspace** (`.west/`, OS `zephyr/`, modules, SDK) lives separately at `C:\Projetos\zephyrprojects`. You do **not** need a junction into `zephyrprojects` or edits inside that tree to build.

Official references: [West basics](https://docs.zephyrproject.org/latest/develop/west/basics.html), [West troubleshooting](https://docs.zephyrproject.org/latest/develop/west/troubleshooting.html), [Environment variables](https://docs.zephyrproject.org/latest/develop/env_vars.html).

---

## 1. Layout

```
C:\Projetos\zephyrprojects\          ← West topdir (.west/ here)
├── .west\config
├── zephyr\                          ← ZEPHYR_BASE (Zephyr OS source)
├── modules\
└── zephyr-sdk-0.17.0\               ← ZEPHYR_SDK_INSTALL_DIR

C:\Projetos\dualkey-provisioning\
└── zephyr\                          ← this repo’s app (CMakeLists.txt, prj.conf, src/)
    └── build\                       ← default west build output (local to the app)
```

Open [`dualkey-provisioning.code-workspace`](../../dualkey-provisioning.code-workspace) for both the monorepo and the `zephyrprojects` folder.

---

## 2. One-time workspace setup

If `C:\Projetos\zephyrprojects` already exists with `.west/` and `zephyr/`, skip to [§3](#3-environment-variables).

Otherwise follow [Getting Started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html):

```powershell
pip install west
west init C:\Projetos\zephyrprojects
Set-Location C:\Projetos\zephyrprojects
west update
west zephyr-export
west packages pip --install
Set-Location zephyr
west sdk install
```

Pin Zephyr if needed (match app docs, e.g. **v4.2.0**):

```powershell
Set-Location C:\Projetos\zephyrprojects
git -C zephyr checkout v4.2.0
west update
west zephyr-export
```

**Legacy manifest:** if `.west/config` still points at `esp-provisioning`, set `manifest.path = zephyr`, remove any `file = …/west.yml` under `esp-provisioning`, then `west update` and `west zephyr-export`. Back up the tree first.

---

## 3. Environment variables

Set **User**-level variables (required for freestanding builds from PowerShell):

| Variable | Value | Required |
|----------|--------|----------|
| **`ZEPHYR_BASE`** | `C:\Projetos\zephyrprojects\zephyr` | Yes — West finds the workspace from this when cwd is outside `.west/` |
| **`ZEPHYR_SDK_INSTALL_DIR`** | `C:\Projetos\zephyrprojects\zephyr-sdk-0.17.0` | Yes — toolchain location |

PowerShell (persist for your user):

```powershell
[Environment]::SetEnvironmentVariable('ZEPHYR_BASE', 'C:\Projetos\zephyrprojects\zephyr', 'User')
[Environment]::SetEnvironmentVariable('ZEPHYR_SDK_INSTALL_DIR', 'C:\Projetos\zephyrprojects\zephyr-sdk-0.17.0', 'User')
```

**After saving User vars:** open a **new** terminal (or restart Cursor). `SetEnvironmentVariable` does not update an already-open shell.

**This session only** (if you do not want to restart yet):

```powershell
$env:ZEPHYR_BASE = 'C:\Projetos\zephyrprojects\zephyr'
$env:ZEPHYR_SDK_INSTALL_DIR = 'C:\Projetos\zephyrprojects\zephyr-sdk-0.17.0'
```

Or reload from User storage:

```powershell
$env:ZEPHYR_BASE = [Environment]::GetEnvironmentVariable('ZEPHYR_BASE', 'User')
$env:ZEPHYR_SDK_INSTALL_DIR = [Environment]::GetEnvironmentVariable('ZEPHYR_SDK_INSTALL_DIR', 'User')
```

### PowerShell vs `zephyr-env.cmd`

[`zephyr-env.cmd`](https://docs.zephyrproject.org/latest/develop/env_vars.html) is for **cmd.exe**. Running it from PowerShell starts a child `cmd` process; **`$env:ZEPHYR_BASE` stays empty** in PowerShell afterward. Use the `$env:` assignments above, or run builds from **Command Prompt** after `zephyr-env.cmd`.

`ZEPHYR_BASE` must point at the **Zephyr OS repo** (`…\zephyrprojects\zephyr`), not this monorepo’s app folder (`…\dualkey-provisioning\zephyr`).

---

## 4. Prerequisites

Per [Getting Started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html):

- **west** — `pip install west`
- **Zephyr SDK** — under `ZEPHYR_SDK_INSTALL_DIR`
- **CMake**, **Ninja**, **Python 3**, **Git**, **dtc** (Windows host tools)

---

## 5. Verify

From the **app** directory (with a new terminal after setting User vars):

```powershell
Set-Location C:\Projetos\dualkey-provisioning\zephyr
$env:ZEPHYR_BASE
$env:ZEPHYR_SDK_INSTALL_DIR
west topdir
west help
```

Expect:

| Check | Expected |
|-------|----------|
| `$env:ZEPHYR_BASE` | `C:\Projetos\zephyrprojects\zephyr` |
| `west topdir` | `C:/Projetos/zephyrprojects` |
| `west help` | Extension commands include **`build`**, **`flash`** |

If `west help` does not list `build`, see [§10](#10-troubleshooting).

Workspace maintenance (from the West topdir):

```powershell
Set-Location C:\Projetos\zephyrprojects
west update
west list zephyr | Select-Object -First 3
```

---

## 6. Build and flash

Primary workflow — from the monorepo app directory:

```powershell
Set-Location C:\Projetos\dualkey-provisioning\zephyr
west build -b esp32s3_devkitc/esp32s3/procpu -p always
west flash
```

Build output: **`C:\Projetos\dualkey-provisioning\zephyr\build`** (default when cwd is the app source dir).

IDE: task **zephyr: build** in [`dualkey-provisioning.code-workspace`](../../dualkey-provisioning.code-workspace) runs the same command from `${workspaceFolder:DualKey}/zephyr` (requires `ZEPHYR_BASE` in the environment).

Multiple out-of-tree apps can share one `zephyrprojects` workspace: set the same `ZEPHYR_BASE`, `cd` to each app, run `west build`; each app keeps its own `./build`.

---

## 7. Board target and devicetree (ESP32-S3)

Until a dedicated **M5 Dual Key** board exists in upstream Zephyr, this app uses [`zephyr/app.overlay`](../../zephyr/app.overlay) (pinned in [`zephyr/CMakeLists.txt`](../../zephyr/CMakeLists.txt) via `DTC_OVERLAY_FILE`) on a generic ESP32-S3 dev kit:

| Zephyr board (PROCPU) | Notes |
|----------------------|--------|
| `esp32s3_devkitc/esp32s3/procpu` | ESP32-S3-DevKitC; default `BOARD` in CMakeLists; overlay pin map |

The overlay maps the **two keys** (GPIO0, GPIO17) and **WS2812** (`worldsemi,ws2812-spi` on SPI2, MOSI GPIO21; GPIO40 power enable via `gpio-hog`) from [product spec](../spec/product_spec.md). UART is not used for app I/O; GPIO17 is key 2, not UART1. Kconfig is consolidated in [`zephyr/prj.conf`](../../zephyr/prj.conf); see [journal.md](journal.md) if overlays seem ignored.

See [Zephyr boards — Espressif](https://docs.zephyrproject.org/latest/boards/index.html#vendor-espressif) for flashing and **procpu** qualifiers.

**Zephyr OS patch hygiene:** follow [Contributing](https://docs.zephyrproject.org/latest/contribute/index.html), run `scripts/checkpatch.pl` on patches before submitting. Do not edit the **Zephyr OS tree** (`ZEPHYR_BASE`) unless you explicitly allow it (see `.cursor/rules/no-zephyr-tree-edits-without-permission.mdc`). Application-only changes stay under monorepo `zephyr/`.

---

## 8. Logging and serial console

[`zephyr/prj.conf`](../../zephyr/prj.conf) enables **`CONFIG_LOG_MODE_MINIMAL`**, **console**, and **`CONFIG_SERIAL`** while WiFi provisioning and gestures are under development. The **USB CDC** port from the overlay carries that console. For a production build without serial, set `CONFIG_LOG=n`, `CONFIG_CONSOLE=n`, `CONFIG_SERIAL=n`, `CONFIG_UART_CONSOLE=n` and rely on **WS2812** status.

If the default flash port is wrong on Windows:

```powershell
$env:ESPPORT = "COM6"
west flash
```

---

## 9. Troubleshooting

| Symptom | Cause | Fix |
|---------|--------|-----|
| `west: unknown command "build"` | Outside workspace and **`ZEPHYR_BASE` unset** | Set `$env:ZEPHYR_BASE` or User var; new terminal; `west topdir` must succeed |
| `$env:ZEPHYR_BASE` empty after `SetEnvironmentVariable` | User vars apply to **new** processes only | New terminal, or `$env:ZEPHYR_BASE = [Environment]::GetEnvironmentVariable('ZEPHYR_BASE', 'User')` |
| `$env:ZEPHYR_BASE` empty after `zephyr-env.cmd` in PowerShell | `.cmd` runs in child **cmd**, not PowerShell | Use `$env:ZEPHYR_BASE = '…'` in PowerShell, or use cmd.exe |
| `west -z … build` still “unknown command” | `-z` does not locate workspace at startup | Set **`ZEPHYR_BASE` environment variable** ([troubleshooting](https://docs.zephyrproject.org/latest/develop/west/troubleshooting.html)) |

See **[journal.md](journal.md)** for devicetree overlays, Windows `esptool.py` / `PATHEXT`, serial port, SDK paths, and integration fixes.

For protocol and WiFi/BLE behavior while debugging, see [product spec](../spec/product_spec.md), [zephyr_definitions.md](zephyr_definitions.md), and [`zephyr/modules/esp-provisioning/references/journal.md`](../../zephyr/modules/esp-provisioning/references/journal.md).
