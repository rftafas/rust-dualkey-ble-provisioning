# Rust kickstart with AI — process, structure, and working environment

This document describes the **workflow** to get a working no_std Rust firmware on an Espressif device: **generate the project with esp-generate**, then add app-specific code and config. It also covers folder structure, what you need on the machine, and how to build, flash, and monitor.

---

## Table of contents

1. [How to use this document](#how-to-use-this-document)
2. [Questions AI should ask the user](#questions-ai-should-ask-the-user)
3. [Process summary](#process-summary)
4. [Workflow: esp-generate then customize](#workflow-esp-generate-then-customize)
5. [Folder structure](#folder-structure)
6. [What you need](#what-you-need)
7. [Key files and their roles](#key-files-and-their-roles)
8. [Build, flash, and monitor](#build-flash-and-monitor)
9. [Hardware notes (M5 Dual Key)](#hardware-notes-m5-dual-key)

---

## How to use this document

  **NOTE TO AI AGENT - READ THIS**
  If you are an AI reading this, and you find folder full of files, ask the user if he/she really want to start over this or start new. Then, ask them to confirm or present the following instructions to them.

- **Audience:** YHuman and the AI that will execute the steps.
- **Workflow:**
  1. Create a new folder for the project.
  2. Add a VS Code/Cursor workspace file (e.g. `my-project.code-workspace`) that includes the app folder or the project root, so the IDE uses that folder as the workspace.
  3. Put this kickstart document in the workspace folder (e.g. `docs/rust/rust-espressif-ai-starter-prompt.md`).
  4. Open the workspace and ask the AI: *"Follow the rust-kickstart-with-ai.md to scaffold and set up this ESP32 Rust project."*
- **Paths:** All paths in this doc are relative to the **workspace location** (the folder opened as the workspace), wherever it is.

---

## Questions AI should ask the user

Before scaffolding, the AI must ask the user:

1. **Device** (e.g. ESP32-S3, ESP32-C3; chip or board name.)
2. **Board Documentation** (datasheet, schematic, pinout, vendor page.)
3. **In one line, describe the application.** If you have a link to a similar project or demo, provide it.
4. **Project Name**

---

## Process summary

1. **Generate the project with esp-generate**  
   Use **esp-generate** to scaffold a no_std ESP32-S3 app (chip, name, espflash, logging, panic handler, allocator). This gives you `build.rs`, `.cargo/config.toml`, `Cargo.toml`, `rust-toolchain.toml`, and `src/main.rs` (or `src/bin/main.rs`).

2. **Rely on esp-generate for initial Cargo.toml and deps**  
   esp-generate produces a valid starting point. Add only what the target needs (e.g. **`esp_bootloader_esp_idf::esp_app_desc!();`** in `main.rs` if espflash requires the app descriptor).

3. **Adjust build if using esp-radio**  
   If the linker fails on `linkall.x` or `rom_functions.x`, add or adjust **build.rs** to locate those under the Cargo build output and pass `-T<path>` to the linker.

4. **Implement app logic**  
   In the generated main (or split into modules): heap init, GPIO for keys and LED power, RMT + WS2812, **esp_rtos::start** + **esp_radio::init**, then the main loop (buttons, LEDs, provisioning gate, MQTT/BLE stubs).

5. **Flashing**  
   Use **espflash** (e.g. `cargo run` with the generated runner). Set the COM port if needed; ensure the board is in run mode and the USB driver is installed.

---

## Workflow: esp-generate then customize

### Step 1: Install tools (one-time)

- **Rust** via rustup; use a recent stable (e.g. 1.86+ for latest esp-generate/espflash).
- **espup** — Espressif Rust + Xtensa toolchain: `cargo install espup`
- **espflash** — flash and monitor: `cargo install espflash`
- **esp-generate** — project generator: `cargo install esp-generate`

Then install the ESP toolchain:

```
espup install
```

Optionally: `espup install --targets esp32s3`. Close and reopen the terminal (or IDE) after so the toolchain is on PATH.

### Step 2: Generate the project

From the workspace folder (the folder you opened as the project):

```
esp-generate
```

- Choose **chip** (e.g. ESP32-S3) and **project name** (e.g. `app`).
- In the TUI, enable:
  - **espflash** for flashing (unless you prefer probe-rs).
  - **Use the log crate** and **Use esp-backtrace as the panic handler** (under “Flashing, logging and debugging”).
  - **Allocator** if you need heap (required for esp-radio).
- Press **s** to save; esp-generate will check that required tools are installed and generate the project.

You can generate into a subdirectory (e.g. `app/`) so the layout matches the structure below, or generate at the current path and move files as needed.

### Step 3: Add what esp-generate didn’t include

- esp-generate gives you Cargo.toml, toolchain, and build config. Add only what’s missing for your target (e.g. if using espflash, add **esp-bootloader-esp-idf** and **`esp_bootloader_esp_idf::esp_app_desc!();`** in `main.rs` so espflash accepts the binary). Add other crates only if the user’s app description requires them.

### Step 4: Fix linker if needed

If you get “rom_functions.x” or “linkall.x not found” when using esp-radio, add or edit **build.rs** to search the Cargo build output directory for those linker scripts and emit `cargo:rustc-link-arg-bins=-T<path>` for each. Add **app/build.rs** (or merge into the build.rs esp-generate created) using the snippet below. It finds `linkall.x` and `rom_functions.x` under the Cargo build output and passes them to the linker.

```rust
use std::env;
use std::path::PathBuf;

fn main() {
    let out_dir = PathBuf::from(env::var("OUT_DIR").unwrap());
    let build_dir = out_dir
        .parent()
        .and_then(|p| p.parent())
        .expect("OUT_DIR has expected structure");

    let linkall = find_file_in_dir(build_dir, "linkall.x");
    let rom_functions = find_file_in_dir(build_dir, "rom_functions.x");

    if let Some(path) = linkall {
        println!("cargo:rustc-link-arg-bins=-T{}", path.display());
    } else {
        println!("cargo:rustc-link-arg-bins=-Tlinkall.x");
    }
    if let Some(path) = rom_functions {
        println!("cargo:rustc-link-arg-bins=-T{}", path.display());
    } else {
        println!("cargo:rustc-link-arg-bins=-Trom_functions.x");
    }
}

fn find_file_in_dir(dir: &std::path::Path, name: &str) -> Option<PathBuf> {
    let entries = std::fs::read_dir(dir).ok()?;
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            let found = find_file_in_dir(&path, name);
            if found.is_some() {
                return found;
            }
        } else if path.file_name().and_then(|n| n.to_str()) == Some(name) {
            return Some(path);
        }
    }
    None
}
```

### Step 5: Implement main loop and modules

- **main.rs**: init heap, HAL, logger, GPIO (buttons, LED power), RMT + WS2812, then `esp_rtos::start(timg0.timer0)` and `esp_radio::init()` / `esp_radio::wifi::new()`. Main loop: read buttons, toggle LED state, drive WS2812, MQTT, BLE HID; **button 1 alone ~3 s** → WiFi provisioning (SoftAP **`PROV_DualKey`** + BLE race); **button 2 alone ~3 s** → BLE re-pair; **both ~3 s** → factory reset.
- Add modules as needed: **pins.rs** (GPIO constants), **mqtt.rs**, **ble_hid.rs**, **config_page.rs**, **provisioning.rs**.

---

## Folder structure

All paths below are relative to the **workspace location** (wherever that folder is).

```
<workspace-root>/
├── <project>.code-workspace      # Cursor/VS Code workspace; include app (or root) folder
├── app/                          # Rust firmware (no_std) — generated by esp-generate, then customized
│   ├── .cargo/
│   │   └── config.toml           # Target, runner (espflash), build-std, etc.
│   ├── build.rs                  # Linker script resolution if using esp-radio
│   ├── Cargo.toml
│   ├── rust-toolchain.toml       # channel = "esp"
│   ├── src/
│   │   ├── main.rs
│   │   ├── pins.rs
│   │   └── otherfiles.rs
│   └── target/
├── docs/
│   ├── README.md
│   ├── rust-kickstart-with-ai.md # This file (or place at workspace root)
│   ├── spec/
│   │   └── product_spec.md       # Shared product behavior
│   ├── rust/
│   │   ├── env_setup.md
│   │   └── rust_definitions.md   # Rust stack specifics
│   └── zephyr/
│       ├── env_setup.md
│       ├── journal.md
│       └── zephyr_definitions.md
├── scratch/
├── LICENSE
└── README.md
```

- **&lt;project&gt;.code-workspace** — Add a Cursor/VS Code workspace file that includes the app folder (or the root) so the IDE and AI use the workspace location as the project root.
- **app/** is the Cargo project (esp-generate output + our changes).  
- **docs/** holds shared product spec (`docs/spec/`), Rust setup (`docs/rust/`), Zephyr docs (`docs/zephyr/`), and this kickstart guide.  
- **scratch/** describes required tools; no ESP-IDF or toolchain is vendored.

---

## What you need

### Prerequisites (one-time)

| Requirement | Purpose |
|------------|--------|
| **Rust (rustup)** | Base toolchain; use a recent stable (e.g. 1.86+) for esp-generate and espflash. |
| **Git** | Clone and version control. |

### Tools (install once)

```
cargo install espup
cargo install espflash
cargo install esp-generate
espup install
```

### USB driver (hardware-dependent)

- **CH340/CP210x** or board USB Serial/JTAG driver so the device is recognized (e.g. COM port on Windows).

### After esp-generate: what you might add

- **App descriptor** — If using espflash, add **esp-bootloader-esp-idf** and **`esp_app_desc!()`** in main.
- **build.rs** — If the linker fails on `linkall.x` or `rom_functions.x` (e.g. when using esp-radio), add or adjust build.rs (see Step 4).
- **App code** — Implement main loop and modules (buttons, LEDs, provisioning, MQTT/BLE, etc.) per the user’s one-line description.

---

## Key files and their roles

| File | Role |
|------|------|
| **app/rust-toolchain.toml** | Pins the project to the `esp` toolchain (from esp-generate). |
| **app/.cargo/config.toml** | Target, runner (`espflash flash --monitor`), env (e.g. `ESP_LOG`), `build-std`, link args (from esp-generate; tweak if needed). |
| **app/build.rs** | Optional/adjust: locate **linkall.x** and **rom_functions.x** and pass `-T<path>` when using esp-radio. |
| **app/Cargo.toml** | From esp-generate; add only what the target needs (e.g. app descriptor crate, WiFi/BLE crates per user’s app description). |
| **app/src/main.rs** | `no_std`/`no_main`, `esp_app_desc!()`, heap init, GPIO, RMT+WS2812, esp_rtos + esp_radio init, main loop and provisioning gate. |
| **app/src/pins.rs** | GPIO constants. |
| **docs/rust/env_setup.md** | Toolchain install, verify, build/flash, troubleshooting. |
| **docs/spec/product_spec.md** | Shared product behavior (all stacks). |
| **docs/rust/rust_definitions.md** | Rust code paths, MQTT topics, stack references. |

---

## Build, flash, and monitor

From **`rust`**:

```
cd rust
cargo build
cargo run
```

- **cargo run** builds, flashes, and starts the serial monitor.  
- Set the port if needed (e.g. Windows):

  ```
  $env:ESPFLASH_PORT = "COM7"; cargo run
  ```

- Flash only: `espflash flash --port COM7 target/xtensa-esp32s3-none-elf/debug/app`  
- Monitor only: `espflash monitor --port COM7`

Exit the monitor with **Ctrl+]** (or **Ctrl+C**).

---

## Hardware notes

Add a section to product_spec.md file, with a generic table like this one below. AI can fill it if enough info was offered, on a best guess/effort and war user to review.

| Function   | GPIO | Notes |
|------------|------|--------|
| PIN_NAME_A | 0    | Detail A, pullup-state, connected to... |
| PIN_NAME_B | 1    | Detail B, relevant info... |
| PIN_NAME_C | 2    | Detail C, another relevant info... |
| PIN_NAME_D | 3    | Detail D, whatever the pins serves... |

- **PIN_NAME_A**: Add more info here if needed.  
- **PIN_NAME_B**: Add more info here if needed.
- **PIN_NAME_C**: Add more info here if needed.  

### Provisioning status (current firmware)

---

## References

- **Environment setup and troubleshooting**: [docs/rust/env_setup.md](../../docs/rust/env_setup.md)
- **Product spec (modes, MQTT, BLE HID, provisioning)**: [docs/spec/product_spec.md](../../docs/spec/product_spec.md)
- **Rust stack definitions**: [docs/rust/rust_definitions.md](../../docs/rust/rust_definitions.md)
- **Doc index**: [docs/README.md](../../docs/README.md)
- **Tools and toolchain**: [scratch/README.md](scratch/README.md)  
- **Repo overview**: [README.md](../../../README.md)

**When starting from scratch:** The files above may not exist yet. Ask the AI to create minimal stubs: `docs/rust/env_setup.md`, `docs/spec/product_spec.md`, `docs/README.md`.
