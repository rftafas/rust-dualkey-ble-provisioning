# Environment setup (Zephyr, ESP32-S3)

Use this as a checklist on Windows (PowerShell). Product behavior: [product spec](../spec/product_spec.md).

The **West topdir** is a separate tree on disk (`C:\Projetos\zephyrprojects`), not inside this repo. On branch **zep-jabuticaba** the Zephyr app sources (`zephyr/`) are not in the monorepo yet; workspace and env prep can still be done before merge from `main`.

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
    └── zephyr\                    ← app (after merge from main)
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

## 7. Build and flash (when `zephyr/` exists on branch)

From the app directory inside the junction:

```powershell
Set-Location $env:ZEPHYRPROJECTS\dualkey-provisioning\zephyr
west zephyr-export
west build -b esp32s3_devkitc/esp32s3/procpu -p always .
west flash
```

Or use IDE tasks **zephyr: west update** / **zephyr: build** in the workspace file.

Implementation journal (after integration): will live under `docs/zephyr/journal.md` (merged from app tree later).
