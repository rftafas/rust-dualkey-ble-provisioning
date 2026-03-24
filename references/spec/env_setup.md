# Environment setup (Rust ESP32-S3 no_std)

Use this as a checklist. Run from PowerShell.

## 0. Recommended: upgrade Rust first

Many ESP tools (espup latest, espflash 4.x, esp-generate) need **Rust 1.85–1.86+**. If you see version errors when installing, run:

```powershell
rustup update
```

If you must stay on an older Rust (e.g. 1.75), use the version-locked installs in section 2; some tools may still fail due to transitive dependencies (e.g. `edition2024`). In that case, upgrading Rust is the most reliable fix.

## 1. Prerequisites

- **Rust** (rustup): [rustup.rs](https://rustup.rs).  
  For the latest tools (espup, espflash, esp-generate) use **Rust 1.86+** (`rustup update`).  
  On older Rust you can try `cargo install espup --version 0.14.0 --locked` and `espflash` may require a newer Rust due to dependencies.
- **Python 3** (for some tooling): [python.org](https://www.python.org/downloads/).
- **Git**: [git-scm.com](https://git-scm.com/).

## 2. Install tools (run once)

```powershell
# Espressif Rust installer (installs the `esp` toolchain and Xtensa GCC).
# If "requires rustc 1.85 or newer": run rustup update, or use:
cargo install espup --version 0.14.0 --locked

# Flashing and serial monitor.
# If install fails (e.g. edition2024 / time crate), run rustup update then:
cargo install espflash

# Optional: linker proxy used by some esp-rs projects
cargo install ldproxy
```

## 3. Install the ESP toolchain (run once)

This downloads the Rust `esp` toolchain and supporting targets (Xtensa for ESP32-S3, and optionally RISC-V for other chips). It can take several minutes.

```powershell
espup install
```

Optionally, to install only the ESP32-S3 target (e.g. if you want a quicker install or hit RISC-V install issues): **`espup install --targets esp32s3`**.

**This project** (esp-hal 0.21) works with an esp toolchain based on **Rust 1.82–1.87**. If you see build errors in `xtensa-lx-rt` about `#[naked]` or `asm!` in naked functions, the esp toolchain is likely Rust 1.88+; install an older version: **`espup install -v 1.85`** (or `-v 1.86`). Restart the terminal and build again.

On Windows, espup may add environment variables to your user environment. **Close and reopen your terminal** (or Cursor) after `espup install` so that `espup`-set variables (e.g. `IDF_TOOLS_PATH`, Rust `esp` toolchain) are visible.

## 4. Verify

```powershell
# Should show an "esp" or similar toolchain when run from a project with rust-toolchain.toml
rustc --version

# Should list your board if the ESP32 is connected
espflash board-info COM6
```

## 5. Build and flash this project

From the repo root:

```powershell
cd app
cargo build
cargo run
```

- **`cargo run`** builds, flashes the firmware to the connected ESP32-S3, and opens the serial monitor. Ensure **espflash** is installed (`cargo install espflash`); the first install can take several minutes.
- If **espflash** is not found after installing, open a **new** terminal (so `%USERPROFILE%\.cargo\bin` is on PATH) or run: `$env:Path = "$env:USERPROFILE\.cargo\bin;$env:Path"` then `cargo run`.
- To use a specific port: `$env:ESPFLASH_PORT="COM6"; cargo run` or:  
  `espflash flash --monitor --port COM6 target/xtensa-esp32s3-none-elf/debug/app`

### Serial log level (`ESP_LOG`)

Firmware uses **`log`** with **esp-println**’s filter variable **`ESP_LOG`** (not `RUST_LOG`). This repo sets **`ESP_LOG=info`** in `app/.cargo/config.toml`; override in the shell when needed:

```powershell
$env:ESP_LOG = "debug"   # or "trace" for noisier BLE GATT detail
```

- **`info`**: `[bt_pair]` milestones — stack ready, ADV lengths, each **advertising round**, **link up**, pairing/bond/disconnect.
- **`debug`**: adds GATT **Read/Write** lines (handle, length, write prefix) so you can tell whether the host is hitting the Battery characteristic after connect.
- **`trace`**: includes `[bt_pair] GATT … Other` and other trace lines.

Use a prefix if you want only the app crate: e.g. `ESP_LOG="app=debug"`.

## Troubleshooting

- **"espup not found"** – Ensure `%USERPROFILE%\.cargo\bin` is in your PATH.
- **"toolchain 'esp' not found"** – Run `espup install` and restart the terminal.
- **Build fails with "linker not found"** – Run `espup install` and ensure you reopened the shell after it finished.
- **"package X cannot be built because it requires rustc 1.82 or newer"** (e.g. `indexmap`) – Your **esp** toolchain is older than the dependencies expect. Run `rustup update`, then run **`espup install`** again so espup installs an esp toolchain based on a newer Rust (1.82+). Restart the terminal and build again from `app/`.
- **"Failed to Install RISC-V targets for 'nightly' toolchain"** – A bug in older espup versions passed RISC-V targets incorrectly to rustup. **Upgrade espup** and retry: **`cargo install espup`**, then **`espup install`** again. If it still fails, install only ESP32-S3 for this project: **`espup install --targets esp32s3`**. Restart the terminal and build from `app/`.
- **Build fails in `xtensa-lx-rt`** with **"unsafe attribute used without unsafe"** (`#[naked]`) or **"the `asm!` macro is not allowed in naked functions"** – The esp toolchain is **Rust 1.88+**, which changed naked-function rules. This project uses esp-hal 0.21 and xtensa-lx-rt 0.17.2, which expect Rust 1.82–1.87. Install an older esp toolchain: **`espup install -v 1.85`** (or `-v 1.86`). Restart the terminal and run `cargo build` in `app/` again.
- **COM port access denied** – Try running the terminal (or Cursor) as Administrator, or check that no other program (e.g. Arduino IDE, PuTTY) is using the port.
- **Windows: `O dispositivo não reconhece o comando` / `os error 22`** (`ERROR_BAD_COMMAND` on the serial device) – This is reported by **the PC’s USB–UART stack or `espflash`**, not as a Rust `Result` from your firmware. It can coincide with **Wi‑Fi/BT RF** or **USB power** glitches, but if **BLE provisioning Wi‑Fi scan works** while **post‑boot STA + DHCP** misbehaves, compare those code paths in `main.rs` / `mqtt_config_http.rs` (provisioning uses a short STA scan then `stop()`; boot uses `connect` + L3). Mitigations that sometimes help: **flash** with `espflash flash` then **`espflash monitor`** separately, another USB port/hub, or adequate supply current. Mid-line log truncation + this error means the **serial session** dropped, not necessarily “wrong password.”

---

## Using esp-generate (canonical base)

To **properly use** [esp-generate](https://github.com/esp-rs/esp-generate) and keep the app aligned with the ecosystem:

1. **Install** (if needed): `cargo install esp-generate --locked`
2. **Generate** a fresh scaffold (e.g. into a temp dir to compare, or to replace `app/` after backing it up):
   - **TUI:** run `esp-generate`, choose chip **ESP32-S3**, project name **app**, then enable: **alloc**, **wifi**, **ble-trouble**, **embassy**, **log**, **esp-backtrace**, **espflash** (flashing).
   - **CLI:**  
     `esp-generate --chip esp32s3 -o alloc -o wifi -o ble-trouble -o embassy -o log -o esp-backtrace -o espflash app`
3. **After generation:** copy over our app-specific code (e.g. `src/` modules: `esp_prov`, `provisioning`, `mqtt`, `pins`, `wifi_storage`, etc.), merge custom `build.rs` logic (linker script resolution for `linkall.x` / `rom_functions.x`), and keep `Cargo.toml` deps in sync (esp-radio, esp-rtos, esp-bootloader-esp-idf, etc.).

This way the **layout, toolchain, and build config** come from esp-generate; we add firmware logic and linker script handling on top. Provisioning is **BLE-only**; see [PROVISIONING_IMPL.md](PROVISIONING_IMPL.md).

---

## Upgrading to esp-hal 1.x (done)

This project has been upgraded to **esp-hal 1.0**, **esp-radio**, and **Rust 1.88+** (see `app/rust-toolchain.toml`). We use **esp-radio** for WiFi and BLE; esp-wifi is being deprecated in the ecosystem, so we focus on esp-radio.
