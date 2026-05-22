# Environment setup (Zephyr, ESP32-S3)

Use this as a checklist on Windows (PowerShell). Product behavior: [product spec](../spec/product_spec.md).

The **West topdir** is a separate tree on disk (`C:\Projetos\zephyrprojects`), not inside this repo. The Zephyr app lives in [`zephyr/`](../../zephyr/) in this monorepo; link it under the West topdir via junction or clone for builds.

---

## 1. Windows user environment variables

Set **User**-level variables (restart Cursor/terminals after changing):

| Variable | Value |
|----------|--------|
| **`ZEPHYRPROJECTS`** | `C:\Projetos\zephyrprojects` |
| **`ZEPHYR_BASE`** | `C:\Projetos\zephyrprojects\zephyr` |
| **`ZEPHYR_SDK_INSTALL_DIR`** | `C:\Projetos\zephyrprojects\zephyr-sdk-0.17.0` |

PowerShell (run once, persists for your user):

```powershell
[Environment]::SetEnvironmentVariable('ZEPHYRPROJECTS', 'C:\Projetos\zephyrprojects', 'User')
[Environment]::SetEnvironmentVariable('ZEPHYR_BASE', 'C:\Projetos\zephyrprojects\zephyr', 'User')
[Environment]::SetEnvironmentVariable('ZEPHYR_SDK_INSTALL_DIR', 'C:\Projetos\zephyrprojects\zephyr-sdk-0.17.0', 'User')
```

Notes:

- **`WEST_TOPDIR`** is not a standard env var — West finds the topdir via `.west/` when you run commands from inside the workspace.
- IDE **tasks** in [`dualkey-provisioning.code-workspace`](../../dualkey-provisioning.code-workspace) use `${env:ZEPHYRPROJECTS}`; they fail until the variable is set and the shell restarted.
- **Workspace folder paths** cannot use `${env:…}` in `.code-workspace` files — the second root uses the relative path `../zephyrprojects`.

---

## 2. Target West layout (classic)

```
C:\Projetos\zephyrprojects\          ← ZEPHYRPROJECTS (contains .west/)
├── .west\config                   ← manifest.path = zephyr
├── zephyr\                        ← ZEPHYR_BASE; west.yml lives here
├── modules\
├── zephyr-sdk-0.17.0\             ← ZEPHYR_SDK_INSTALL_DIR
└── dualkey-provisioning\          ← junction or clone (sibling of zephyr/)
    └── zephyr\                    ← app (monorepo zephyr/ via junction)
```

Open the repo via [`dualkey-provisioning.code-workspace`](../../dualkey-provisioning.code-workspace) for both **DualKey** (monorepo) and **Zephyr workspace** roots.

---

## 3. Migrate from esp-provisioning manifest (one-time)

If `.west/config` still points at `esp-provisioning` + `samples/esp_provisioning_shell/west.yml`, switch to the classic layout.

**Backup first:**

```powershell
Copy-Item -Recurse C:\Projetos\zephyrprojects C:\Projetos\zephyrprojects-backup-$(Get-Date -Format yyyyMMdd)
```

Edit `C:\Projetos\zephyrprojects\.west\config`:

```ini
[manifest]
path = zephyr

[zephyr]
base = zephyr
```

Remove any `file = …/west.yml` line and `path = esp-provisioning`.

Then:

```powershell
Set-Location $env:ZEPHYRPROJECTS
west update
west zephyr-export
```

Pin Zephyr if needed (match app docs on `main`, e.g. **v4.2.0**):

```powershell
git -C zephyr checkout v4.2.0
west update
```

---

## 4. Monorepo inside the workspace (junction)

Keep a single working copy under `C:\Projetos\dualkey-provisioning` and expose it inside the West tree:

```powershell
cmd /c mklink /J C:\Projetos\zephyrprojects\dualkey-provisioning C:\Projetos\dualkey-provisioning
```

Skip if the junction already exists. Remove with `rmdir C:\Projetos\zephyrprojects\dualkey-provisioning` (junction only, not the target).

---

## 5. Prerequisites

Per [Zephyr Getting Started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html):

- **west** — `pip install west`
- **Zephyr SDK** — under `ZEPHYR_SDK_INSTALL_DIR` (already on disk in this layout)
- **CMake**, **Ninja**, **Python 3**, **Git**, **dtc** (Windows host tools)

---

## 6. Verify

New terminal after setting env vars:

```powershell
Set-Location $env:ZEPHYRPROJECTS
west topdir
$env:ZEPHYR_BASE
$env:ZEPHYR_SDK_INSTALL_DIR
west list zephyr | Select-Object -First 3
```

Expect `west topdir` → `C:/Projetos/zephyrprojects` and `west list` driven by `zephyr/west.yml` (not the old esp-provisioning shell manifest).

---

## 7. Build and flash

From the West topdir, pass the monorepo app path (no junction required):

```powershell
Set-Location $env:ZEPHYRPROJECTS
west zephyr-export
west build -b esp32s3_devkitc/esp32s3/procpu -p always C:\Projetos\dualkey-provisioning\zephyr
west flash -d C:\Projetos\zephyrprojects\build
```

Build output lands under **`C:\Projetos\zephyrprojects\build`** (West topdir), not inside the monorepo app tree, when you invoke `west build` from `ZEPHYRPROJECTS` with an absolute app path.

Or use IDE task **zephyr: build** in [`dualkey-provisioning.code-workspace`](../../dualkey-provisioning.code-workspace) (runs from `ZEPHYRPROJECTS` with `${workspaceFolder:DualKey}/zephyr`).

**Optional junction** — if you prefer `west build .` from inside the West tree:

```powershell
cmd /c mklink /J C:\Projetos\zephyrprojects\dualkey-provisioning C:\Projetos\dualkey-provisioning
Set-Location $env:ZEPHYRPROJECTS\dualkey-provisioning\zephyr
west build -b esp32s3_devkitc/esp32s3/procpu -p always .
```

Implementation journal: [journal.md](journal.md).

---

## 8. Board target and devicetree (ESP32-S3)

Until a dedicated **M5 Dual Key** board exists in upstream Zephyr, this app uses [`zephyr/app.overlay`](../../zephyr/app.overlay) (pinned in [`zephyr/CMakeLists.txt`](../../zephyr/CMakeLists.txt) via `DTC_OVERLAY_FILE`) on a generic ESP32-S3 dev kit:

| Zephyr board (PROCPU) | Notes |
|----------------------|--------|
| `esp32s3_devkitc/esp32s3/procpu` | ESP32-S3-DevKitC; default `BOARD` in CMakeLists; overlay pin map |

The overlay maps the **two keys** (GPIO0, GPIO17) and **WS2812** (`worldsemi,ws2812-spi` on SPI2, MOSI GPIO21; GPIO40 power enable via `gpio-hog`) from [product spec](../spec/product_spec.md). UART is not used for app I/O; GPIO17 is key 2, not UART1. Kconfig is consolidated in [`zephyr/prj.conf`](../../zephyr/prj.conf); see [journal.md](journal.md) if overlays seem ignored.

See [Zephyr boards — Espressif](https://docs.zephyrproject.org/latest/boards/index.html#vendor-espressif) for flashing and **procpu** qualifiers.

**Zephyr OS patch hygiene:** follow [Contributing](https://docs.zephyrproject.org/latest/contribute/index.html), run `scripts/checkpatch.pl` on patches before submitting. Do not edit the **Zephyr OS tree** (`ZEPHYR_BASE`) unless you explicitly allow it (see `.cursor/rules/no-zephyr-tree-edits-without-permission.mdc`). Application-only changes stay under monorepo `zephyr/`.

---

## 9. Logging and serial console

[`zephyr/prj.conf`](../../zephyr/prj.conf) enables **`CONFIG_LOG_MODE_MINIMAL`**, **console**, and **`CONFIG_SERIAL`** while WiFi provisioning and gestures are under development. The **USB CDC** port from the overlay carries that console. For a production build without serial, set `CONFIG_LOG=n`, `CONFIG_CONSOLE=n`, `CONFIG_SERIAL=n`, `CONFIG_UART_CONSOLE=n` and rely on **WS2812** status.

If the default flash port is wrong on Windows:

```powershell
$env:ESPPORT = "COM6"
west flash
```

---

## 10. Troubleshooting

See **[journal.md](journal.md)** — lab notebook for workspace, build, devicetree overlays, Windows `esptool.py` / `PATHEXT`, serial port, SDK paths, and integration fixes.

For protocol and WiFi/BLE behavior while debugging, see [product spec](../spec/product_spec.md), [zephyr_definitions.md](zephyr_definitions.md), and [`zephyr/modules/esp-provisioning/references/journal.md`](../../zephyr/modules/esp-provisioning/references/journal.md).
