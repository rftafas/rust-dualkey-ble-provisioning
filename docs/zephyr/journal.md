# Journal

Reproduction notebook for this Zephyr firmware: problems we hit, what caused them, and how we fixed them. It is written so someone can rebuild the project from the public sources, docs, patches, and logs without needing access to earlier unavailable implementations. Keep entries grounded in observable symptoms, local files, public platform behaviour, or protocol requirements.

## 2026-05-22 — zephyr-spec-audit

**Problem:** Spec-alignment build failed on Zephyr 4.4 API drift in new MQTT subscribe and BT identity code.

| Attempt | Result | Notes |
|---------|--------|-------|
| `mqtt_subscription_list.count` | FAILED | Zephyr 4.4 uses `list_count` |
| `bt_id_reset()` + `bt_id_create()` | FAILED | Use `bt_id_reset(BT_ID_DEFAULT, &addr, NULL)` |
| Rebuild after fixes | WORKED | `west build` exit 0 |

**Outcome:** Spec audit firmware changes compile; **hardware validation on DualKey not run yet** (manual test per product spec still required).

---

## Documentation map

| Topic | Where to read |
|-------|----------------|
| **DualKey product** (buttons, LEDs, HID, MQTT, coordinator, patches in this repo) | This file |
| **esp-provisioning module** API, Kconfig, protocol, integration | [`modules/esp-provisioning/references/component.md`](../../zephyr/modules/esp-provisioning/references/component.md) |
| **Module debugging** (SoftAP/BLE/sec1 pitfalls, build/workspace) | [`modules/esp-provisioning/references/journal.md`](../../zephyr/modules/esp-provisioning/references/journal.md) |
| **Product UX / modes** | [`../spec/product_spec.md`](../spec/product_spec.md) |
| **DualKey provisioning** (reboot policy, coordinator, buttons) | [`../spec/product_spec.md`](../spec/product_spec.md) — Operating modes / Provisioning |

### References cleanup — drop duplicate provisioning / APSTA docs (2026-05-19)

**Context:** **`references/provisioning.md`** and **`references/esp32_wifi_apsta.md`** duplicated the esp-provisioning module spec/journal and stale Zephyr patch instructions (DHCP option **114** is upstream).

**Direction:** Product behaviour stays in **`docs/spec/product_spec.md`**. Protocol, API, SoftAP sequence → **`modules/esp-provisioning/references/component.md`**. Transport debugging → module **`journal.md`**. This repo’s **`docs/zephyr/journal.md`** keeps DualKey-only integration archaeology.

### esp-provisioning sync — API + cancel policy (2026-05-19)

**Context:** Submodule **`modules/esp-provisioning`** updated to current **main** (public API cleanup).

**Change:** Removed from the module: **`esp_prov_bt_enable()`**, **`esp_prov_run_logged()`**, **`esp_prov_user_cancel_may_run()`**, **`CONFIG_ESP_PROV_USER_CANCEL_COOLDOWN_MS`**. Public API is **`esp_prov_run()`**, **`esp_prov_cancel()`**, **`esp_prov_cancel_isr()`** only.

**DualKey app:** **`main.c`** calls **`bt_enable()`** + **`settings_load()`** before HID (HID uses BLE before the first **`esp_prov_run()`**). Cancel debounce is **application-only**: **`CONFIG_BUTTONS_DEBOUNCE_MS`**, **`buttons_provisioning_active_set()`**, coordinator short-press → **`esp_prov_cancel()`**, IRQ → **`esp_prov_cancel_isr()`**. See module journal *Cancel API*.

**Product session:** Unchanged — [`src/dualkey_esp_prov_session.c`](../src/dualkey_esp_prov_session.c) wraps **`esp_prov_run()`**; session logs on module **`esp_prov_session`**.

### esp-provisioning Zephyr module (2026-05-15)

**Context:** In-tree `modules/esp-provisioning/src/` was removed; provisioning is the **[esp-provisioning-zephyr](https://github.com/rftafas/esp-provisioning-zephyr)** repo as a **git submodule** at `modules/esp-provisioning/` (see [`.gitmodules`](../.gitmodules), [modules/README.md](../modules/README.md)), registered via `ZEPHYR_EXTRA_MODULES` in [CMakeLists.txt](../CMakeLists.txt). After clone: **`git submodule update --init --recursive`**.

**Symptom / Fix:** `dualkey_esp_prov_session_run()` saves credentials and defers STA join in the app. Generic session logs live inside **`esp_prov_run()`** (`prov_controller.c`, **`esp_prov_session`**).

**Kconfig:** App [Kconfig](../Kconfig) has no duplicate Wi-Fi provisioning menu — use **`CONFIG_ESP_PROV_*`** / **`CONFIG_ESP_PROVISIONING`** from the module. **`CONFIG_ESP_PROV_LOG_LEVEL`** replaces **`CONFIG_DUALKEY_LOG_LEVEL_PROVISIONING`**.

**Includes:** **`#include "esp_prov.h"`** via `target_include_directories(..., modules/esp-provisioning/src)`.

### Provisioning transports: `ESP_PROV_USE_BLE` / `ESP_PROV_USE_SOFTAP` (2026-05-06)

**Historical:** Transport `#if` guards and **`BUILD_ASSERT`** live in the module (`modules/esp-provisioning/src/`). DualKey defaults both transports **`y`** in **`prj.conf`**. Build-size notes (BLE-only / SoftAP-only FLASH/DRAM) remain valid for this board.

**Current detail:** See module [component.md](../../zephyr/modules/esp-provisioning/references/component.md) (transports) and module [journal.md](../../zephyr/modules/esp-provisioning/references/journal.md). **Post-session policy** (reboot, credential save) stays in this app’s coordinator + **`dualkey_esp_prov_session_run()`**.

### Product-policy timings: Kconfig → `#define` (2026-05-06)

**Symptom / direction:** Five DualKey timing knobs were exposed as Kconfigs but never overridden in `prj.conf`; they encode fixed UX/product timing rather than deployment tuning.

**Change:** Removed **`CONFIG_DUALKEY_BT_PAIR_LED_MIN_MS`**, **`CONFIG_DUALKEY_LED_BLINK_MS`**, **`CONFIG_DUALKEY_WIFI_BOOT_DELAY_MS`**, **`CONFIG_DUALKEY_WIFI_BOOT_IPV4_TIMEOUT_MS`**, and **`CONFIG_DUALKEY_CONNECTIVITY_RETRY_INTERVAL_MS`** from [Kconfig](../Kconfig). Defaults moved to file-local **`#define`**s next to each reader:
- **`DUALKEY_BT_PAIR_LED_MIN_MS`** → [src/bt_hid/hog_conn.c](../src/bt_hid/hog_conn.c)
- **`DUALKEY_LED_BLINK_MS`** → [src/application/led_app.c](../src/application/led_app.c) (LED controller owns blink cadence; nothing outside `led_app` drives pixels)
- **`DUALKEY_WIFI_BOOT_DELAY_MS`** / **`DUALKEY_WIFI_BOOT_IPV4_TIMEOUT_MS`** → [src/application/app_coordinator.c](../src/application/app_coordinator.c)

The cross-file retry cadence (**3000 ms**) is **`#define DUALKEY_CONNECTIVITY_RETRY_INTERVAL_MS`** in [src/main.c](../src/main.c); **`main()`** passes it to **`app_coordinator_init(retry_interval_ms)`**, which stores **`s_retry_interval_ms`** and passes the same value into **`dualkey_hid_periodic_ensure_adv(retry_interval_ms)`** — no shared constants header and BLE HID does not import coordinator policy except via this parameter.

**Historical journal lines** that mention the old `CONFIG_DUALKEY_*` names are left unchanged (reproduction notes).

**Update (same day): MQTT client — Kconfig → `#define`.** Removed seven **`CONFIG_DUALKEY_MQTT_*`** symbols from [Kconfig](../Kconfig) (host/user/pass/client-id max lengths, RX/TX buffer size, worker stack, publish queue depth). Same rationale: product-fixed RAM, never overridden in `prj.conf`. **String field sizes** (`DUALKEY_MQTT_HOST_MAX` … **`CLIENT_ID_MAX`**) are numeric **`#define`**s in [src/wifi/mqtt_settings.h](../src/wifi/mqtt_settings.h) (struct `dualkey_mqtt_config` + HTTP escape buffers in [mqtt_http.c](../src/wifi/mqtt_http.c)). **RX/TX buffers, thread stack, pub queue depth** are file-local in [src/wifi/dualkey_mqtt.c](../src/wifi/dualkey_mqtt.c). The former **`menu "Wi-Fi STA (steady-state connectivity)"`** held MQTT + HTTP config-server knobs; with MQTT gone it was renamed **`HTTP config server (STA settings UI)`** — only **`DUALKEY_HTTP_*`** remain there.

### SoftAP captive portal: DHCP opt 114 (RFC 8910) + HTTP — how we use it (2026-05-05)

**Purpose:** On an isolated SoftAP, phones run **captive-portal detection** (DNS to well-known names → often **HTTPS :443** probes, sometimes **HTTP :80** to a **Captive-Portal Identity** URI). **RFC 8910** defines DHCP **option 114** so the network can advertise that URI in **Offer/ACK**. Our stack combines that with **poisoned DNS** (option 6 → AP), **`GET /generate_204`** (and related paths) returning **`HTTP/1.0 204`**, and optional **:443** accept-and-close so probes do not wedge provisioning TCP.

**Zephyr (`subsys/net/lib/dhcpv4/`):**
- **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL`** (default **`n`** upstream) **gates** option **114**. If **`n`**, no opt **114** is sent — matches “generic Zephyr” behaviour without provisioning hacks.
- Option **114** is emitted only when the client lists it in DHCP **option 55** (Parameter Request List), same as router/DNS in **`dhcpv4_encode_requested_params()`** — not unconditionally on every Offer/ACK.
- **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL_URI`** depends on that bool. **Non-empty** → send that exact string as option **114**. **Empty** (our usual case) → at runtime build **`http://<DHCP-server-IPv4>/generate_204`** from **`ctx->server_addr`** (same IPv4 as the DHCP Server Identifier option), so the URI tracks the SoftAP IP without hardcoding **`192.168.4.1`** in Kconfig.
- **2026-05-15:** Review fixes on branch **`espressif-provisioning`**: **`buf == NULL`** guard; PRL-gated option **114** via **`dhcpv4_encode_requested_params()`**; **`#if defined(CONFIG_...)`** around encoder + switch case; encoder args **`(buf, buflen, ctx)`**; **`DHCPV4_CAPTIVE_AUTO_URI_MAX`** / **`UINT8_MAX`**; defensive skip (log + omit option on URI errors); Kconfig prompt/help cleanup; Zephyr commit message + DCO (no AI Co-authored-by).
- **2026-05-19:** Option **114** is **upstream in Zephyr** (`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL`); use a Zephyr revision that includes it — no local DHCP patch in this repo.
- **2026-05-05:** Dropped added **C** comments / `#endif` label on the captive-portal encoder in **`dhcpv4_server.c`** and synced the patch file (Kconfig **help** text unchanged — not source comments).
- **2026-05-05:** Added explicit **BT HID connect/disconnect** `LOG_INF` lines in **`src/bt_hid/hog_conn.c`** (peer address + disconnect reason) so console always shows whether BT could connect.

**App (`prj.conf`):** **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL=y`** with **no** URI line — **default runtime URI** only. Keep **`CONFIG_NET_DHCPV4_SERVER_OPTION_DNS_ADDRESS`** aligned with **`CONFIG_ESP_PROV_SOFTAP_IPV4_GATEWAY`** (warning in **`esp_prov_run.c`** if they diverge). **`enable_dhcp_and_ip()`** logs opt **114** at **`LOG_DBG`**: override string if set, else **`auto http://<gateway Kconfig>/generate_204`** as a hint (on-wire URI uses **`server_addr`** from Zephyr).

**Limits:** Opt **114** does **not** stop **HTTPS** probes to poisoned names; Android may still prefer **:443** first. Espressif PoP still uses **`http://<AP>/…`** paths — the captive stack improves **connectivity checks**, not the crypto path.

### `src/` reorganized by subsystem theme (2026-04-30)

**Context / Direction:** Before this change everything but the BLE-HID and provisioning code lived flat under `src/`: `app_coordinator.c`, `dualkey_wifi_sta.c`, `mqtt_http.c`, `led_app.c`, `buttons.c`, `app_wdt.c`, `dualkey_mqtt.c`, `mqtt_settings.c`, plus headers — 18 files mixed together. Reading `src/` gave no signal about which file was on which radio path. Preparing the project to be shared, the user asked for a flat-by-theme layout: only `main.c` directly under `src/`, the rest in named folders.

**Change:** New layout (see `src/README.md` for the full table):
- `src/main.c` — boot only.
- `src/application/` — `app_coordinator.{c,h}`, `app_wdt.{c,h}`, `app_diag.h`, `app_hooks.h`, `buttons.{c,h}`, `led_app.{c,h}`. **No radio code here.**
- `src/wifi/` — `dualkey_wifi_sta.{c,h}`, `dualkey_mqtt.{c,h}`, `mqtt_settings.{c,h}`, `mqtt_http.{c,h}`. The HTTP here is the **operation-mode** settings UI on STA — explicitly **not** mixed with provisioning HTTP, which stays in `esp_prov/esp_prov_run.c` (different interface, different lifetime, different Kconfig surface).
- `src/bt_hid/` — unchanged (already grouped).
- `modules/esp-provisioning/src/` — unchanged (already grouped).

Files were moved with `git mv` so blame survives. All `#include` lines today are bare (`#include "led_app.h"` etc.); rather than rewrite them with subfolder prefixes, `CMakeLists.txt` adds each theme folder to `target_include_directories(app PRIVATE …)`, so cross-theme includes (e.g. `bt_hid/hog_conn.c` → `led_app.h`) keep working with zero source-file edits. The `target_sources(app PRIVATE …)` list was reordered to mirror the folder layout with theme banners.

Pristine build after the move: same FLASH (`814 472 B`) and DRAM (`97.35 %`) as the previous commit, no warnings, no errors — the layout change is structural only.

**Rule:** New files go in the folder of their **subsystem theme**, not their type (no `headers/`, no `utils/`). The boundary is also our review boundary: a Wi-Fi change must not need to touch `bt_hid/`, and vice versa. Only `application/` is allowed to compose multiple themes (it's the coordinator). Provisioning HTTP stays in `esp_prov/`; operation HTTP stays in `wifi/`. If a future change tempts you to put a shared HTTP helper in one of them, push it into a new neutral folder instead — never cross-contaminate the two.

### Default build is now debug-off; debug.conf overlay restores DBG (2026-04-30)

**Context / Direction:** With provisioning + post-prov HID pairing + STA join + MQTT all working end-to-end, the dev-time DBG knobs in `prj.conf` (LOG ceiling at 4, app-log Debug, prov subsystem at level 4, `ESP_PROV_DIAG_EXTENDED`, DHCP server at DBG) are no longer the right baseline. They flooded the USB-Serial/JTAG console (~30 lines per protocomm round trip even after the BT host went to WRN) and added flash for format strings nobody reads in steady state.

**Change:** `prj.conf` now bakes in the **steady-state**: `CONFIG_LOG_MAX_LEVEL=3` (no LOG_DBG compiles in), per-subsystem DBG overrides for prov / app / DHCP commented out, `ESP_PROV_DIAG_LEVEL` choice left at default (`OFF`). Plain `west build` produces the quiet, production-style image -- **no overlay required**. New `debug.conf` overlay (`west build -- -DEXTRA_CONF_FILE=debug.conf`) flips the DBG knobs back as a single-file change for dev sessions; existing `trace-app.conf` overlay adds payload hex on top of that. The previous `production.conf` overlay was deleted -- it became redundant once `prj.conf` itself was the production baseline (and the older "Cached `EXTRA_CONF_FILE=production.conf` silently kept LOG_DBG off across non-pristine builds" trap, journal below, is gone with it). **FLASH dropped from 821 388 B → 814 472 B (~6.7 KiB)** at the same DRAM use; the same prov/HID/Wi‑Fi/MQTT smoke test still passes after a pristine rebuild on each path.

**Rule:** Before adding a new `LOG_DBG` line, decide whether it belongs on `prj.conf`'s steady-state INF stream or only behind `debug.conf` / `trace-app.conf`. Defaults under Kconfig `DUALKEY_LOG_LEVEL_*` are 3 (INF) and `ESP_PROV_DIAG_OFF` precisely so the steady state stays quiet without per-line `#if`. Re-enabling DBG always means flipping `CONFIG_LOG_MAX_LEVEL` to 4 first; everything else is a no-op while the ceiling is 3.

### Provisioning payload hex must require both DBG and "Packet sniffing" Kconfig (2026-04-30)

**Symptom:** With `CONFIG_ESP_PROV_DIAG_EXTENDED=y` (Extended debug — *PDU summaries*, no payload), HTTP body hex was still leaking on every transfer:
```
<dbg> prov_softap: http_log_hex: HTTP TX body preview len=63 hex 10 01 5a 3b 08 01 aa 01 ...
```
The Kconfig contract is the opposite — payload hex belongs to `ESP_PROV_DIAG_PACKETS` only ("Packet sniffing — payload hex … noisy; may expose credentials"), and Extended is meant to be summary-only (`prov pkt #N where dir len=...`, one INF/DBG line per logical PDU).

**Root cause:** `http_log_hex()` in `esp_prov_run.c` and both call sites (HTTP TX 200 body, HTTP RX POST body) were gated on `CONFIG_ESP_PROV_APP_TRACE || CONFIG_ESP_PROV_PKT_LOG || CONFIG_ESP_PROV_CONSOLE_PROBE` — too broad. `ESP_PROV_DIAG_EXTENDED` enables `ESP_PROV_PKT_LOG` (correctly, for summaries), and that pulled raw HTTP body hex along with it. The BLE counterpart inside `esp_prov_trace_app()` was already correct: PDU summary line under `PKT_LOG`, payload hex inner block under `APP_TRACE` only.

**Fix:** Tighten the HTTP payload-hex gate to **only** `CONFIG_ESP_PROV_APP_TRACE` (set exclusively by `ESP_PROV_DIAG_PACKETS`). DNS/TCP `prov_net_hexdump()` is already gated on `ESP_PROV_SOFTAP_NET_HEX` (also `DIAG_PACKETS`-only). Net result: at Extended you get `prov pkt #N …` summaries (BLE + HTTP) and nothing else; switching to "Packet sniffing" adds the payload bytes on both transports symmetrically.

**Rule:** Payload bytes (hex, hexdump, raw protobuf, anything that can carry PoP / SSID / PSK) require **both** the matching log level **and** an explicit "Packet sniffing" Kconfig. PDU summaries (length, direction, monotonic id) may live at the lighter "Extended" tier. Anyone adding a new payload-hex helper must follow `http_log_hex()` / `esp_prov_trace_app()` payload block: a single `#if IS_ENABLED(CONFIG_ESP_PROV_APP_TRACE)` (or, for SoftAP wire taps, `CONFIG_ESP_PROV_SOFTAP_NET_HEX`) — never an OR with `PKT_LOG` / `CONSOLE_PROBE`.

### BT host log flood during provisioning + post-prov pairing — drop `BT_CONN/GATT/ATT` to WRN by default (2026-04-30)

**Symptom A (flood):** A single BLE provisioning session printed thousands of `<dbg> bt_conn: …` / `<dbg> bt_att: …` / `<dbg> bt_gatt: …` lines (per-fragment `tx_alloc`/`tx_free`/`conn_ref`/`send_buf`/`bt_conn_tx_processor` plumbing). Useful protocomm progress (`<dbg> prov_pkt: prov pkt #N …`) was buried 30:1 in BLE host mechanics and the USB-Serial/JTAG buffer fell behind on flush.

**Symptom B (crash on post-provisioning HID pair):** Right after the post-provisioning peer reconnects for HID/SMP, GATT Service Changed bookkeeping runs (`sc_indicate` → `sc_process` → `sc_save` → `find_sc_cfg` → `bt_gatt_attr_write_ccc`) on the **`BT LW WQ`** thread (Bluetooth long workqueue, `CONFIG_BT_LONG_WQ_STACK_SIZE`). With `BT_GATT` at DBG, `LOG_MODE_IMMEDIATE` vfprintf frames on top of the GATT bookkeeping frames overflow that 1024 / 1200-byte stack:
```
<err> os: >>> ZEPHYR FATAL ERROR 2: Stack overflow on CPU 0
<err> os: Current thread: 0x... (BT LW WQ)
```
Same class of failure as the earlier `bt_tx_processor` overflow journal entry, just on a **different** BT host thread.

**Context:** `CONFIG_BT_CONN_LOG_LEVEL_DBG=y` + `CONFIG_BT_GATT_LOG_LEVEL_DBG=y` + `CONFIG_BT_ATT_LOG_LEVEL_DBG=y` were left on after the **`bt_tx_processor` stack overflow with `BT_CONN/GATT/ATT` at DBG — wrong Kconfig knob (2026-04-30)** investigation, kept on “for the targeted advertising debug session.” Once the BLE host wire-level path is stable they only add noise; per-PDU progress is already captured by `prov_pkt` (one INF line per logical PDU, behind `CONFIG_ESP_PROV_DIAG_EXTENDED=y` → `CONFIG_ESP_PROV_PKT_LOG=y`).

**Fix:** Switch the three host modules to **WRN** in `prj.conf` (errors and warnings still appear); drop the matching `CONFIG_BT_TX_PROCESSOR_STACK_SIZE=4096` override (default 1024 is enough at WRN — the 4096 was specifically to absorb `LOG_MODE_IMMEDIATE` vfprintf frames at DBG). The same change removes the **`BT LW WQ`** overflow on post-provisioning HID pairing (Symptom B): no DBG vfprintf frames means the GATT Service Changed bookkeeping fits in the default Long-WQ stack. DRAM use fell from **99.94 % → 97.36 %** of `dram0_0_seg`. Comment in `prj.conf` explains how to re-enable any of them at DBG **and** restore the 4096 stack when actually debugging the BLE host (and warns that re-enabling **`BT_GATT`** at DBG also needs **`CONFIG_BT_LONG_WQ_STACK_SIZE`** raised, not just `BT_TX_PROCESSOR_STACK_SIZE`).

**Lesson:** Treat per-fragment BLE host DBG as a **debug-session knob**, not a default. The same DBG level affects multiple BT host threads (`bt_tx_processor`, `BT LW WQ`, BT RX WQ); each has its own stack Kconfig and any of them can crash when DBG vfprintf frames stack up. Application-layer progress belongs on `prov_pkt` (and the per-subsystem product loggers under `CONFIG_DUALKEY_LOG_LEVEL_*`), so reducing host-stack chatter does not hide provisioning state.

### Boot/provisioning log noise — what each error actually means (2026-04-30)

**Context / Direction:** Several scary-looking error lines fire on every boot+provisioning run. None of them indicate the BLE-discovery regression we are debugging; they are pre-existing transient or semantic-misuse cases. Document them so the next reader does not chase the wrong thread.

- `SHA-256 comparison failed ... Attempting to boot anyway` — Espressif simple-boot image-metadata check; harmless when we are not using MCUboot/secure boot. App boots normally afterwards.
- `<err> net_wifi_mgmt: Connection request failed (-120)` — Zephyr minimal libc maps **`-120 = EALREADY`**. This means a Wi-Fi connect was already in flight; the retry loop simply asked again. Logged as `<err>` by the Zephyr Wi-Fi mgmt layer itself (not us). Already mitigated in `wifi_sta_offline_poll()` by skipping `connect_saved()` while `dualkey_wifi_sta_associated()` is true.
- `<err> net_tcp: net_context_get(): -2` / `Cannot allocate a new TCP connection` — `-2 = ENOENT` from `net_context_get()` when the `CONFIG_NET_MAX_CONTEXTS` pool is empty. Triggered by phone captive-portal/HTTPS bursts on top of DHCP/DNS/HTTP/protocomm during SoftAP. Non-fatal in this run; if it becomes routine, raise `CONFIG_NET_MAX_CONTEXTS` further or close TLS-probe sockets faster in `esp_prov_run.c`.
- `<wrn> net_if: iface 2 pkt ... send failure status -5` — `-5 = EIO` transient packet send during SoftAP/APSTA bring-up. Non-fatal because subsequent stages (DHCP server, HTTP listen, BLE adv) succeed.

**Lesson:** Treat any new run of these as "background noise" unless the count or timing changes. The regression we actually need DBG output to diagnose is "phone scanner does not list `PROV_DualKey`", not these lines.

### `bt_tx_processor` stack overflow with `BT_CONN/GATT/ATT` at DBG — wrong Kconfig knob (2026-04-30)

**Symptom:** A few hundred ms after the first ACL is up, `ZEPHYR FATAL ERROR 2: Stack overflow on CPU 0` on thread `bt_tx_processor`. Last log line is truncated mid-`<dbg> bt_conn:` print; the previous lines are `bt_conn_tx_processor: TX process` → `send_buf` → `conn_tx_alloc`. EXCCAUSE 63, faulting PC inside the vendor controller TX path called from vfprintf.

**Trap (assumed wrong knob):** First fix attempt set `CONFIG_BT_HCI_TX_STACK_SIZE_WITH_PROMPT=y` + `CONFIG_BT_HCI_TX_STACK_SIZE=8192`. The crash reproduced with **identical SP** — proof the bumped stack was not the one that overflowed. `CONFIG_BT_HCI_TX_STACK_SIZE` sizes the **HCI command sender thread** named `BT TX`, not the workqueue named `bt_tx_processor`.

**Root cause:** In Zephyr `subsys/bluetooth/host/hci_core.c`, when `CONFIG_BT_TX_PROCESSOR_THREAD=y` (default) the work queue that runs `bt_conn_tx_processor()` / `send_buf()` / `conn_tx_alloc()` is created from `K_THREAD_STACK_DEFINE(bt_tx_processor_stack, CONFIG_BT_TX_PROCESSOR_STACK_SIZE)` and named `bt_tx_processor`. Default is **1024**. Under `CONFIG_LOG_MODE_IMMEDIATE`, every `LOG_DBG` formats via vfprintf **on the caller stack**; with `BT_CONN_LOG_LEVEL_DBG=y` (+ `BT_GATT/BT_ATT`) the per-buf TX path emits three back-to-back DBG lines, and 1024 cannot hold even one vfprintf frame plus the host TX frames.

**Fix:** Set `CONFIG_BT_TX_PROCESSOR_STACK_SIZE=4096` in `prj.conf` (was relying on the 1024 default). Removed the misdirected `BT_HCI_TX_STACK_SIZE` overrides. Comment in `prj.conf` calls out the easy-to-confuse pair (`BT TX` vs `bt_tx_processor` threads) so this trap doesn't reappear. No change to log levels — the `bt_conn/bt_gatt/bt_att` DBG traces stay on for the targeted advertising debug session.

**Lesson:** Always confirm a stack-overflow fix by re-checking SP after rebuild — identical SP on a second crash is the smoking gun for "wrong stack bumped".

### BLE provisioning scan regression — targeted advertising debug (2026-04-30)

**Symptom:** Provisioning logs report `BLE provisioning advertising as "PROV_DualKey"`, but the phone/generic scanner still does not list the provisioning peripheral. The advertisement payload/name is intentionally kept in the last known-good shape: flags + provisioning UUID in primary AD, full `PROV_DualKey` in scan response.

**Direction:** Enable focused debug for the provisioning BLE path instead of changing the payload. `ESP_PROV_DIAG_EXTENDED` is enabled for provisioning PDU summaries, `prov_ble` logs the `bt_set_name() -> GATT register -> bt_le_adv_start()` sequence with AD/SD item counts and payload lengths, and Bluetooth host modules relevant to GATT (`BT_CONN`, `BT_GATT`, `BT_ATT`) are compiled at DBG.

**Trap:** First debug build also raised `BT_HCI_CORE_LOG_LEVEL_DBG`, which under `LOG_MODE_IMMEDIATE` formats every HCI cmd via vfprintf on the `bt_tx_processor` stack and overflows it during init (`ZEPHYR FATAL ERROR 2: Stack overflow ... bt_tx_processor`). HCI core is kept at WRN; the right knob to raise here is `CONFIG_BT_TX_PROCESSOR_STACK_SIZE` (we now pin it at 4096 to also cover `BT_CONN/BT_GATT/BT_ATT` at DBG — see entry above). NB: `CONFIG_BT_HCI_TX_STACK_SIZE` sizes a *different* thread (`BT TX`, the HCI command sender) and does not help with this overflow.

**Trap:** A previous run had used `west build -- -DEXTRA_CONF_FILE=production.conf`, which forces `CONFIG_LOG_MAX_LEVEL=3`. Because CMake caches `EXTRA_CONF_FILE`, every subsequent non-pristine build kept the production overlay applied, silently compiling out every `LOG_DBG`. Recovery: pristine rebuild with `-UEXTRA_CONF_FILE` (or `west build -p`).

### Radio quiesce invariant — coordinator owns pre-provisioning teardown (2026-04-30)

**Context / Direction:** Provisioning expects to own the BLE and Wi-Fi radios exclusively. Before this refactor, the teardown was split: `app_coordinator_on_provisioning_started()` stopped MQTT/HTTP and suspended HID, but `dualkey_esp_prov_session_run()` still called `dualkey_wifi_sta_prepare_for_provisioning()` from inside the provisioning work item. This violated the invariant because the work item runs on a separate queue and could race boot-time Wi-Fi retries or periodic HID adv-ensure loops that were not yet gated.

**Fix:** Moved `dualkey_wifi_sta_prepare_for_provisioning()` into `app_coordinator_on_provisioning_started()`, after HID ACL drain. The full quiesce sequence is now:

1. `atomic_set(&s_prov_session_active, 1)` — gates all retry/ensure loops immediately.
2. `operation_services_stop()` — no open MQTT/HTTP sockets.
3. `dualkey_hid_suspend_for_provisioning()` + `hog_wait_hid_acl_cleared()` — no HID adv or ACL.
4. `dualkey_wifi_sta_prepare_for_provisioning()` — STA disconnected and quiesced.
5. Submit `prov_work`.

Provisioning internals (`dualkey_esp_prov_session_run()`) no longer call any radio-ownership function. On finish, HID and services are resumed **before** `s_prov_session_active` is cleared, so the retry loops cannot fire during the handoff gap.

**Rule going forward:** Any new code that starts a radio-using activity must gate on `app_provisioning_is_busy()` or observe `s_prov_session_active` via the existing polling paths. Do not call radio teardown from inside provisioning transport code.

### Periodic STA + BLE adv retries — independent, 3 s default (2026-04-29)

**Symptom:** After **`NET_REQUEST_WIFI_CONNECT_STORED`** at boot returned **0** (`Connection requested`), the device stayed offline (Wi‑Fi pixel **yellow**) and the only log every minute was **`Wi-Fi: saved credentials but not connected to AP`**. Looked like the firmware was retrying — it wasn't.

**Root cause:** **`wifi_boot_poll()`** in **`src/app_coordinator.c`** ran a one-shot state machine: **`WB_WAIT_DELAY` → single `connect_saved()` → `WB_WAIT_IPV4` (passive wait) → `WB_DONE`**. Once **`WB_DONE`**, no further STA joins were issued — the minute-cadence line was just **`connectivity_saved_not_online_warn`** repeating because the offline condition was still true. BLE HID had a similar gap: **`adv_restart_work_fn`** has bounded retries on **`-ENOMEM` / `-EAGAIN`** and after that connectable advertising stayed off until the next disconnect event.

**Fix:** Replace the one-shot Wi‑Fi state machine with **`wifi_sta_offline_poll()`** that re-issues **`dualkey_wifi_sta_connect_saved()`** at **`CONFIG_DUALKEY_CONNECTIVITY_RETRY_INTERVAL_MS`** (default **3000**) while **credentials present + !IPv4**. Yellow latch semantics preserved: immediate on **`rc != 0`**; delayed via an IPv4 watch armed on the first **`rc == 0`** with **`CONFIG_DUALKEY_WIFI_BOOT_IPV4_TIMEOUT_MS`**. New **`dualkey_hid_periodic_ensure_adv()`** (in **`src/bt_hid/dualkey_hid.[ch]`**) restarts HID advertising at the same cadence when **bonded, !connected, !suspended, !pairing, `!hog_adv_is_on()`**. **Independence:** each subsystem owns its own next-attempt deadline (**`s_wifi_next_attempt_ms`** / **`s_ble_next_attempt_ms`**); Wi‑Fi retries do not branch on BLE state and BLE recovery does not read STA / IPv4. Coordinator calls both inside the existing **`!provisioning && !pairing`** block in **`app_coordinator_iteration()`**. **`wifi_boot_cancel()`** now defers the next STA attempt by **`CONFIG_DUALKEY_WIFI_BOOT_DELAY_MS`** so the radio settles after provisioning exits before retries resume.

### README — local Kconfig, operation, hardware, links (2026-04-29)

**Context / Direction:** Expanded root **`README.md`** with sections for **local `Kconfig` menu map**, **operation modes table**, **hardware (DualKey + devkit overlay)**, and **curated links** (Zephyr, Espressif app/protocol, M5, Home Assistant). Build/West/ZEPHYR_BASE content preserved; duplicate intro bullets consolidated into those sections.

**Reading order:** (1) **Zephyr workflow** — tutorial first, then pin **`zephyr/`** when switching versions. (2) **Findings digest** — table of current app fixes. (3) Dated sections below (West manifest notes, toolchain, then long-tail **EXCCAUSE** / BLE / SoftAP archaeology).

For step-by-step setup, see [env_setup.md](env_setup.md). For product behaviour see [product spec](../spec/product_spec.md). For provisioning protocol, SoftAP sequence, and Kconfig see [`modules/esp-provisioning/references/component.md`](../../zephyr/modules/esp-provisioning/references/component.md); for transport pitfalls see [`modules/esp-provisioning/references/journal.md`](../../zephyr/modules/esp-provisioning/references/journal.md).

### Zephyr workflow — tutorial first, pin `zephyr/` when switching versions (2026-04-10)

**Direction / best practice:** Treat the **official Getting Started tutorial** (install dependencies, **`west init`**, **`west update`**, **`west build`** for a sample) as the baseline. That validates Python, the SDK, West, and a known-good board build before you layer product apps.

**Multiple projects or Zephyr versions:** Relying on a single “floating” **`main`** checkout is how you end up on the wrong OS revision without noticing (see **Zephyr version vs workspace reality** below). Practical approach:

1. Keep **West** + **`modules/`** driven by **`zephyr/west.yml`** at the commit you checked out.
2. When you need a **different Zephyr version**, **change the distro in the `zephyr/` folder deliberately**: **`cd zephyr`**, **`git fetch`**, **`git checkout vX.Y.Z`** (or another ref), then **West topdir** → **`west update`** so modules match that manifest.
3. Rebuild apps with **`west build -p always`** (or a clean **`build/`**) after a Zephyr jump.

**Why manual checkout in `zephyr/`:** It is explicit, diffable, and matches how teams pin releases. Workspace-level manifest experiments (alternate **`west.yml`** locations) are easy to misconfigure; the tutorial + pinned **`zephyr/`** Git ref stays the reliable pattern.

**Related:** Section **West manifest at workspace topdir** below for manifest history in this repo, and **Zephyr version vs workspace reality — how to update** for **`west build -p`** vs changing **`zephyr/`** contents.

### Provisioning / SoftAP / buttons — findings digest (2026-04-10)

Cross-reference for the main fixes we validated in **`esp-ble-provisioning`** (details in the dated sections below).

| Area | Finding | Mitigation in tree |
|------|---------|-------------------|
| **Provisioning LED vs API contract** | Product rule: UI “start provision” → **blue blink** → **`dualkey_esp_prov_session_run()`** only → stop blink when the API returns (any outcome). **`prov_work_handler`** used to call **`on_provisioning_started()`** after queueing, so LED lagged submit; **`app_provisioning_is_busy()`** used **`k_work_busy_get`** and was false until the work ran. | **`app_coordinator_on_provisioning_started()`** runs **before** **`k_work_submit_to_queue`** (long-hold key 0). **`s_prov_session_active`** atomic: **`app_provisioning_is_busy()`** true for the whole session. Handler only runs **`dualkey_esp_prov_session_run()`** then **`on_provisioning_finished()`**. Submit failure (**`k_work_submit_to_queue` < 0** only) → **`on_provisioning_finished(ESP_PROV_ERR_INTERNAL)`** — **not** **`!= 0`**: Zephyr returns **1** when newly queued. |
| **BT re-pair blue “barely blinks”** | **`hid_security_changed`** cleared pairing mode + LED as soon as **L2** completed; SMP can finish in **&lt; 250 ms**, before a full blink half-period, and **`blink_fn`** did not call **`render()`** so updates waited on **`dualkey_led_poll()`**. | **`CONFIG_DUALKEY_BT_PAIR_LED_MIN_MS`** (default **2000**): defer **`pairing_mode` + LED off** until at least that long after **`hog_arm_pairing_session()`** if L2 succeeds sooner. **`0`** disables the minimum (immediate hide at L2). |
| **BLE prov connect / 0x13 churn + “worse”** | Logs showed **connect → ~0.5 s → disconnect reason 0x13 → adv restart** in a loop while GATT stayed registered (not full **`esp_prov_ble_stop`**). **`render()` inside `blink_fn`** ran on **sys workqueue** with **irq_lock** + SPI — contends with BLE host work on the same queue. Optional **`ESP_PROV_BLE_IDLE_AFTER_DISCONNECT_SEC`** adds more syswq work. | **`blink_fn`** no longer calls **`render()`** (poll-only refresh). **`ESP_PROV_BLE_IDLE_AFTER_DISCONNECT_SEC`** default **0** (opt-in in **`prj.conf`**). **`BLE_ADV_RESTART_DELAY_MS`** **150** (was **80**) before **`bt_le_adv_start`** after disconnect. |
| **“No Wi‑Fi connecting message” at boot** | **`wifi_boot_poll()`** only logged **`LOG_INF`** when it actually called **`dualkey_wifi_sta_connect_saved()`**. If there were **no saved credentials** (fresh device or never provisioned), it exited **`WB_DONE` with no line** — looked like “not implemented.” | **`LOG_INF`** when skipping: **no credentials in Zephyr `wifi_credentials`**, or **STA already has IPv4** before join. |
| **main.c init clarity** | **`LOG_INF("main: init done")`** was always on; MQTT settings vs MQTT/HTTP threads was unclear; **`app_coordinator.c`** used **`DUALKEY_APP_LIFECYCLE_LOG`** without **`app_diag.h`**. | Gate **`main: init done`** with **`CONFIG_DUALKEY_APP_LOG_DEBUG`**. Comments: settings load vs workers vs coordinator Wi‑Fi boot; **`app_coordinator_init()`** before **`dualkey_mqtt_init`/`mqtt_http_init`**. **`#include "app_diag.h"`** in **`app_coordinator.c`**. |
| **Main thread empty loop** | **`main()`** spun forever calling **`app_coordinator_run_step()`** after init — extra indirection; policy loop belongs with the coordinator. | **`app_coordinator_init()`** starts thread **`app-coordinator`** (**`CONFIG_DUALKEY_APP_THREAD_STACK_SIZE`**, prio **PREEMPT 9**) running **`app_coordinator_task` → `app_coordinator_iteration()`**. Lifecycle log **`app: coordinator task running`** when **`DUALKEY_APP_LIFECYCLE_LOG`**. **`main()`** returns after init. |
| **STA credentials: use net stack, not ad‑hoc settings** | Persisting SSID/PSK only via **`esp_wifi_set_config`** was unreliable across reboot; a custom **`dualkey/wifi`** settings subtree duplicated Zephyr’s **`wifi_credentials`** API + storage layout. | **`CONFIG_WIFI_CREDENTIALS`**, **`CONFIG_WIFI_CREDENTIALS_BACKEND_SETTINGS`**, **`CONFIG_WIFI_CREDENTIALS_CONNECT_STORED`**. Save with **`wifi_credentials_set_personal_struct()`** after driver persist; boot uses **`NET_REQUEST_WIFI_CONNECT_STORED`**. Optional one-time migration from **`esp_wifi_get_config(STA)`** when **`wifi_credentials`** is empty. Factory reset: **`wifi_credentials_delete_all()`**. |
| **MQTT / HTTP “no IPv4” vs DHCP tentative** | **`dualkey_mqtt.c`** / **`mqtt_http.c`** used **`NET_ADDR_PREFERRED`** for STA; **`dualkey_wifi_sta`** uses **`NET_ADDR_ANY_STATE`** because DHCP can sit in **TENTATIVE** during DAD — MQTT could wait extra seconds for no reason. | Use **`NET_ADDR_ANY_STATE`** for STA readiness in MQTT paths; align wording (**settings** not “NVS”). Prefer **`zsock_poll`** over POSIX **`poll()`** next to **`mqtt_http`**’s native sockets. Broker host: prefer Zephyr **`dns_get_addr_info()`** + **`net_addr_pton()`** for literals over POSIX **`getaddrinfo()`**. |
| **Wall-clock timeout** | Millisecond Kconfig was easy to mis-set; product wanted **seconds** as an int (**0–32767**). | **`CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC`** (product **300** s = 5 min); **`prov_controller`** uses **`k_uptime_get() + sec * 1000`**. **`0`** → zero added ms (first poll cancels). |
| **Kernel heap CMake warning** | **`CONFIG_HEAP_MEM_POOL_SIZE=20480`** was **below** the Kconfig sum of **`HEAP_MEM_POOL_ADD_SIZE_*`** (e.g. **51200 + 25600 + 4096 = 80896** on esp32s3_devkitc + Wi‑Fi + BT + board). Build **forced** the higher value anyway. | Set **`CONFIG_HEAP_MEM_POOL_SIZE=80896`** in **`prj.conf`** to match the sum and silence the warning (same runtime RAM as before). |
| **mbedTLS CMake WARNING** | **`CONFIG_MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS=y`** triggers **`legacy_support.cmake`** **`message(WARNING …)`** — intentional upstream noise until PSA-only consumers. | Keep for **hostap** + **sec1** legacy includes; comment in **`prj.conf`**. Removing it needs a larger refactor, not a one-line toggle. |
| **Cancel / timeout stuck on HTTP** | **`zsock_shutdown()`** alone did not always unblock **`recv()`** on ESP32 Wi‑Fi offload; **`prov-http`** stayed in **`read_http_headers()`**. | **`prov_shutdown_http_client_socket()`**: **shutdown + `atomic_cas` + `zsock_close`** on the active client fd; accept path avoids double-close. |
| **Android “kicking” / cellular bypass** | **HTTP/1.1** captive **204** + **`Connection: close`** correlated with captive flaps again. Android behaved more consistently when the captive probe response was minimal and closed by protocol version rather than an explicit keep-alive/close policy. | Captive probes: **`HTTP/1.0 204`**, **`Content-Length: 0`** only; extra path tokens **`gen_204`**, **`captiveportal`**, **`networkcheck`**. |
| **Cancel button ignored** | (1) **`s_prov_active`** was only set when **`prov_work_handler`** started → **IRQ** saw **0** during work-queue delay. (2) IRQ-only mode **disabled** main-thread **`esp_prov_cancel()`**, which does **immediate** socket shutdown. | **`buttons_provisioning_active_set(true)`** **before** **`k_work_submit_to_queue(prov_work)`**; short press **always** calls **`esp_prov_cancel()`** when busy; IRQ remains an extra path. |
| **Early `ESP_PROV_ERR_CANCELLED` (~6 s)** | **`result=1`** is **cancel**, not **`ESP_PROV_ERR_TIMEOUT`**. Short press / GPIO IRQ right after long-hold start (release bounce, noise) called **`esp_prov_cancel()`** / **`esp_prov_cancel_isr()`**. | **App debounce:** **`CONFIG_BUTTONS_DEBOUNCE_MS`** on press edges; **`buttons_provisioning_active_set(true)`** before prov work. Module cancel is always immediate (see module journal *Cancel API*). |
| **GPIO IRQ cancel never fired** | **`GPIO_INT_EDGE_TO_ACTIVE`** + **`GPIO_ACTIVE_LOW`** depends on logical-edge inversion in **`gpio_pin_interrupt_configure()`**; on ESP32 **`gpio_esp32`** the BOOT / pull-up key often did not see ISR edges. | **`GPIO_INT_EDGE_FALLING`** (physical press). IRQ **`esp_prov_cancel_isr()`** when **`s_prov_active`** (no cooldown in ISR). |
| **“IRQ dead” under SoftAP/BLE (no printk)** | Boot showed IRQ twice; under heavy **`LOG_INF`** + USB Serial/JTAG, **`printk()` from GPIO ISR** can be dropped or delayed (console path not ISR-safe under load). | Count edges in ISR; **`k_work_submit`** a small logger on **`sys_work_q`** so **`printk`** runs in thread context. |
| **Suspected full Zephyr hang** | No console, no button IRQ line — need proof of life vs deadlock. | **`CONFIG_WATCHDOG=y`**, **`app_wdt.c`**: MWDT **`watchdog0`**, **`K_PRIO_COOP(0)`** thread **`mwdt-feed`** + **`CONFIG_APP_HW_WATCHDOG_*`** (e.g. **120 s** expiry, **3 s** feed); no **`wdt_feed`** → SoC reset. **`WDT_OPT_PAUSE_HALTED_BY_DBG`** for GDB. |
| **PoP / TCP during captive bursts** | **`CONFIG_NET_MAX_CONN`** default too low for many parallel **:443** captive probes + provisioning. | **`CONFIG_NET_MAX_CONN=24`** in **`prj.conf`**. |
| **DNS :53 second session** | Log **`net_ctx: Port 53 is in use!`** / **`DNS: bind :53 failed`** on the next **`esp_prov_run`** — first session’s UDP socket was only **`zsock_shutdown`**, not **closed**, so the stack kept the port. | **`prov_shutdown_dns_socket()`** (shutdown + **`atomic_cas`** + **`zsock_close`**), **`s_dns_fd`** as **`atomic_t`**, same idea as **`prov_shutdown_http_client_socket`**. |
| **No crash line on serial** | Reboot / hang with no **`ZEPHYR FATAL ERROR`** / **`FATAL EXCEPTION`** — often **MWDT** ( **`mwdt-feed`** starved) or **vendor** task fault, not Zephyr **`z_fatal_error`**. | **`prj.conf`**: **`CONFIG_EXCEPTION_DEBUG`**, **`CONFIG_DEBUG_COREDUMP`** + **`DEBUG_COREDUMP_BACKEND_LOGGING`** + **`DEBUG_COREDUMP_MEMORY_DUMP_MIN`** for logging coredump; for capture runs, lengthen **`CONFIG_APP_HW_WATCHDOG_TIMEOUT_MS`** or **`CONFIG_APP_HW_WATCHDOG=n`**. |
| **“Hang” after captive 204** | **`prov-http`** is **single-client**: **`accept` → `http_handle_client` → `close`**. After **`GET /generate_204`** we **`goto next_req`** and blocked in **`read_http_headers()`** on the **same** TCP; **`accept()`** never ran again — Espressif app’s **second** TCP for **`/proto-ver`** sat in the **listen backlog**. | After captive-only **204**, **`break`** out of **`http_handle_client`** ( **`end_tcp_after_captive`**) so the listen loop **`accept()`**s the protocomm client. |
| **Timing: fast OK, slow stuck before PoP** | Same **single-accept** issue **after** **`/proto-ver`**: idle keep-alive on first TCP while the app opens **another** TCP for **`/prov-session`** → second connection queued, **`prov-http`** still in **`recv`** on the first. | **`CONFIG_ESP_PROV_HTTP_CLOSE_AFTER_PROTO_VER`**: **`Connection: close`** on **GET/POST `/proto-ver`** so the client reconnects and **`accept()`** runs for **`/prov-session`**. |
| **“Failure” right after `/proto-ver` (ret -104)** | Client obeys **`Connection: close`** and closes the TCP; **`read_http_headers`** sees **EOF** (**`-ECONNRESET`**, **-104**). Logs looked like **HTTP stuck** / **`prov-c` trace “header read failed”** but it is **expected** before the next **`accept`** for **`/prov-session`**. | **`expect_peer_close_next_hdr`** in **`http_handle_client`**: treat that EOF as **INF** (no **`esp_prov_trace_note`**). |
| **PoP / sec1 stack on `prov-http`** | **`esp_prov_sec1_process_session`** and mbedTLS can run deep on the **HTTP worker** thread; **12 KiB** was marginal vs **DNS** at **16 KiB**. | **`CONFIG_ESP_PROV_HTTP_WORKER_STACK_SIZE=16384`** in **`prj.conf`**. |
| **Espressif app fails at “checking provisioning status”** | **`RespGetStatus`** used **`WifiStationState.Connecting(1)`** before apply and, when “done”, nested **`WifiConnectedState`** with **only `ssid`**. Strict clients expect **`ip4_addr`** etc. if that nested state is present, or no nested `state` oneof at all. | **`esp_prov_pb.c`**: pre-apply GetStatus → **Disconnected**; success → **Connected** with **only** `status` + `sta_state=Connected` and no nested `WifiConnectedState`. |
| **App failure after device “success” (`HTTP TX 200 aborted`)** | **`signal_finished()`** ran inside **`esp_prov_shared_dispatch_config`** before **`respond_bin()`**. **`prov_http_dns_abort()`** includes **`esp_prov_shared_is_finished()`**, so **`send_all()`** aborted and the **last encrypted prov-config bytes never left the TCP socket** — phone saw incomplete response; firmware still logged provisioning done. | **`esp_prov_shared_signal_finished()`** only after transport TX: HTTP after **`respond_bin`**, BLE after notify/buffer; dispatch only sets **`finished_out`**. |
| **BLE last step + HCI 0x16 after `RSP-BUFFERED(expect-READ)`** | **`bt_gatt_notify`** failed (no CCCD / **-EINVAL**); app uses **Read** on FF52. **`signal_finished()`** still ran immediately → **`wait_done`** → **`esp_prov_ble_stop()`** dropped the link **before** the phone read the 8-byte final response. | **`ble_cfg_finish_signal_after_read`**: if **`finished`** and **`notify != 0`**, defer **`signal_finished()`** until **`prov_read_ep`** has delivered **`offset+ret >= rsp_cfg_len`**. |
| **Zephyr style / upstream DHCP** | Ad-hoc C style in OS patches; need a single reference for **`checkpatch`** and contribute docs. | **`.cursor/rules/zephyr-coding-standards.mdc`** + pointer in **`docs/zephyr/env_setup.md`**. |
| **SoftAP IP vs DHCP option 6 drift** | **`AP_IP_ADDR`** / **`DHCP_BASE`** were **`#define`** in **`esp_prov_run.c`** while **`CONFIG_NET_DHCPV4_SERVER_OPTION_*`** lived in **`prj.conf`** — easy to desync DNS vs gateway. | App Kconfig **`CONFIG_ESP_PROV_SOFTAP_IPV4_*`** / **`CONFIG_ESP_PROV_SOFTAP_DHCP_POOL_BASE`**; **`CONFIG_NET_DHCPV4_SERVER_OPTION_*`** in **`prj.conf`** (Zephyr DHCP); **`strcmp`** **WRN** if DNS option ≠ gateway. |
| **DHCP opt114 (RFC 8910)** | Need portal URI in Offer/ACK without baking **`192.168.4.1`** into every tree. | **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL`** gates opt **114**. **`CAPTIVE_PORTAL_URI`** override optional; if empty, Zephyr builds **`http://<server_addr>/generate_204`**. App uses **`CAPTIVE_PORTAL=y`** + empty URI (**`prj.conf`**). See journal section *SoftAP captive portal: DHCP opt 114*. |
| **HID + provisioning GATT coexistence** | Static **`BT_GATT_SERVICE_DEFINE`** registers provisioning at boot → HID + prov both in ATT; **`bt_gatt_service_*`** missing at link time without **`CONFIG_BT_GATT_DYNAMIC_DB`**. | Prov service → runtime **`bt_gatt_service_register`** / **`unregister`**; **`CONFIG_BT_GATT_DYNAMIC_DB=y`**; prov **`ble_connected`** gated by **`prov_gatt_registered`**. |
| **Second key dead + LED0 flicker with console** | **`BUTTONS_IGNORE_KEY2`** forced **`k2=false`**; USB **`LOG_IMMEDIATE`** IRQs preempted **SPI2** WS2812 bitstream → first pixel unstable. | Kconfig optional **`CONFIG_BUTTONS_IGNORE_KEY2`**; default board fragment **no longer** forces **`y`** (use Kconfig only if GPIO17 unwired). **`led_strip_update_rgb`** wrapped in **`irq_lock()`** / **`irq_unlock()`**. |
| **Prov log asymmetry (HTTP hex vs BLE)** | **`http_log_hex`** always ran for SoftAP 200 bodies; BLE only via **`esp_prov_trace_*`**. | **`http_log_hex`** gated by **`PKT_LOG`/`CONSOLE_PROBE`/`APP_TRACE`**; **`ESP_PROV_DEVELOPER_TRANSPORT`** parent for **`SOFTAP_NET_HEX`**; BLE logs SoftAP-only MSG_PEEK note. |
| **DualKey vs PROV overlap at prov entry** | **`pairing_mode`** could stay set after BT re-pair. | **`dualkey_hid_suspend_for_provisioning()`** clears **`pairing_mode`**, SMP timeout work, pairing LED modal. |
| **“DualKey” on BLE during SoftAP prov; one dim blue LED** | First HTTP prov endpoint calls **`esp_prov_try_select_softap()`** → **`esp_prov_ble_stop()`**, which used to **`dualkey_hid_resume_after_provisioning()`** → HID advertised **DualKey** while HTTP session still running. Modal blue used **`apply_rgb(..., s_led_logical_on[k])`** so one pixel could stay dim. | **`esp_prov_ble_stop()`** no longer resumes HID; **`dualkey_hid_resume_after_provisioning()`** only after **`esp_prov_routine_run()`** exits. Provisioning/pairing modal: both pixels **`apply_rgb(..., true)`**. |
| **Board `boards/*.conf` split** | **`boards/esp32s3_devkitc_procpu.conf`** duplicated APSTA / Wi‑Fi buffer tuning / dev-transport flags vs **`prj.conf`**. | Merged into **`prj.conf`**; removed the fragment — build targets one board; provisioning remains portable source. |
| **BLE prov drops immediately (HCI 0x16) + “reject connection while provisioning”** | **`hid_connected`** ran for **every** ACL; when **`hid_suspended`** (Wi‑Fi prov active) it called **`bt_conn_disconnect`** — that was the **provisioning** central, not a stray HID client. During provisioning, HID must stop claiming ACLs and let the provisioning GATT path own the connection. | **`hid_suspended`**: **`return`** only (no disconnect). |
| **BT HID layout + pairing UX (2026-04-10)** | Monolithic **`dualkey_hog.c`**; second key‑2 long‑press re‑entered repair; SMP watchdog only ran after **`connected`**; Windows centrals often expect **GAP Appearance** in AD. | Split: **`src/bt_hid/`** — **`hog_gatt.c`**, **`hog_adv.c`** (**`BT_APPEARANCE_HID_KEYBOARD`** + optional **`CONFIG_DUALKEY_BT_ADV_NAME_IN_AD`**), **`hog_conn.c`** (**`bt_conn_auth_cb`**: **`pairing_confirm`** + **`cancel`**), **`dualkey_hid.c`**. **`dualkey_bt_repair_cancel()`** when **`dualkey_hid_pairing_mode_active()`**. Pairing: **`CONFIG_DUALKEY_BT_PAIR_MODE_TIMEOUT_MS`** (5 min mode) + **`CONFIG_DUALKEY_BT_PAIR_SMP_STALL_MS`** (~30 s per ACL); **`hog_arm_pairing_session()`** / **`pairing_timer_reschedule()`**. |
| **Provisioning packet / SoftAP “sniff” logs** | Legacy per-symbol toggles; noisy on serial. | **`Kconfig`**: **`ESP_PROV_DIAG_LEVEL`** (Off / User / Extended / Packet sniffing) derives **`ESP_PROV_PKT_LOG`**, **`CONSOLE_PROBE`**, **`APP_TRACE`**, **`DEVELOPER_TRANSPORT`**, **`SOFTAP_NET_HEX`**. **`trace-app.conf`** sets **Packet sniffing**. |
| **Per-pixel WS2812 LED controller** | One combined Wi‑Fi+HID hue lit **both** pixels; the product behaviour needs independent **Wi‑Fi pixel vs BT pixel** status. | **`led_app.c`**: `wifi_status_rgb` / `bt_status_rgb` (**`NET_REQUEST_WIFI_IFACE_STATUS`**, **`dualkey_hid_is_bonded`**), **`LED_PIXEL_FOR_KEY`** chain swap, internal **solid vs blink** + **`frame_to_pixels`**. |
| **Factory reset incomplete** | **`dualkey_factory_reset`** only cleared BLE bonds. | **`esp_wifi_restore()`** + **`dualkey_mqtt_settings_factory_reset()`** (`settings_save_subtree("dualkey/mqtt")`) + **`bt_unpair`** + reboot. |
| **GPIO IRQ printk flood + bounce → duplicate press edges** | **`prov_irq_log_work_fn`** ran every edge; **`fsm_poll`** emitted a **`PRESS_EDGE`** on every 0→1 without a quiet window. | **`CONFIG_BUTTONS_DEBUG_GPIO_IRQ`** (default off): no IRQ log spam; when on, **sw0/sw1** label + **200 ms** rate limit. **`CONFIG_BUTTONS_DEBOUNCE_MS`** (default **60**): min interval between accepted press edges per key. |
| **BLE prov adv `bt_le_adv_start -12` after HID** | HID **`bt_conn_disconnect`** + prov **`bt_le_adv_start`** back-to-back; controller/host not ready (**`-ENOMEM`**). | **`hog_wait_hid_acl_cleared(1500)`** after **`dualkey_hid_suspend_for_provisioning()`** in **`esp_prov_ble_start()`**. **`hid_connected`**: still **no disconnect** when suspended (provisioning phone uses same ACL rule as journal). |
| **“Nothing on console” vs hang** | No lines: wrong COM / not the USB‑JTAG CDC port; or boot never reached app. “Hang”: long **silent** stretches are often **normal** — prov routine **2 s** RF delay, **~1.5 s** HID ACL drain, then SoftAP/HTTP bring-up. **`LOG_MODE_IMMEDIATE`** + full USB TX can still **block** the caller if the host does not read. | **`CONFIG_BOOT_BANNER=y`** (kernel line); **`printk("main: init done (console alive)")`** after init; **`LOG_INF`** before **`k_sleep(2 s)`** in prov routine and before/after HID ACL wait in **`esp_prov_ble_start()`**. Use **`west espressif monitor`** on the **USB** device from **`app.overlay`** (`zephyr,console = &usb_serial`). |
| **BLE sec1: `ctr_drbg_seed -52` + `ecp_group_load -141`** | **-52** = **`mbedtls_entropy_func`** failing under TF‑PSA on ESP32 (SoftAP+BLE). **-141** on **`ecp_group_load`** when **`transport_open`** failed but BLE still accepted the central (bad DRBG state). | **`CONFIG_PSA_WANT_KEY_TYPE_ECC_PUBLIC_KEY=y`**. **`rng_ensure()`** uses **`mbedtls_entropy_*`** + retries for **-52**. **`ble_connected`**: disconnect if **`transport_open`** fails. |
| **BLE sec1: `ecdh_gen_public -141` after CSRNG-only DRBG seed (2026-04-16)** | Seeding CTR‑DRBG **only** via **`sys_csrand_get()`** removed **`ctr_drbg_seed -52`** but **`mbedtls_ecdh_gen_public`** then returned **-141** (PSA/MPI / TF‑PSA path) — regression vs **`mbedtls_entropy_func` + `mbedtls_entropy_context`**. | **`rng_ensure()`** reverted to **`mbedtls_ctr_drbg_seed(..., mbedtls_entropy_func, &s_entropy, …)`** with **retry + free on failure** for transient **-52**; keep **`ble_connected`** guard if **`transport_open`** fails. |

### IDF monitor / USB console backlog (2026-04-10)

**Symptom:** Log lines appear **late** or **all at once** after **Ctrl+C** (monitor exit) or after heavy **SoftAP + BLE + LOG** bursts.

**Cause:** **USB Serial/JTAG** + **`CONFIG_LOG_MODE_IMMEDIATE`** still competes with the host path; monitor / driver buffering can hold output until the port flushes or the process terminates — not necessarily a firmware deadlock.

**Mitigation:** Prefer **`LOG_DBG`** for noisy paths; reduce **`CONFIG_ESP_PROV_CONSOLE_PROBE`** / **`PKT_LOG`** when debugging is done; expect bursty capture on Windows.

### SoftAP DHCP options: `prj.conf`, not `conf/` fragments (2026-04-08)

**Context / direction:** **`CONFIG_NET_DHCPV4_SERVER_OPTION_*`** belongs to the Zephyr DHCP server Kconfig; the canonical place is **`prj.conf`** next to other **`NET_DHCPV4_SERVER_*`** options — not a separate CMake **`EXTRA_CONF_FILE`**. Provisioning still starts the DHCP server and logs a warning if the DNS option string does not match **`CONFIG_ESP_PROV_SOFTAP_IPV4_GATEWAY`**.

**Change:** Removed **`conf/softap-dhcp.conf`** and **`list(APPEND EXTRA_CONF_FILE …)`** from **`CMakeLists.txt`**. Notes on optional **`EXTRA_CONF_FILE`** (e.g. **`trace-app.conf`**) live in **`provisioning/README.md`**.

### BLE HID + WS2812 + dynamic provisioning GATT (2026-04-10)

**Symptom / need:** Product spec requires WS2812 status colors, BLE HID **0**/**1**, button-2 BT re-pair with bond clear + ~30 s SMP stall handling, factory reset, and **no** Espressif provisioning GATT visible when the device is in normal HID mode.

**Root cause / API:** **`BT_GATT_SERVICE_DEFINE`** auto-registers at boot, so provisioning and HID would always share the ATT table. **`bt_gatt_service_register`/`unregister`** are behind **`CONFIG_BT_GATT_DYNAMIC_DB`**.

**Fix:** Provisioning service is a **`struct bt_gatt_service`** over **`esp_prov_svc_attrs[]`**, registered in **`esp_prov_ble_start()`** and unregistered in **`esp_prov_ble_stop()`**. **`ble_connected`** ignores connections when provisioning is not registered (so HID sessions are not torn down by the provisioning callback). **`dualkey_hid_suspend_for_provisioning()`** stops HID adv + disconnect before provisioning registers. **`esp_prov_bt_enable()`** is public and runs **`settings_load()`** once after **`bt_enable()`**. **`CONFIG_BT_SMP`**, **`CONFIG_BT_SETTINGS`**, **`CONFIG_REBOOT`**, **`CONFIG_SPI`**, **`CONFIG_BT_DIS`**, **`CONFIG_BT_BAS`**, **`CONFIG_BT_DEVICE_NAME_DYNAMIC`**. BT re-pair uses **`bt_unpair(BT_ID_DEFAULT, BT_ADDR_LE_ANY)`** + **`settings_save()`** (new random static identity on **`BT_ID_DEFAULT`** is not supported by **`bt_id_reset`** — bond clear is the reliable fix). Pairing timers: **`CONFIG_DUALKEY_BT_PAIR_MODE_TIMEOUT_MS`** (default **5 min**) wall clock for re-pair mode + **`CONFIG_DUALKEY_BT_PAIR_SMP_STALL_MS`** (~**30 s** per connected SMP stall); **`hog_arm_pairing_session()`** / **`pairing_timer_reschedule()`** in **`hog_conn.c`** (+ **`dualkey_bt_repair_cancel`** in **`dualkey_hid.c`**).

---

### West manifest at workspace topdir (multi-project) (2026-04-08)

**Context:** `.west/config` had `manifest.path = zephyr`, so **`zephyr/west.yml`** was used and **`esp-ble-provisioning/west.yml`** was ignored — `west update` never moved `zephyr` to **`v4.2.0`** from the app manifest.

**Change:** A workspace-root **`west.yml`** was briefly used as the single manifest (West topdir = the parent workspace). **`.west/config`:** `manifest.path = .`, `manifest.file = west.yml`. **`git init`** at the topdir tracked only **`west.yml`** + **`.gitignore`** (ignore `zephyr/`, `modules/`, `esp-ble-provisioning/`). Removed **`esp-ble-provisioning/west.yml`**. Updated [README.md](../README.md) and [env_setup.md](env_setup.md).

### West manifest back to default (`zephyr/west.yml`) (2026-04-08)

**Context / direction:** Prefer the **upstream default** layout: **`.west/config`** **`manifest.path = zephyr`**, **`manifest.file = west.yml`**. OS + module pins follow **`zephyr/`** Git state + **`west update`**.

**Change:** Removed the workspace-root **`west.yml`**. Set **`.west/config`** back to **`path = zephyr`**. Refreshed [README.md](../README.md) and [env_setup.md](env_setup.md) (bootstrap uses **`west init -m … --mr v4.2.0`** as example).

### Zephyr version vs workspace reality — how to update (2026-04-08)

**See also:** Section **Zephyr workflow — tutorial first, pin `zephyr/`** (above the West manifest entries) for the distilled “tutorial + manual `zephyr/` checkout per version” practice.

**Endeavour / context:** For a long time the **effective** Zephyr + modules set was **4.0.x** while we assumed newer work — wrong active manifest earlier, then **local `zephyr/` not updated** (`main` without **`git pull`** is still whatever commit you last had; **`VERSION`** can read **4.0.99** for ages). That missed many upstream + HAL fixes until we aligned Git + **`west update`**.

**Symptom:** **`west build`** (even **`--pristine`**) reported **Zephyr 4.0.99** while we thought we were on **4.3**.

**Root causes:** (1) **`west build -p always`** only clears the **application CMake/build cache**; it does **not** change **`zephyr/`** contents. (2) Log line **`CMake version: 4.3.x`** is the **CMake** tool, not the **Zephyr** OS — easy to misread next to **`Zephyr version:`**. (3) Truth is always **`zephyr/VERSION`** + **`git -C zephyr describe`** at **`ZEPHYR_BASE`**.

**How to move to a new Zephyr line (default manifest in `zephyr/`):**

1. **`cd zephyr`** → **`git fetch`** → **`git checkout vX.Y.Z`** (pin) or **`git pull`** on **`main`** / **`vX.Y-branch`** (rolling — know what you chose).
2. **West topdir** → **`west update`** so **`modules/`** match **`zephyr/west.yml` at that commit**.
3. App → **`west build -p always`** (or delete **`build/`**).

**Policy (AI + docs):** Prefer a **fixed tag or SHA** for reproducibility; docs for that exact tree live in **`zephyr/doc/`** at that revision (public docs.zephyrproject.org tracks releases/latest, not every SHA). There is no **`west release X.Y.Z`** — equivalent is **checkout + `west update`** or a tiny team script/alias.

### Zephyr 4.4+ CMake: `Missing jsonschema dependency` (2026-04-08)

**Symptom:** Configure fails in **`zephyr_module.cmake`** with **`Missing jsonschema dependency`**.

**Cause:** Newer Zephyr expects Python package **`jsonschema`** (listed in **`zephyr/scripts/requirements-base.txt`**). The interpreter CMake uses (here **Windows Store Python 3.13**) did not have it installed.

**Fix:** Install into **that** same Python, e.g. **`python -m pip install jsonschema`**, or refresh full deps: **`pip install -r zephyr/scripts/requirements.txt`** (or **`requirements-base.txt`**) from the Getting Started / release notes.

**Related:** **`west sdk install`** loads **`zephyr/scripts/west_commands/sdk.py`**, which needs **`tqdm`** (also in **`requirements-base.txt`**): **`pip install tqdm`** or **`west packages pip --install`**.

### Zephyr 4.4 Kconfig + mbedTLS + net_mgmt (esp-ble-provisioning) (2026-04-09)

**Symptom:** **`Aborting due to Kconfig warnings`** after moving to **4.4.x**.

**Causes / fixes:**
- **`CONFIG_NET_DHCPV4_SERVER_LOG_LEVEL_*` choice** depends on **`CONFIG_NET_LOG`**: set **`CONFIG_NET_LOG=y`** before per-module DHCP server log level.
- Legacy **`CONFIG_MBEDTLS_ECDH_C`**, **`CONFIG_MBEDTLS_SHA256`**, etc. **removed** — enable **`CONFIG_PSA_WANT_ALG_ECDH`**, **`CONFIG_PSA_WANT_ECC_MONTGOMERY_255`**, **`CONFIG_PSA_WANT_KEY_TYPE_ECC_KEY_PAIR_GENERATE`**, **`CONFIG_PSA_WANT_KEY_TYPE_AES`**, **`CONFIG_PSA_WANT_ALG_CTR`**, **`CONFIG_PSA_WANT_ALG_SHA_256`**, plus **`CONFIG_MBEDTLS_CTR_DRBG_C`** / **`CONFIG_MBEDTLS_ENTROPY_C`** as needed.
- **`net_mgmt_event_handler_t`** second argument is **`uint64_t`** in 4.4 — update callbacks (e.g. **`esp_prov_shared.c`**, **`esp_prov_run.c`**).
- **`mbedtls/aes.h`** etc.: use **`mbedtls/private/...`** includes and **`CONFIG_MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS=y`**; add **`tf-psa-crypto`** **`drivers/builtin/include`** + **hostap** **`port/mbedtls/removed`** to the **app** include path (**`CMakeLists.txt`**).
- **`mbedtls_ecdh_*` / `mbedtls_entropy_*` undefined at link:** on **ESP32-S3**, **`ESP32_BT_LE_CRYPTO_STACK_MBEDTLS`** is **not** in the active HCI Kconfig branch, so Zephyr does **not** link hostap **`ecdh.c`** into tf-psa **builtin**. **`CONFIG_MBEDTLS_PSA_CRYPTO_LEGACY_RNG=y`** restores legacy entropy symbols; compile **`modules/lib/hostap/port/mbedtls/removed/ecdh.c`** into the **app** with **`-DTF_PSA_CRYPTO_CONFIG_CHECK_BYPASS -DMBEDTLS_ECDH_C`** (same as **`zephyr/modules/mbedtls/legacy_support.cmake`**).

**HAL blobs:** If CMake reports missing **`libble_app.a`**, run **`west blobs fetch hal_espressif`** from the West topdir.

### ESP32 Wi‑Fi APSTA prescan crash — EXCCAUSE 20 / PC 0 in `wifi` thread (2026-04-09)

**Symptom:** Fatal exception a few seconds after **`WiFi active scan started on SAP net_if`** (prescan after SoftAP up). **`wifi`** thread, **EXCCAUSE 20** (instruction fetch prohibited), **PC 0**.

**Root cause:** With **`CONFIG_ESP32_WIFI_AP_STA_MODE`**, **`esp32_wifi_scan()`** stores **`scan_cb`** on the **SoftAP** device runtime (**`esp32_ap_sta_data`**, DT inst 1). **`scan_done_handler()`** ( **`WIFI_EVENT_SCAN_DONE`** ) always invoked **`esp32_data.scan_cb`** and **`esp32_wifi_iface`** (STA). After a SAP scan, **`esp32_data.scan_cb`** is **NULL**; the handler still called it at end-of-scan → jump to address 0.

**Fix:** In **`zephyr/drivers/wifi/esp32/src/esp_wifi_drv.c`**, **`scan_done_handler()`** picks **`scan_data` / `scan_iface`** from whichever runtime holds a non-NULL **`scan_cb`**, uses them for per-AP and completion callbacks, and only invokes the terminal **`scan_cb(..., NULL)`** if non-NULL. Patch file for other trees: **`references/patches/esp32-wifi-drv-scan-done-apsta.patch`**.

### SoftAP DHCP + DNS but no HTTP / PoP — idle on `:80` (2026-04-09)

**Symptom:** Phone gets a lease and many **DNS RX** lines; **`HTTP: idle on :80 (no TCP accept yet)`** persists — no **`POST /prov-session`**, so proof-of-possession never runs.

**Likely causes:** (1) Android marks the network “no internet” and keeps app traffic on cellular until captive checks pass; (2) with **APSTA**, **`bind(INADDR_ANY)`** on TCP :80 may not match how the offload stack delivers packets to the SoftAP address. Bind the provisioning HTTP socket to the SoftAP address (**`192.168.4.1`**) first.

**Fix (app `esp_prov_run.c`):** Bind the HTTP listen socket to **`192.168.4.1`** first, fall back to **`INADDR_ANY`** if bind fails. Treat **`GET /`** (and **`GET /?…`**) as captive **204**. Extend captive path substrings (**`connectivitycheck`**, **`gstatic`**, **`msftconnecttest`**, etc.). Log DNS **qname** so logs show whether **`connectivitycheck.gstatic.com`** (or Private DNS bypass) is in play.

**Follow-up (still no TCP on :80 while DNS OK):** With **APSTA**, TCP to **`192.168.4.1:80`** can be routed to the **STA** `net_if` when using **`INADDR_ANY`** / default context — **`zsock_setsockopt(..., ZSOCK_SO_BINDTODEVICE, &ifr)`** on HTTP, DNS, and a **`:443`** “TLS probe” listen (accept + close; no TLS stack) after **`bind()`** to the SoftAP **netdev** name. Logs **`TCP accept on :443`** confirm HTTPS-only captive probes; **`HTTP TCP peer`** on **:80** should follow once routing is correct.

**SO_BINDTODEVICE errno=2:** Passing **`net_if_get_device()->name`** (devicetree label, e.g. **`wifi_ap`**) is wrong — **`device_get_binding("wifi_ap")`** fails → **ENOENT**. Use **`net_if_get_name(s_ap, …)`** (e.g. **`wlan1`**) with **`CONFIG_NET_INTERFACE_NAME=y`**. **`esp32_wifi_adapter: memory allocation failed`** under HTTPS/DNS load: align **`CONFIG_HEAP_MEM_POOL_SIZE`** with the Kconfig **`HEAP_MEM_POOL_ADD_SIZE_*`** sum (see **findings digest**; app uses **80896** on current board + options).

### Zephyr DHCP option 114 (RFC 8910 captive portal URI) for SoftAP HTTP :80 (2026-04-09)

**Context:** RFC 8910 defines DHCP option **114** for a captive portal URI, and ESP-IDF **lwIP** **`dhcpserver.c`** supports **`DHCP_OPTION_CAPTIVEPORTAL_URI`**. Upstream Zephyr **`net_dhcpv4_server`** had no option **114**, so Android was not steered to **HTTP :80** for captive checks (only **HTTPS :443** to poisoned DNS names).

**Fix (current model):** Upstream Zephyr **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL`** (+ optional **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL_URI`**). When enabled and the URI string is **empty**, the URI is **`http://<ctx->server_addr>/generate_204`**. App **`prj.conf`:** **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL=y`** (no URI override — default runtime URI). Pin a Zephyr revision that includes the feature; no local patch in this repo.

**Verify:** **`west build`** must use the patched Zephyr tree from the active West workspace. A checkout **without** this patch has **no** opt **114** in **`dhcpv4_server.c`**. **`build/zephyr/.config`** should contain **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL=y`** (and empty **`CAPTIVE_PORTAL_URI`** for our default). At **`LOG_DBG`**, **`enable_dhcp_and_ip()`** logs opt **114** (override text or **auto** hint). Android may still prefer **HTTPS** probes first; opt **114** does not force **:80** on all OS versions.

### SoftAP “packet” visibility (app socket layer) (2026-04-09)

**Context:** Full **Wi‑Fi / Ethernet** capture on ESP32+Zephyr needs **`NET_CAPTURE`** + IPIP export or an external sniffer — not wired in this app.

**App aid:** **`CONFIG_ESP_PROV_SOFTAP_NET_HEX=y`** (requires **`CONFIG_ESP_PROV_DEVELOPER_TRANSPORT=y`**) — **`prov_net_hexdump()`** logs every **DNS UDP** RX/TX byte; **`zsock_recv(..., ZSOCK_MSG_PEEK)`** logs first bytes on accepted **TCP :80** and **:443** without consuming HTTP/TLS data. Board fragment still enables it for bring-up; disable when done. DHCP stays invisible unless Zephyr server logs are raised.

**Update (2026-04-10):** **`http_log_hex()`** (SoftAP HTTP body preview) is gated by the same Kconfig as **`esp_prov_trace_*`** (PDU tier). BLE logs once that MSG_PEEK/DNS taps are SoftAP-only when developer transport is on.

### Android SoftAP log: only :443 + DNS, no :80 (2026-04-09)

**Symptom:** After DHCP/DNS hijack, many **`TCP accept on :443`** with **`16 03 01`…** (TLS ClientHello) and **SNI `www.google.com`** in extensions; **no** **`TCP:80`** / HTTP request lines.

**Interpretation:** Stock captive detection resolves **`www.google.com`** / **`connectivitycheck.gstatic.com`** to the AP (**poisoned DNS**), then opens **HTTPS** to those names. That hits **:443** on the ESP; there is **no** requirement that the phone opens **plain HTTP** to **`192.168.4.1`** unless the OS shows the sign-in page (DHCP opt **114** helps but is not always enough). **Espressif PoP** still expects **`http://192.168.4.1/...`** — use the app or manual HTTP.

**Misleading log:** **`HTTP: idle — no TCP accept on :80 or :443`** meant “no new connection in ~10s” (poll idle), not “lifetime zero accepts”; message updated in **`esp_prov_run.c`**.

### SoftAP: end-to-end path to PoP (proto-ver → `/prov-session`) — working recipe (2026-04-10)

**Goal:** Phone reaches **`POST /proto-ver`** then **`POST /prov-session`** (sec1 proof-of-possession) on **HTTP :80** to **`192.168.4.1`**, matching the Espressif provisioning client/protocol expectations.

**Stack / config (checklist):**

1. **Zephyr tree:** active West workspace's **`zephyr/`** checkout with **DHCP option 114** patch ( **`dhcpv4_encode_captive_portal_uri_option()`** in Offer + ACK ). **`prj.conf`:** **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL=y`** (optional **`CAPTIVE_PORTAL_URI`** override; we leave it unset for **runtime `http://<server>/generate_204`**). At **`LOG_DBG`**, **`DHCP Offer/ACK include opt114 (RFC8910): …`** (override or **auto** line).
2. **DHCP:** **`CONFIG_NET_DHCPV4_SERVER_ICMP_PROBE_TIMEOUT=0`** (ESP32 SoftAP ICMP-before-Offer often breaks Discover).
3. **DNS:** **`CONFIG_NET_DHCPV4_SERVER_OPTION_DNS_ADDRESS="192.168.4.1"`** + app **UDP :53** poisoned resolver (every **A** → **`192.168.4.1`**).
4. **SoftAP HTTP/DNS routing (APSTA):** **`CONFIG_NET_INTERFACE_NAME=y`**, bind listeners to **`192.168.4.1`**, **`SO_BINDTODEVICE`** with **`net_if_get_name(s_ap, …)`** (e.g. **`wlan1`**, not **`wifi_ap`**).
5. **Captive:** **`GET /generate_204`** (and related paths) → **204**; optional **:443** accept + close for TLS probes (no TLS stack).
6. **Wi‑Fi:** Prescan after AP up ( **`esp_prov_shared_prescan_after_ap()`** ) + **APSTA scan_cb** fix in **`esp_wifi_drv.c`** ( **`references/patches/esp32-wifi-drv-scan-done-apsta.patch`** ).

**Behaviour:** Android may still open many **HTTPS :443** connections to poisoned names before or alongside the Espressif app opening **plain HTTP**. That is normal; **opt 114** helps but does not remove **:443** probes.

### PoP “wrong password” on SoftAP — not the same mechanism as BLE (2026-04-10)

**Symptom:** Espressif app reaches **PoP** / **`/prov-session`** but reports **incorrect proof-of-possession** (or handshake never completes), while **`POST /proto-ver`** succeeded.

**BLE (already documented):** **`BT RX WQ`** stack (**`CONFIG_BT_RX_STACK_SIZE`**) was too small for **`esp_prov_sec1_process_session()`** (mbedTLS ECDH) inside **`prov_write_ep()`** → stack smash → bogus failures or crashes — see **EXCCAUSE 28 in `__l_vfprintf` on thread BT RX WQ** above.

**SoftAP HTTP (this log):** **`prov-http`** uses **`CONFIG_ESP_PROV_HTTP_WORKER_STACK_SIZE`** (e.g. **12 KiB**) — same **sec1** code, **not** the BLE 1200-byte WQ issue. New failure mode: **`<err> net_conn: Not enough connection contexts. Consider increasing CONFIG_NET_MAX_CONN`** and **`net_tcp: Cannot allocate a new TCP connection`** during **bursts of captive :443** (and parallel DNS). Default **`CONFIG_NET_MAX_CONN`** is **4** (or **8** with some IPv4/IPv6 combos) — too low for many simultaneous TCP states. Exhaustion can **drop or stall** provisioning TCP, so the app may show a **generic PoP error** even when the typed password matches **`ESP_PROV_DEFAULT_POP`** (**`abcd1234`** in **`esp_prov.h`**).

**Fix:** Set **`CONFIG_NET_MAX_CONN=24`** (or similar) in **`prj.conf`**. Re-test PoP before chasing sec1 crypto.

**Crypto-side PoP rejection:** **`esp_prov_sec1.c`** logs **`sec1 verifier mismatch`** when AES-CTR check fails (**`-EPERM`** path in **`handle_cmd1`**). If that appears with a **quiet** TCP stack, verify the app PoP string matches the firmware default or your build override.

### Preemptive `esp_prov_cancel()` (SoftAP idle after captive 204) (2026-04-10)

**Symptom:** User presses **cancel** during provisioning (e.g. after **`GET /generate_204`**, phone keeps **HTTP keep-alive** open); device does not exit provisioning promptly or appears to ignore the button.

**Root cause:** **`esp_prov_cancel()`** only did **`k_work_submit(&prov_abort_net_work)`**. **`zsock_shutdown()`** on listen / client / DNS therefore ran **later** on the **system workqueue**, after other ready threads — **`prov-http`** could stay blocked in **`zsock_poll(500ms)`** or **`read_http_headers`** on the **open** captive TCP until that work ran (cancel was **not** preemptive).

**Fix (preemptive):** Extract **`prov_shutdown_prov_sockets()`** (same fds as **`softap_shutdown_work_fn`**). **`esp_prov_cancel()`** (thread only) calls **`esp_prov_shared_stop_request()`**, then **`prov_shutdown_prov_sockets()`**, then **`k_work_submit(&prov_abort_net_work)`** for **`esp_prov_ble_stop()`**. **`esp_prov_cancel_isr()`** (GPIO ISR / fault): **`esp_prov_shared_stop_request()`** + **`k_work_submit`** only — no **`zsock_*`** in ISR; work item runs **`prov_shutdown_prov_sockets()`** + BLE. **`main.c`:** short-press always **`esp_prov_cancel()`** when provisioning is busy; GPIO IRQ adds **`esp_prov_cancel_isr()`** when **`CONFIG_BUTTONS_IRQ_PROV_CANCEL`** ( **`buttons_provisioning_active_set(true)`** before queueing work — see GPIO IRQ section).

### GPIO IRQ provisioning cancel (`CONFIG_BUTTONS_IRQ_PROV_CANCEL`, default y) (2026-04-10)

**Change:** **`buttons_init()`** enables **`GPIO_INT_EDGE_TO_ACTIVE`** on **sw0** and (if **`!BUTTONS_IGNORE_KEY2`**) **sw1**; **`prov_cancel_gpio_cb`** calls **`esp_prov_cancel_isr()`** when **`s_prov_active`** is set. **`buttons_provisioning_active_set(true)`** runs **before** **`k_work_submit_to_queue(prov_work)`** so IRQ cancel is not ignored during the work-queue delay (race fix). Short press still calls **`esp_prov_cancel()`** (thread, preemptive sockets) in addition to IRQ. Same GPIO controller: one **`gpio_callback`** with pin mask; split controllers: two structs.

### Active HTTP client: shutdown + close + captive HTTP/1.0 `204` (2026-04-10)

**Symptom:** After **`GET /generate_204`**, cancel and session wall-clock timeout seem ineffective; PoP (`/prov-session`) never reached.

**Root cause:** **`zsock_shutdown()`** on the accepted client did not always unblock **`zsock_recv()`** on the ESP32 Wi‑Fi offload path quickly enough — **`prov-http`** stayed in **`read_http_headers()`** until RCVTIMEO or peer activity. A very large session timeout in **`prj.conf`** made wall-clock expiry look “broken” in short tests. Separately, **HTTP/1.1 keep-alive** after captive **204** can leave the phone idle on one TCP while the Espressif app uses another path — less often an issue if the captive socket is closed.

**Fix:** **`prov_shutdown_http_client_socket()`**: **`zsock_shutdown`**, then **`atomic_cas`** to **`-1`** and **`zsock_close`** the stolen fd; accept loop uses **`atomic_set`** so only one path closes.

**Android regression (2026-04):** HTTP/1.1 **`204`** + **`Connection: close`** correlated with captive checks flapping / cellular bypass again. **Captive probes** now use **`HTTP/1.0 204`** + **`Content-Length: 0`** only; extra path substrings **`gen_204`**, **`captiveportal`**, **`networkcheck`**. Preemptive cancel still uses **`prov_shutdown_http_client_socket()`** (not header-dependent).

### `CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC` (replaces `_MS`) (2026-04-10)

**Direction:** Wall-clock limit is **`CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC`** (int **0–32767**): unit is **seconds** (5 → 5s, 32767 → 32767s). **`0`** adds **0** ms to the deadline (cancel on first controller poll). Default **30**. **`prov_controller`** uses **`k_uptime_get() + sec * 1000`**.

---

## Provisioning controller + prov-routine thread (2026-04-08)

**Symptom / context:** Session wall-clock limit and cancel should be decided **outside** the HTTP server thread so a stuck `prov-http` path does not have to self-diagnose.

**Change:** `esp_prov_routine_run()` holds the former body of `esp_prov_run()` without the outer deadline loop; `prov_controller_run_blocking()` (caller thread) creates **`prov-routine`**, joins with `K_NO_WAIT` in a 200 ms loop, and on **`CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC`** calls `esp_prov_cancel()` then returns **`ESP_PROV_ERR_TIMEOUT`**. User cancel still returns **`ESP_PROV_ERR_CANCELLED`**.

**DRAM:** Extra static stack (`CONFIG_ESP_PROV_ROUTINE_STACK_SIZE`, default 12 KiB) plus a smaller provisioning workqueue (4 KiB) overflowed **`dram0_0_seg`** by ~2.3 KiB at one point; trimming **`CONFIG_HEAP_MEM_POOL_SIZE`** below the Kconfig **minimum sum** only triggers a CMake warning and gets overridden — see **findings digest** and **`CONFIG_HEAP_MEM_POOL_SIZE=80896`** in **`prj.conf`**. If Wi-Fi scan **`k_malloc`** fails in dense RF, raise heap or lower routine stack with care vs link map.

### BLE `/prov-scan` AP list — cache before GATT (2026-04-08)

**Context:** BLE provisioning is more reliable when Wi‑Fi scan results are already cached before the central starts polling `/prov-scan`. The GATT path can then answer **`scan_finished=true`** with the cached count immediately, instead of monopolising the shared ESP32-S3 radio during an active BLE connection. ESP-IDF's provisioning manager can start scans from `CmdScanStart` via `wifi_prov_mgr_wifi_scan_start()` (`manager.c`), but this Zephyr + ESP32-S3 bring-up needed the cache-first approach for stability.

**Change (Zephyr app):** After `NET_REQUEST_WIFI_AP_ENABLE` succeeds, **`esp_prov_shared_prescan_after_ap()`** blocks until one SAP `NET_REQUEST_WIFI_SCAN` completes (same workqueue path as on-demand). **`CmdScanStart`** skips a new scan when **`s_scan_prewarmed`** is set. Prescan remains **after** AP up to avoid the historical double-`esp_wifi_start` fault before AP enable.

### Exclusive SoftAP vs BLE transport (2026-04-08)

**Symptom / context:** Hangs or fragile behaviour when Android connected then left; running full SoftAP + BLE protocomm concurrently stressed coexistence.

**Fix:** First **BLE connect** selects BLE → system workqueue tears down **HTTP/DNS sockets only** (do **not** call `wifi_ap_stop()` here — see next bullet). First **real** SoftAP prov HTTP (proto-ver / prov-session / prov-config / prov-scan; **not** captive 204) selects SoftAP → `esp_prov_ble_stop()`. Mutex + `esp_prov_transport_choice()` prevent BLE adv restart when SoftAP won. Slight heap trim (e.g. 18048) if link overflows after code growth.

**BLE + `/prov-scan`:** Scanning on **STA** net_if (`esp_prov_transport_choice() == BLE`) led to **EXCCAUSE 20, PC 0, `wifi` thread** — driver scan_done / `scan_cb` instance mismatch (same class of bug as STA scan before AP up). **Fix:** scan **always** on **SAP**; on BLE-first transport **do not** call **`wifi_ap_stop()`** in `softap_shutdown_work_fn` (only shutdown HTTP/DNS sockets). **`wifi_ap_stop()`** remains at **`esp_prov_routine_run()`** session end. Expect possible **`Failed to send packet`** under coexistence; prefer stability over quiet logs.

### Buttons “stuck” after BLE disconnect / adv restart

**Symptom / cause:** `main` defaulted to **preempt(0)**; BT **host RX** is **coop(8)**. Cooperative threads run before **any** preempt thread when ready, so a burst of BLE work after **disconnect + adv restart** could starve `main` — GPIO poll and cancel never ran.

**Fix:** `CONFIG_MAIN_THREAD_PRIORITY=-9` (= **K_PRIO_COOP(7)** with default `NUM_COOP_PRIORITIES=16`), between **driver RX coop(6)** and **host RX coop(8)**. Plus **80 ms** deferred **`k_work_reschedule`** for BLE adv restart off the disconnect path. If `NUM_COOP_PRIORITIES` is changed from 16, recompute: `-(NUM_COOP - 7)`.

### BLE `/prov-scan` crash log vs binary (2026-04-08)

**Symptom:** Console shows **`WiFi scan: STA iface (BLE transport)`**, **`AP disable result event`** immediately after BLE transport selection, several **`esp32_wifi: Failed to send packet`**, then **`EXCCAUSE 20` / PC 0** in the **`wifi`** thread.

**Interpretation:** That **`WiFi scan: STA iface`** string is **not** present in current `esp_prov_shared.c` (scan is **always** on **`net_if_get_wifi_sap()`**). **`AP disable`** right after BLE select matches an **older** `softap_shutdown_work_fn` that still called **`wifi_ap_stop()`**. Conclusion: **stale flash** or **`west build` without `-p always`** after those fixes — **`west build -p always; west flash`** aligns the image. After update, expect log line **`WiFi active scan started on SAP net_if`** and **no** mid-session **`AP disable`** from BLE selection.

**Driver note (Zephyr):** With **APSTA**, the failure mode was **`scan_cb`** on **SAP** runtime vs **`scan_done_handler`** using **STA** only — fixed 2026-04-09 (**`esp32-wifi-drv-scan-done-apsta.patch`** / `scan_done_handler` uses the iface that owns **`scan_cb`**).

---

## West and workspace

### `wifi_apsta_mode` sample as a standalone repro app (no Zephyr tree edits)

**Context:** Compare SoftAP + DHCP behaviour with upstream `samples/net/wifi/apsta_mode` without patching Zephyr or passing `EXTRA_CONF_FILE` / `DTC_OVERLAY_FILE` on the command line.

**Repro app shape:** copy Zephyr's `samples/net/wifi/apsta_mode` into any scratch directory outside the Zephyr tree, then add `boards/esp32s3_devkitc_procpu.{conf,overlay}` (second `espressif,esp32-wifi` node + `&intc` tweak for S3 DTC). Set default `BOARD` to `esp32s3_devkitc/esp32s3/procpu` in the scratch app's **`CMakeLists.txt`** so `west build` from the app directory works without `-b`. Set **`CONFIG_ESP32_PHY_MAX_TX_POWER=10`** in the scratch app's **`prj.conf`** (Kconfig floor is 10 dBm) so the DevKitC has margin vs brownout / coexistence under load; esp-ble-provisioning matches this.

**Build:**

```powershell
Set-Location <scratch-wifi_apsta_mode-app>
west build
```

**Flash:** `west flash` from that directory after a successful build.

---

### `west: command not found`

**Cause:** The shell cannot find the `west` executable.

**Fix:** Add the Python **Scripts** directory (where `west.exe` is installed) to **PATH**, or activate the virtual environment where you ran `pip install west`.

---

### `FATAL ERROR: local configuration file not found` (or broken `.west`)

**Cause:** There is no valid west workspace next to your tree, or `.west/` was deleted or never created.

**Fix:** From the **parent** of the manifest repository clone:

```powershell
Set-Location <parent-of-app-clone>
west init -l <your-clone-folder-name>
west update
```

Use the same folder name you pass to `west init -l` as your repository directory. See [env_setup.md §2](env_setup.md).

---

### Build fails: Zephyr not found / `find_package(Zephyr)` errors

**Cause:** `ZEPHYR_BASE` is unset and CMake cannot locate Zephyr, or you are not inside a west workspace.

**Fix:** From the west topdir (directory that contains `.west/`), run:

```powershell
west zephyr-export
```

Or set `ZEPHYR_BASE` to your Zephyr clone for that session:

```powershell
$env:ZEPHYR_BASE = "C:\path\to\zephyr"
```

See [Zephyr Application Development](https://docs.zephyrproject.org/latest/develop/application/index.html#application).

---

## Build

### Wrong board / stale `BOARD` after changing defaults

**Cause:** CMake caches `BOARD`. Changing [`CMakeLists.txt`](../CMakeLists.txt) alone does not always reselect the board.

**Fix:** Reconfigure from a clean state:

```powershell
west build -p always .
```

Or remove the `build/` directory and build again.

---

### Toolchain or SDK errors

**Cause:** Zephyr SDK version does not match what your Zephyr revision expects, or the SDK is not registered.

**Fix:** Install the **Zephyr SDK** version called out in the [Getting Started Guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) for your release. Ensure `ZEPHYR_SDK_INSTALL_DIR` (or the documented registration step) is set.

---

### Build path contains spaces

**Cause:** Zephyr does not support build or source paths with spaces.

**Fix:** Move the workspace and app under a path without spaces (for example `<workspace>\zephyrprojects`, not a user profile path containing spaces).

---

### Using a separate Zephyr clone (`ZEPHYR_BASE`) with mismatched modules

**Cause:** Pointing `ZEPHYR_BASE` at a standalone clone while HAL/modules in the west workspace are a different revision.

**Fix:** Keep the Zephyr tree and `west update` modules on the **same revision** when testing. See [README.md § Zephyr upstream clone](../README.md#zephyr-upstream-clone-optional).

---

## Devicetree and overlays

### Hardware changes in overlay not applied

**Cause:** Zephyr prefers **`boards/<board>.overlay`** when it exists. If that file is present, it can become the only auto-selected overlay and **`app.overlay` may not be merged** unless you set `DTC_OVERLAY_FILE`.

**Fix:** This app sets **`DTC_OVERLAY_FILE`** to [`app.overlay`](../app.overlay) in [`CMakeLists.txt`](../CMakeLists.txt) so the application overlay is always used. If you add board-specific files under `boards/`, avoid duplicate `*.overlay` names that match the active board unless you intend them to replace app overlay behavior.

---

## Flash and serial (Espressif / Windows)

### `FATAL ERROR: required program … esptool.py not found` (Windows)

**Cause:** The ESP32 west runner checks the path to `esptool.py` with `shutil.which`. On Windows, **`PATHEXT`** usually does not include **`.PY`**, so `which()` returns nothing even when `modules/hal/espressif/tools/esptool_py/esptool.py` exists.

**Fix (pick one):**

1. **Patch Zephyr** (recommended for upstream): extend `ZephyrBinaryRunner.require()` so an **absolute path to an existing file** is accepted before calling `shutil.which` (see `scripts/west_commands/runners/core.py` in the Zephyr tree).

2. **Environment workaround:** append `.PY` to `PATHEXT` for the session:

   ```powershell
   $env:PATHEXT = $env:PATHEXT + ';.PY'
   west flash
   ```

   Or add `;.PY` permanently under **System Properties → Environment Variables → PATHEXT**.

---

### Wrong serial port or `COM` access denied

**Cause:** Another program holds the port, or the default port is not your ESP32 USB serial.

**Fix:** Close serial monitors, Arduino IDE, PuTTY, or other tools using the port. Set the port explicitly if needed:

```powershell
$env:ESPPORT = "COM6"
west flash
```

The runner may also honor **`ESPTOOL_PORT`** (see Zephyr `esp32` runner). Try another USB cable/port; on restricted systems you may need admin rights or driver fixes.

---

### Flash or USB issues (generic)

**Cause:** Driver, cable, or board not in bootloader/flash mode.

**Fix:** Confirm USB drivers for your board, a data-capable cable, and that `west flash` targets the correct port. Flashing uses **esptool**, independent of firmware UART settings in [`prj.conf`](../prj.conf).

---

## Firmware / console

### No log output on UART after flash

**Cause:** [`prj.conf`](../prj.conf) disables **UART**, **console**, and **LOG** so the app does not rely on serial for bring-up.

**Fix:** This is expected. Use **WS2812** and other I/O for feedback, or re-enable logging in `prj.conf` (e.g. `CONFIG_LOG=y`, `CONFIG_SERIAL=y`, `CONFIG_CONSOLE=y`, `CONFIG_UART_CONSOLE=y`, and `CONFIG_LOG_BACKEND_UART=y` as needed). See [env_setup.md §5](env_setup.md).

---

## Host tools

### Device tree compiler (`dtc`) missing

**Cause:** Windows Zephyr setup without `dtc` on PATH.

**Fix:** Install a **dtc** build as required by [Zephyr Getting Started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) for Windows (e.g. packaged build or MSYS2), and ensure it is on **PATH** so CMake reports `Found Dtc`.

---

## Application (DualKey)

### ESP32-S3 DevKitC — Wi-Fi PHY TX power cap (hangs; easy to blame software)

**Symptom:** The board **locked up**, **reset**, or showed **erratic Wi‑Fi / coexistence** behaviour (including time lost chasing “driver” or “blob” issues). Under USB power this often felt like a **random hang** during bring-up, scan, or SoftAP.

**Root cause:** **Supply and peak current**, not logic bugs by default. On a **DevKitC fed from USB**, the 5 V→3.3 V path and cable may not sustain the **short peaks** when Wi‑Fi transmits at **high TX power** (BLE shares the same 2.4 GHz radio on ESP32, so the stress is real even when “only” Wi‑Fi is active). That can produce **brownout, watchdog resets, or stalls** that look like firmware defects.

**Fix:** Cap Wi‑Fi at PHY init in [`prj.conf`](../prj.conf):

- **`CONFIG_ESP32_PHY_MAX_TX_POWER=10`** — Zephyr SoC Kconfig only allows **10–20** dBm; use the minimum **10 dBm** on marginal USB after EXCCAUSE in `wifi` during SoftAP traffic.

**Update (Zephyr 4.4.0-rc3):** Checked **`zephyr/soc/espressif/common/Kconfig`** — **`ESP32_PHY_MAX_TX_POWER`** is unchanged: **`range 10 20`**, **`default 20`**. No new “lower than 10 dBm” Kconfig in this RC; still cap at **10** in **`prj.conf`** for minimum RF output via OS config.

Scratch / APSTA comparison: carry the **same** option in the standalone `wifi_apsta_mode` repro app so tests match this app’s RF stress.

**Note:** On ESP32-S3, **`CONFIG_BT_CTLR_TX_PWR`** does not apply (Espressif uses **`CONFIG_BT_ESP32`**, not the Zephyr BLE Controller). SoC Kconfig **`CONFIG_ESP32_PHY_MAX_TX_POWER`** drives Wi‑Fi PHY init. For **explicit BLE** caps matching that target (ADV/DEFAULT/SCAN + connection handle 0), the app calls **`esp_ble_tx_power_set()`** from the HAL (`esp_bt.h`) after **`bt_enable()`** — see [`esp_prov_ble.c`](../../zephyr/modules/esp-provisioning/src/esp_prov_ble.c). Power snaps to Espressif’s discrete **3 dB** steps (-24 … +21 dBm). Controller **stack** size: **`CONFIG_ESP32_BT_CONTROLLER_STACK_SIZE`** (`drivers/bluetooth/hci/Kconfig.esp32`).

---

### EXCCAUSE 28 in thread `wifi` during first SoftAP HTTP (DHCP/DNS already OK)

**Symptom (example):** Log shows **DHCP ALLOCATED**, many **DNS RX** lines from `192.168.4.x`, then first **`POST /proto-ver`**; crash **EXCCAUSE 28 (load prohibited)**, **Current thread: `wifi`**.

**Context:** Coexistence + SoftAP + HTTP paths are active; failure may be **memory corruption** (stack/heap), **concurrency**, or **vendor Wi‑Fi task** state—not necessarily application HTTP parsing.

**Mitigations without editing `esp_wifi_drv.c`:** Keep **`CONFIG_STACK_SENTINEL`**, **`CONFIG_STACK_CANARIES`**, **`CONFIG_THREAD_NAME=y`** in [`prj.conf`](../prj.conf). Use **`CONFIG_ESP32_PHY_MAX_TX_POWER=10`** (minimum in Kconfig) if crashes persist after **`POST /proto-ver`** with **`wifi`** thread and power is suspected. Increase **`CONFIG_ESP32_BT_CONTROLLER_STACK_SIZE`** (default 4096) if BLE + SoftAP stress the vendor controller task. Use **addr2line** / gdb on **PC** from the fault dump to see whether the fault is in blob, driver, or net code. Temporarily **skip BLE init** to see if the crash disappears (isolates coexistence).

---

### EXCCAUSE 28 in `__l_vfprintf` on thread **BT RX WQ** (~first BLE activity)

**Symptom:** Log shows truncated line like `esp_prov_ble: BLE p…` then **load prohibited**, **PC in `__l_vfprintf`**, **VADDR 0**, **Current thread: BT RX WQ**.

**Root cause:** With **`CONFIG_BT_RECV_WORKQ_BT`**, Zephyr runs GATT callbacks on the host **RX workqueue**; **`CONFIG_BT_RX_STACK_SIZE` defaults to 1200**. Our **`prov_write_ep()`** uses **`work[512]`** on stack and calls **`esp_prov_sec1_process_session()`**, which pulls in **mbedTLS ECDH (Curve25519)** with large stack use in [`esp_prov_sec1.c`](../../zephyr/modules/esp-provisioning/src/esp_prov_sec1.c). That overflows the 1200-byte stack; the next **`LOG_*`** corrupts **`vfprintf`**’s state (null / bogus `%s`).

**Fix:** Set **`CONFIG_BT_RX_STACK_SIZE=8192`** in [`prj.conf`](../prj.conf) (same order of magnitude as **`CONFIG_ESP32_BT_CONTROLLER_STACK_SIZE`** for the vendor controller task).

**Same fault during a DNS burst (misread as “Wi‑Fi”):** One capture showed **EXCCAUSE 28** in **`__l_vfprintf`**, **`VADDR 0`**, right after many **`DNS RX`** lines while SoftAP + phone were active—but **Current thread: unknown**. That pattern is still **logging/stack corruption**, not `esp_wifi` TX/RX. Heavy DNS is only **coincident** (phone probes after DHCP); the **BT RX WQ** overflow (above) can surface as **`vfprintf`** on whatever runs next, and unnamed threads make the dump look ambiguous. [`esp_prov_run.c`](../../zephyr/modules/esp-provisioning/src/esp_prov_run.c) now sets thread names **`prov-http`** and **`prov-dns`** so the next fault names the real context.

---

### BLE prov-scan: `Failed to send packet` burst when scan starts; first scan “fails” in app

**Symptom:** Right after **`prov-scan`** / **`WiFi scan queued`**, several **`esp32_wifi: Failed to send packet`** lines; Espressif app may show first scan failed (timeout / empty) even though a later status shows APs.

**Context:** `esp32_wifi_scan()` calls **`esp_wifi_start()`** + **`esp_wifi_scan_start()`** while SoftAP + BLE are active. That window contends on **`esp_wifi_internal_tx`** (beacon / coexistence). A **short defer** before **`NET_REQUEST_WIFI_SCAN`** reduces collisions with the preceding ATT exchange.

**Fix (app):** [`esp_prov_shared.c`](../../zephyr/modules/esp-provisioning/src/esp_prov_shared.c) schedules the scan work **280 ms** after **`CmdScanStart`** and, if **`SCAN_DONE`** reports **0 AP(s)**, performs **one** automatic passive rescan after **450 ms** (`s_scan_empty_rescan_budget`). Still uses **`net_if_get_wifi_sap()`** for the driver **`scan_cb`** quirk.

---

### `esp32_wifi: Failed to send packet` right after SoftAP `HTTP TX 200` / `proto-ver`

**Symptom:** Log shows **`POST /proto-ver`**, **`prov pkt #2 http TX 200`**, body preview, then one or two **`esp32_wifi: Failed to send packet`** lines (same ms).

**Meaning:** In Zephyr `drivers/wifi/esp32/src/esp_wifi_drv.c`, `esp32_wifi_send()` returns **-EIO** when **`net_pkt_read`** fails or **`esp_wifi_internal_tx(ifx, …)`** returns non-**`ESP_OK`**. The HTTP layer may already have queued/logged the reply; the failure is **ESP-IDF Wi‑Fi internal TX** (buffers, coexistence with BLE, transient AP load)—not wrong `proto-ver` JSON.

**Mitigation (app Kconfig):** Raise **`CONFIG_ESP32_WIFI_DYNAMIC_TX_BUFFER_NUM`** (e.g. **64**–**96**) in [`prj.conf`](../prj.conf). If drops persist, capture whether the phone still completes provisioning (TCP retry); driver-level tuning is outside the app tree unless you patch Zephyr.

---

### SoftAP: DHCP/DNS OK, `HTTP TCP peer` but app “does not connect” / no `HTTP #1`

**Symptom:** Lease and many **DNS RX** lines from the phone; log shows **`HTTP TCP peer`** then nothing (or **`HTTP: header read`** timeout). The Espressif app may still show failure if **no `POST /proto-ver`** completes.

**Likely causes:** (1) Serial capture stopped while blocked in **`read_http_headers`**—wait for **`HTTP #1:`** or **`HTTP TX 200`**. (2) Phone UI on **BLE** while you expect **SoftAP** (or vice versa): pick **SoftAP** / `PROV_DualKey` Wi‑Fi in the provisioning app. (3) **Android** routing app traffic off the SoftAP despite DNS (rare if DNS hits the device). (4) TCP **Nagle** + tiny buffers delaying the first response—firmware sets **`TCP_NODELAY`** and **`SO_RCVTIMEO` 30s** on the accepted socket after accept.

---

### WiFi long-hold never fires on DevKitC (only BOOT key)

**Cause:** Overlay maps **sw1** to GPIO17. On ESP32-S3-DevKitC bring-up that pin is often **unconnected** (or not the second key) and may read **low**, so the FSM thinks **both** keys are held. Long-hold BOOT is classified as **both-long** (factory reset path), not **key 0 alone** (WiFi provisioning).

**Fix:** `BUTTONS_IGNORE_KEY2` defaults to **1** in [`src/buttons.h`](../src/buttons.h) so key2 is ignored in the gesture FSM. On **M5 DualKey** with two real keys, set it to **0** in that header or use `-DBUTTONS_IGNORE_KEY2=0`.

### Buttons dead / no GPIO events on DevKitC

**Cause:** [`app.overlay`](../app.overlay) put a **gpio-hog** on **`&gpio0` pin 40** for WS2812 power. On ESP32-S3 in Zephyr, **gpio0** only covers **pins 0–31**; **SOC GPIO 40** is on **`&gpio1`** (local pin **8**). Configuring pin 40 on gpio0 is invalid and **gpio_hogs** init can fail (`gpio_pin_configure` error), leaving GPIO in a bad state.

**Fix:** Move the hog to `&gpio1` with `gpios = <8 GPIO_ACTIVE_HIGH>`. Use **`gpio_pin_get_dt()`** for button reads so **ACTIVE_LOW** matches Zephyr’s invert bitmask after `gpio_pin_configure`.

---

### WiFi provisioning entry point

**Design:** `esp_prov_run()` owns neither reboot nor persisted Wi‑Fi storage; it only runs the provisioning transaction and returns a result. **Key 0** long hold is detected in [`src/buttons.c`](../src/buttons.c); `main.c` disables gestures, calls [`dualkey_esp_prov_session_run()`](../src/dualkey_esp_prov_session.c) (module logs use **`esp_prov_session`**), then `buttons_resync()`. **Stub:** `esp_prov_run` in `esp_prov_stub.c` returns `ESP_PROV_ERR_NOT_IMPLEMENTED` until transports are linked.

---

## BLE Provisioning — bring-up log

### Phone drops BLE link immediately after connect (`reason=0x13`)

**Symptom:** `"BLE LINK up"` appears in console, then the phone disconnects without any GATT exchange.

**Cause:** The original GATT service defined characteristics with only `READ | WRITE` properties and no CCCDs. The Espressif Provisioning app expects to subscribe to notifications (`CCCD = 0x0001`) before exchanging data. Writing to non-existent CCCDs silently failed; the phone timed out and disconnected.

**Fix (`esp_prov_ble.c`):**
- Added `BT_GATT_CHRC_NOTIFY` to all four characteristics.
- Added `BT_GATT_CCC` descriptor after each characteristic value attribute.
- Added `BT_GATT_DESCRIPTOR(BT_UUID_GATT_CUD, …)` (User Description 0x2901) so the app can discover endpoint names (`prov-scan`, `prov-session`, `prov-config`, `proto-ver`).
- `prov_write_ep` now calls `bt_gatt_notify()` after building the response instead of storing it for a future read.

---

### Session handshake fails: `BT_ATT_ERR_VALUE_NOT_ALLOWED` on first SEC1 write

**Symptom:** Pkt `#3 ble/ff51-sess RX` processed, then endpoint handler returns `VALUE_NOT_ALLOWED`.

**Cause:** Proto3 does not encode fields whose value equals the type's default (0). `Session_Command0 = 0` was never present on the wire, so `esp_prov_pb_parse_session_request` never found field 1 (`msg`) and returned `-1`.

**Fix (`esp_prov_pb.c`):** When field 1 is absent, infer `msg` from whichever `oneof` payload field is present (`msg = found_field − 20`). Applied the same inference to `esp_prov_pb_parse_scan_msg_type` and `esp_prov_pb_parse_wifi_config` (`TypeCmdScanStart = 0`, `TypeCmdGetStatus = 0`).

---

### WiFi scan list empty

**Symptom:** SEC1 handshake completes, scan screen shown, list stays empty.

**Cause:** `esp_prov_shared_dispatch_scan` returned a hard-coded count of 0 and never started an actual scan.

**Fix (`esp_prov_shared.c` + `esp_prov_pb.c` + `esp_prov_pb.h`):**
- Added `scan_event_cb` registered via `net_mgmt_add_event_callback` to collect `NET_EVENT_WIFI_SCAN_RESULT` entries into `scan_cache[]` and set `scan_finished` on `NET_EVENT_WIFI_SCAN_DONE`.
- `dispatch_scan` now drives the three-phase protocol: `CmdScanStart` → trigger scan; `CmdScanStatus` → return live `{count, finished}` flags; `CmdScanResult` → return paginated `scan_cache` entries.
- Implemented `esp_prov_pb_build_scan_resp_status` and `esp_prov_pb_build_scan_resp_result` (with correct sign-extended RSSI varint encoding).
- Fixed compile error: `WIFI_SECURITY_TYPE_WPA_AUTO` → `WIFI_SECURITY_TYPE_SAE_AUTO`.

---

### BLE hang after CmdScanStart — phone's follow-up writes never arrive

**Symptom:** Pkt #9 `ble/ff50-scan RX` (CmdScanStart) received, `RespScanStart` built, phone reads it (pkt #11). After that: silence. Four consecutive `esp32_wifi: Failed to send packet` errors appear at the moment the scan starts.

**Cause (two cooperating problems):**

1. **`net_mgmt(NET_REQUEST_WIFI_SCAN)` was called from within the BT workqueue** (the GATT write handler). Even though the call itself returned quickly, it triggered the ESP32 WiFi radio into an active scan. Active scan blasts probe requests on every channel, saturating the shared radio and starving the BLE connection of air time.

2. **Active scan (the default) is maximally disruptive to BLE coexistence.** The ESP32S3 has one 2.4 GHz radio for both WiFi and BLE. During active scan, the radio hops channels continuously. The phone's `CmdScanStatus` ATT Write requests are dropped at the radio level; our BT workqueue never sees them, making the provisioning appear hung. The `"Failed to send packet"` errors are the SoftAP AP interface failing to transmit while the radio is busy scanning.

**Fix (`esp_prov_shared.c`):**
- Introduced `static struct k_work s_scan_work` and `scan_work_fn`. The actual `net_mgmt(NET_REQUEST_WIFI_SCAN)` call is now submitted to the **system workqueue** via `k_work_submit(&s_scan_work)`. The BT workqueue returns from the write handler immediately, stays fully responsive to the phone's next ATT write.
- Switched to **passive scan** (`WIFI_SCAN_TYPE_PASSIVE`, 80 ms dwell): the radio only *listens* on each channel instead of sending probe requests. This is far less disruptive to BLE coexistence while still discovering all broadcasting APs.
- Added a **25-second scan timeout** (`k_work_delayable s_scan_timeout_work`): if the `NET_EVENT_WIFI_SCAN_DONE` event is missed due to radio contention, `scan_finished` is forced to `1` so the phone receives a final `RespScanStatus` and can proceed.

**Fix (`esp_prov_ble.c`):**
- The `bt_gatt_notify()` return value is now checked. If it returns `-EINVAL` (phone did not subscribe to CCCD), the trace label becomes `RSP-BUFFERED(expect-READ)` instead of the misleading `NOTIFY-TX`. The response is already stored in `rsp_scan / rsp_sess / rsp_cfg`, so the phone's fallback `ATT Read` will return the correct data from `prov_read_ep`.

**Note:** The phone in this session never subscribed to CCCDs (no `CCCD = 0x0001` writes observed). It uses the classic write+read pattern throughout, which works because every write handler updates the `rsp_xxx` buffer before returning.

---

### BLE drops after scan — wrong field ordering + scan during BLE (architectural error)

**Symptom:** Scan finds 5 APs, phone gets `{finished=false, count=0}` on the one CmdScanStatus poll that gets through, then the BLE link drops ~5 s later (scan finishes but phone is already gone). Phone shows empty AP list.

**Root cause (two problems):**

1. **Wrong Protobuf field ordering in `RespScanStatus`.** The previous "fix" placed `scan_finished` at field 2 and `result_count` at field 3. The phone app expects **field 1 = scan_finished, field 2 = result_count** (no `Status` field at position 1).

2. **Wrong architecture: WiFi scan ran during an active BLE connection.** Even with passive scan, the ESP32-S3 ignores the `dwell_time_passive` hint and uses its ~360 ms default per channel. With 14 channels that is ~5 s of radio monopolisation. During that window the phone sends 4–5 more `CmdScanStatus` ATT writes, but all are dropped by the shared radio. After its internal timeout (~5 s) the phone disconnects and shows an empty list. The stable contract is: populate a scan cache before BLE accepts the central, then answer scan-status reads immediately with `{finished=true, count=N}`.

**Fix:**

- **`esp_prov_pb.c` `esp_prov_pb_build_scan_resp_status`:** Reverted to always encode field 1 = `scan_finished`, field 2 = `result_count` (both always present; proto3 treats 0-values as absent/default, which is the correct "not done yet" state).

- **`esp_prov_shared.c`:** Added `esp_prov_shared_prescan()`: calls the existing `scan_work_fn` via the dedicated workqueue and then **blocks** (with 27 s timeout) until `scan_finished == 1`. Refactored `scan_start()` to call a shared `scan_wq_ensure_started()` helper and to short-circuit immediately if pre-scan already ran.

- **`esp_prov_run.c`:** Added `esp_prov_shared_prescan()` call right after `SoftAP` comes up, before the HTTP thread and BLE advertising start. Startup is ~5–10 s longer, but by the time the phone connects over BLE the scan cache is populated and all `CmdScanStatus` responses return `{finished=true, count=N}` without any further WiFi radio activity.

---

### SoftAP provisioning — Android routes traffic through cellular

**Symptom:** Phone connects to the `PROV_DualKey` SoftAP and gets a DHCP lease, but the HTTP provisioning protocol never starts — zero `[prov-c]` packets appear in the console log. The provisioning app times out and shows "device not responding". Android silently drops the WiFi a few seconds later.

**Root cause:** Android evaluates every new WiFi association by probing `connectivitycheck.gstatic.com`. On an isolated SoftAP that name cannot be resolved, so Android marks the network "no internet" and silently routes **all** app traffic through cellular. The provisioning app's HTTP requests to `192.168.4.1` are sent over LTE, never reach the ESP32.

The compatible SoftAP path needs three cooperating mechanisms:

1. **DHCP option 6 (DNS server)** — advertise **`192.168.4.1`** so Android knows to ask the device for DNS resolution.
2. **Minimal DNS server on UDP:53** — respond to every A-record query with **`192.168.4.1`**, so `connectivitycheck.gstatic.com` resolves to the device.
3. **HTTP 204 for captive-portal probes** — return **`HTTP/1.0 204 No Content`** for `/generate_204`, `/hotspot-detect`, `/ncsi.txt`, etc. Android's connectivity test succeeds → network marked "has internet" → all traffic stays on WiFi.

**Fix:**

- **`prj.conf`:** Added `CONFIG_NET_DHCPV4_SERVER_OPTION_DNS_ADDRESS="192.168.4.1"` — Zephyr's built-in DHCP server encodes option 6 automatically when this Kconfig string is set.
- **`esp_prov_run.c`:** Added `dns_server_thread` (UDP:53, 2 KB stack) — minimal DNS responder that returns an A-record pointing to `192.168.4.1` for every query. Added captive-check handler in `http_handle_client` that returns `HTTP/1.0 204 No Content` for Android/iOS/Windows connectivity-probe paths. DNS thread is started alongside the HTTP thread and joined at teardown.

---

### SoftAP: AP-STA joined but no DHCP — ESP32 WiFi driver never registered AP RX until *after* first STA event

**Symptom:** Log shows `AP-STA joined` but no `net_dhcpv4_server` activity, no DNS/HTTP from the phone. Not explained by ICMP probe alone (`CONFIG_NET_DHCPV4_SERVER_ICMP_PROBE_TIMEOUT=0` already set).

**Root cause (code in tree):** In `zephyr/drivers/wifi/esp32/src/esp_wifi_drv.c`, with `CONFIG_ESP32_WIFI_AP_STA_MODE`, `esp_wifi_internal_reg_rxcb(WIFI_IF_AP, wifi_esp32_ap_iface_rx)` was called only inside `esp_wifi_handle_ap_connect_event`, and only when `ap_connection_cnt` went from 0 → 1. Until that moment **no SoftAP frames were delivered into the Zephyr stack**. DHCP Discover is often sent immediately after association; it can arrive **before** the STACONNECTED path finishes or in the same race window, so the stack never sees UDP/67 and the DHCP server never logs.

**Fix:** For `CONFIG_ESP32_WIFI_AP_STA_MODE`, register `wifi_esp32_ap_iface_rx` on `WIFI_EVENT_AP_START` and unregister on `WIFI_EVENT_AP_STOP`. Remove register/unregister from STA connect/disconnect (keep `ap_connection_cnt` for bookkeeping only in AP_STA mode).

**Note:** This is a Zephyr driver change in the active **`zephyr/`** checkout; upstream or a `west` patch should carry the same diff for upgrades.

---

### SoftAP: phone associates but no IP / no HTTP — DHCP ICMP probe

**Symptom:** Log shows `AP-STA joined` (L2 OK) but the phone never completes provisioning; no `[prov-c]` HTTP traffic. Optional: Zephyr log `Failed to send ICMP probe` from `net_dhcpv4_server` (easy to miss among other errors).

**Root cause:** Zephyr’s DHCPv4 server defaults to `CONFIG_NET_DHCPV4_SERVER_ICMP_PROBE_TIMEOUT=1000`. On a new Discover it sends an ICMP echo to the candidate lease IP before sending **Offer**. On ESP32 SoftAP that ICMP send often fails; `dhcpv4_handle_discover` then **returns without sending Offer** (waits for client to retry, but the slot is not reserved correctly in the failure path). The client stays in DHCP limbo.

**Fix:** Set `CONFIG_NET_DHCPV4_SERVER_ICMP_PROBE_TIMEOUT=0` in `prj.conf` to disable probing; Discover goes straight to Offer/ACK (normal for small isolated SoftAPs).

**See also:** the following section *SoftAP DHCP debugging — traces* (enable logs, grep `DHCP server`, optional `CONFIG_NET_DHCPV4_SERVER_LOG_LEVEL_DBG`).

---

### SoftAP DHCP debugging — traces (Zephyr server + app lease dumps)

**Context:** When the phone shows “could not get IP” or provisioning never starts, you need to see whether DHCP is failing at L2, RX (Discover never reaches Zephyr), TX (Offer/ACK not sent), or the ICMP-probe path (see entry above).

**Two layers (use both when digging in):**

1. **Zephyr DHCPv4 server subsystem** — set [`prj.conf`](../prj.conf) `CONFIG_NET_DHCPV4_SERVER_LOG_LEVEL_DBG=y`. That turns on **`LOG_DBG` inside `net_dhcpv4_server`** (packet handling, options, probes). No app code change. Noisy; turn off after debugging.

2. **Application lease snapshots** — in [`modules/esp-provisioning/src/esp_prov_run.c`](../../zephyr/modules/esp-provisioning/src/esp_prov_run.c), `prov_log_dhcp_leases()` walks the lease table with `net_dhcpv4_server_foreach_lease(s_ap, dhcp_lease_trace_cb, …)` on L2 join, ~0.8 s and ~2.5 s later, and on disconnect. Grep the console for **`DHCP server`** (our `LOG_INF` prefix): uptime, slot state (RESERVED / ALLOCATED), **IPv4 offered**, client id (Ethernet **MAC** when decodable), and an explicit **`assigned … (fully bound)`** line when the lease is ALLOCATED.

**Enable / level:**

- Baseline: [`prj.conf`](../prj.conf) already uses `CONFIG_LOG=y`, `CONFIG_LOG_MODE_IMMEDIATE=y`, and UART/USB console — good for ordered logs.
- Our lease lines use **`LOG_DBG`** under module `prov_softap` (`CONFIG_DUALKEY_LOG_LEVEL_PROVISIONING` and `CONFIG_LOG_MAX_LEVEL` must allow DBG to see them).
- Optional per-module: `CONFIG_LOG_MODULE_LEVEL` for `prov_softap` if you need DBG only there.
- `CONFIG_ESP_PROV_APP_TRACE` does **not** control DHCP lease dumps; it only adds optional HTTP hex tracing.

**What each message means:**

| Log pattern | Interpretation |
|-------------|----------------|
| `DHCP server: Wi-Fi client associated (L2); waiting for Discover/Request` | 802.11 association OK; if nothing follows, DHCP UDP is not reaching the stack (driver RX timing, wrong iface, or firewall). |
| `DHCP server [+… ms] slot: RESERVED … IPv4 …` | Server saw Discover and sent Offer; waiting for Request/ACK. |
| `DHCP server: assigned … (fully bound)` / slot **ALLOCATED** | Client has a lease; IPv4 shown is what we offered. |
| Snapshot: **no active lease slots yet** right after L2 | No Discover processed yet (or very early). |
| **no ALLOCATED lease yet** after delayed snapshots (~0.8 s and ~2.5 s) | Stuck before bind: no Discover, Offer not ACK’d, or Offer TX failed (`esp32_wifi: Failed to send packet`). |

**Related Kconfig:** `CONFIG_NET_DHCPV4_SERVER_ICMP_PROBE_TIMEOUT=0` (see previous entry). Pool base and size: **`CONFIG_ESP_PROV_SOFTAP_DHCP_POOL_BASE`** / **`CONFIG_NET_DHCPV4_SERVER_ADDR_COUNT`**; DHCP options 6 + 114: **`CONFIG_NET_DHCPV4_SERVER_OPTION_*`** in **`prj.conf`**.

---

### ESP32 Zephyr Wi-Fi APSTA: scratch sample repro + driver fix (DHCP / `Failed to send packet`)

**Date:** 2026-04-08

**Symptom:** Standalone `wifi_apsta_mode` repro app on ESP32-S3 DevKitC (with `CONFIG_ESP32_PHY_MAX_TX_POWER=10` or `11`): phone associates to `ESP32-AP` but does not get an IPv4; console shows repeated `esp32_wifi: Failed to send packet`. Same behaviour as esp-ble-provisioning SoftAP — **rules out provisioning app logic** as the root cause.

**Root cause (bugs in `zephyr/drivers/wifi/esp32/src/esp_wifi_drv.c`, APSTA only):**

1. **AP RX:** `esp_wifi_internal_reg_rxcb(WIFI_IF_AP, …)` ran only inside `esp_wifi_handle_ap_connect_event` on the first `WIFI_EVENT_AP_STACONNECTED`. DHCP Discover can arrive immediately after 802.11 association, before that path completes, so the stack often never saw UDP/67.

2. **AP TX:** `esp32_wifi_send()` used `data->state == ESP32_AP_CONNECTED` to pick `ESP_IF_WIFI_AP` vs `ESP_IF_WIFI_STA`. In APSTA mode the **SAP** `net_if` uses `esp32_data` (first DT instance), but **`WIFI_EVENT_AP_*` had been updating `esp32_ap_sta_data.state`**. The SAP device’s `state` therefore stayed in STA-related values, so DHCP replies went out **`ESP_IF_WIFI_STA`** and `esp_wifi_internal_tx` failed.

3. **STA vs SAP state on wrong `esp32_wifi_runtime`:** `WIFI_EVENT_STA_*` updated **`esp32_data`**, while `esp32_wifi_connect()` runs on the STA `net_if` and reads **`dev->data` → `esp32_ap_sta_data`**. After `WIFI_EVENT_STA_START`, `esp32_ap_sta_data.state` was never `ESP32_STA_STARTED`, so `esp32_wifi_connect()` hit **“Wi‑Fi not in station mode”** and returned **after** a second **`esp_wifi_start()`** — the same class of radio restart that hides the SoftAP SSID (see `apsta_mode` calling `connect_to_wifi()` right after AP enable).

**Fix (local Zephyr tree):** `ESP32_WIFI_STA_RUNTIME` / `ESP32_WIFI_SAP_RUNTIME` macros: STA events and STA connect/disconnect helpers update `esp32_ap_sta_data` in APSTA mode; AP events update `esp32_data`. Add `iface_is_sap` in `esp32_wifi_init`; `esp32_wifi_send` uses it in APSTA mode. Register AP RX on `WIFI_EVENT_AP_START`, unregister on `WIFI_EVENT_AP_STOP`. Non-APSTA build unchanged (both macros → `&esp32_data`).

**Scratch `prj.conf`:** `CONFIG_SYSTEM_WORKQUEUE_STACK_SIZE=4096` added so AP_START / IPv6 on sysworkq does not overflow (matches main app).

**Carry forward:** Submit upstream or keep a `west`/patch file so updates do not drop the diff.

**Verified (2026-04-08):** After the full driver fix set (SAP/STA state on correct `esp32_wifi_runtime`, `iface_is_sap` TX, AP RX on `AP_START`, scratch `CONFIG_SYSTEM_WORKQUEUE_STACK_SIZE=4096`), the standalone `wifi_apsta_mode` repro app shows **ESP32-AP** and behaviour matches expectations; provisioning app path unblocked as well.

---

### EXCCAUSE 28 after prescan — SAP interface IPv4 config wiped by STA scan

**Symptom:** After `esp_prov_shared_prescan()` completes successfully (5 APs found), the system crashes with `EXCCAUSE 28 (load prohibited) VADDR 0x13` inside `enable_dhcp_and_ip()` at `net_if_ipv4_set_gw(s_ap, ...)`.

**Root cause:** `s_ap = net_if_get_wifi_sap()` was called **before** the prescan. On the ESP32-S3 the STA and SAP interfaces share internal driver state. Activating STA mode during scan wipes the SAP interface's `config.ip.ipv4` pointer to NULL. `net_if_ipv4_set_gw` then dereferences `NULL->gw` at offset 0x13 → load prohibited.

**Fix:**

- **`esp_prov_run.c`:** Moved `esp_prov_shared_prescan()` **before** `net_if_get_wifi_sap()` and all SAP IP/DHCP setup. The scan no longer stomps on an already-configured interface. Event callback registration also moved to after the prescan.
- **Board conf:** Lowered `CONFIG_ESP32_PHY_MAX_TX_POWER` from 14 to 10 dBm to reduce power draw and RF interference on the shared radio.

---

### Alignment with `samples/net/wifi/apsta_mode`

Zephyr’s reference for ESP32 **AP + STA** is `zephyr/samples/net/wifi/apsta_mode/`.

| Piece | Sample | This app |
|--------|--------|----------|
| Second Wi-Fi node | `boards/*_procpu.overlay` adds `wifi_ap` | Same in `app.overlay` |
| Kconfig | `CONFIG_ESP32_WIFI_AP_STA_MODE`, `CONFIG_WIFI_NM`, `CONFIG_WIFI_NM_MAX_MANAGED_INTERFACES=2`, `CONFIG_ESP32_WIFI_STA_AUTO_DHCPV4` | Same in [`prj.conf`](../prj.conf) |
| `prj.conf` | `NET_CONFIG_AUTO_INIT=n`, `NET_CONNECTION_MANAGER`, DHCP server, `NET_SOCKETS_SERVICE_STACK_SIZE=4096` | Matched (`CONFIG_NET_SOCKETS_SERVICE_STACK_SIZE=4096` added) |
| AP + DHCP order | `enable_dhcpv4_server()` then `NET_REQUEST_WIFI_AP_ENABLE` | Same in `enable_dhcp_and_ip()` + `wifi_ap_start()` |
| Open AP | `psk_length = strlen("")`, `WIFI_SECURITY_TYPE_NONE` | Same (empty `psk` buffer, not `NULL`) |
| Boot order | AP first, then STA connect | **Different:** prescan (STA only) *before* SAP IP/AP so scan does not clobber SAP IPv4 and BLE is not up during scan |

The sample does not run a channel scan before AP; our prescan is an extra step documented in `esp_prov_run.c`.

---

### SoftAP HTTP vs BLE — protocol details that broke the Espressif app

BLE worked; SoftAP showed a generic app error. Differences fixed (see `esp_prov_run.c` / `esp_prov_internal.h`):

- **Path matching:** Request line can be `GET /proto-ver?transport=softap HTTP/1.1`. Exact `strcmp(path+1, "proto-ver")` failed → 404. Now `path_matches()` accepts `?query`.
- **Missing `Content-Length`:** Treated as `clen < 0` → no HTTP response. Empty POST bodies often omit the header; default to `0`.
- **Case-insensitive `Content-Length`:** Some stacks send `content-length:`.
- **`proto-ver` body:** Add `"sec_patch_ver":0` to match ESP-IDF `wifi_provisioning` protocol expectations. Respond with **`Content-Type: application/octet-stream`**, not `application/json`.
- **`/prov-session` errors:** Return the 4-byte Sec0 fallback `10 00 52 00` on parse/handshake issues; sending nothing produced a client error.

---

### Prescan must use `net_if_get_wifi_sap()`, not `net_if_get_wifi_sta()`

**Symptom:** SoftAP SSID never appears on the phone after a successful prescan. No crash, but the AP enable result event is never raised and the net_if stays down.

**Root cause:** With `CONFIG_ESP32_WIFI_AP_STA_MODE` and two `espressif,esp32-wifi` DT instances, the ESP32 Zephyr driver registers DT instance 0 as the SAP interface and instance 1 as the STA interface. `esp32_wifi_scan()` stores `scan_cb` on the `dev->data` of **whichever interface you pass in**. `WIFI_EVENT_SCAN_DONE` always clears and calls `esp32_data.scan_cb` — which is DT instance 0 (SAP). When the prescan was issued on `net_if_get_wifi_sta()`, the callback was stored on the wrong instance; `scan_done_handler` called NULL → fault or silent state corruption that left the AP unable to start.

The `apsta_mode` sample never scans, so it does not hit this.

**Fix (app only, no Zephyr changes):** Issue `NET_REQUEST_WIFI_SCAN` on `net_if_get_wifi_sap()` in `esp_prov_shared.c`'s `scan_work_fn`. The callback storage and the `scan_done_handler` cleanup path now operate on the same instance.

---

### Design direction: provisioning RAM must be dynamically allocated

**Context:** Provisioning is "set and forget" — on a normal production device it runs exactly once and is never invoked again. Any RAM allocated statically for provisioning infrastructure is permanently unavailable to the application.

**Direction:** All significant provisioning allocations shall eventually be heap-allocated at `esp_prov_run()` entry and freed on exit. This includes:

- `scan_cache[]` — currently a `static` BSS array, largest single provisioning item
- Both `esp_prov_sec1_t` contexts (BLE + HTTP) and their embedded mbedTLS key material
- HTTP worker **thread stack** (`K_THREAD_STACK_DEFINE` → `k_thread_stack_alloc` + `k_thread_create`)
- BLE GATT response scratch buffers (`rsp_session`, `rsp_config`, `rsp_scan`)
- Scan workqueue stack

The GATT characteristic table itself must remain registered while BLE is advertising, but the crypto context behind each characteristic can be scoped to the provisioning session lifetime.

Static stack-local buffers inside the HTTP worker function are fine as long as the worker thread stack itself is dynamically allocated and freed.

---

### EXCCAUSE 28 crash: double `esp_wifi_start()` from prescan kills AP start

**Date:** 2026-04-07

**Symptom:** `EXCCAUSE 28 (load prohibited)` at `atomic_get` inside `net_if_flag_is_set` (PC 0x4206ba04, VADDR 0x88004136), always in the "unknown" (WiFi event dispatch) thread, ~4 ms after "AP enable result received". AP never showed up on the phone.

**Root cause:** `esp32_wifi_scan()` in the Zephyr ESP32 WiFi driver **always calls `esp_wifi_start()`** regardless of whether WiFi is already running. Our old prescan code issued `NET_REQUEST_WIFI_SCAN` before enabling the AP, which caused `esp_wifi_start()` to be called once in STA mode. When `esp32_wifi_ap_enable()` then called `esp_wifi_start()` a second time (to start APSTA mode), the WiFi blob **restarted the radio** rather than returning an error. The restart fires `WIFI_EVENT_AP_STOP` and then `WIFI_EVENT_AP_START`. The `AP_START` handler calls `net_eth_carrier_on(iface_ap)`, which calls `net_if_carrier_on()` → `update_operational_state()` → `net_if_is_admin_up()` → `net_if_flag_is_set(iface_ap, ...)`. At this point `iface_ap->if_dev` contains a stale/corrupt pointer (0x88004124 — a load-prohibited address on ESP32-S3), causing EXCCAUSE 28.

The `apsta_mode` sample works because it **never calls `esp_wifi_start()` more than once**: it goes straight from `esp_wifi_init` to `NET_REQUEST_WIFI_AP_ENABLE` with no scan in between.

**Why `iface_ap->if_dev` becomes corrupt:** The STA-mode `esp_wifi_start()` during prescan fired `WIFI_EVENT_STA_START`, which called `net_eth_carrier_on(esp32_wifi_iface)` and triggered full L3 initialization (IPv6 auto-addressing, multicast, `notify_iface_up`). The subsequent APSTA restart put the WiFi internal control-block in a transitional state that made `iface_ap->if_dev` (a compile-time constant pointer in the `net_if` struct) appear invalid to the new event-dispatch call. Exact memory mechanics unclear without JTAG, but the trigger is deterministic: second `esp_wifi_start()` while first is still running.

**Fix (app only, no Zephyr changes):** Remove `esp_prov_shared_prescan()` from `esp_prov_run()`. WiFi is now started exactly once — by `esp32_wifi_ap_enable()` — matching the `apsta_mode` sample. Scan results are delivered on-demand when the phone sends `CmdScanStart` after connecting to the SoftAP, at which point the radio is already up and stable in APSTA mode.

**Files changed:** `modules/esp-provisioning/src/esp_prov_run.c` (removed prescan call + updated comment), `modules/esp-provisioning/src/esp_prov_shared.c` (removed `esp_prov_shared_prescan()` function), `modules/esp-provisioning/src/esp_prov_internal.h` (removed declaration).

---

### EXCCAUSE 2 in `ieee80211_ap_sa_query_timeout` on first SoftAP HTTP (POST /proto-ver)

**Date:** 2026-04-07

**Symptom:** After DHCP + DNS from the phone on `PROV_DualKey`, first HTTP activity (`POST /proto-ver`) coincides with **`EXCCAUSE 2` (instr fetch)** on thread **`wifi`**. Backtrace / register dump points at **`ieee80211_ap_sa_query_timeout`** (802.11w SA Query for SoftAP). PC/VADDR often land in the **`0x3c08xxxx`** range (bogus code pointer).

**Root cause:** In `modules/hal/espressif/zephyr/port/wifi/wifi_init.c`, **`ieee80211_ap_try_sa_query`** and **`ieee80211_ap_sa_query_timeout`** live inside **`#ifndef CONFIG_ESP_WIFI_SOFTAP_SUPPORT`**. When SoftAP is enabled (typical Zephyr + WiFi AP), that whole block is **not compiled**, so these symbols resolve to the **closed Wi-Fi library** path, which can call into a **broken or mismatched** SA Query handler for an open provisioning AP.

**Possible fix (HAL, optional):** Compile **no-op** implementations of both functions **unconditionally** (after the `#endif` that closes `CONFIG_ESP_WIFI_SOFTAP_SUPPORT`), so they override the blob’s weak links. Reference patch: [`patches/hal-espressif-wifi_init-sa-query-stub.patch`](patches/hal-espressif-wifi_init-sa-query-stub.patch). Re-apply after `west update` only if you still hit this fault on a clean HAL tree.

**Files:** `modules/hal/espressif/zephyr/port/wifi/wifi_init.c` (not the Zephyr app tree).

**Follow-up:** On this bring-up, **we did not need to keep a permanent `hal/espressif` change** for a good outcome: the same session progressed once stacks, scan behaviour, and TX buffering were addressed. Treat the HAL stub move as a **last-resort** documented patch, not a standing requirement for every build.

---

### EXCCAUSE 28 in `__l_vfprintf` on thread `prov-dns`

**Date:** 2026-04-07

**Symptom:** `EXCCAUSE 28 (load prohibited)`, PC in **`__l_vfprintf`**, **VADDR 0**, thread **`prov-dns`**. Often after many **`DNS RX from 192.168.4.x`** lines while the phone hammers :53.

**Root cause:** `prj.conf` uses **`CONFIG_LOG_MODE_IMMEDIATE`**, so each **`LOG_INF`** in **`dns_server_thread`** runs formatting in **that thread’s stack**. The DNS thread used **`K_THREAD_STACK_DEFINE(..., 2048)`**; local **`rx`/`tx`** plus **`net_addr_ntop`** plus **`vfprintf`** for the long `"DNS RX from %s len=..."` line overflowed the stack (same class as BT RX WQ + sec1, journal above).

**Fix:** Raise DNS thread stack to **8192** in [`esp_prov_run.c`](../../zephyr/modules/esp-provisioning/src/esp_prov_run.c). Optional: rate-limit or downgrade DNS query logging under load.

**Update:** DNS stack is now **Kconfig** `CONFIG_ESP_PROV_DNS_STACK_SIZE` default **16384**; HTTP worker default **12288**; broader `prj.conf` bumps (main 16k, syswq/net 8k, BT 12k, scan WQ 8k) — see git history / `prj.conf`.

---

### SoftAP prov-scan: empty list + `Failed to send packet` (passive scan under APSTA)

**Symptom:** After `/prov-session`, `/prov-scan` runs; logs show **`esp32_wifi: Failed to send packet`** then **`WiFi passive scan started`**; Espressif app shows **no Wi‑Fi networks** (refresh unchanged).

**Cause:** **Passive** scan only hears beacons. Under **SoftAP + BLE + coexistence**, channel hops and TX contention often yield **zero BSSIDs** even though the scan “completes”. Driver TX errors during that window make it worse.

**Fix (app):** Use **`WIFI_SCAN_TYPE_ACTIVE`** in [`esp_prov_shared.c`](../../zephyr/modules/esp-provisioning/src/esp_prov_shared.c), **longer** start defer (**900 ms**), **two** empty-result retries spaced **800 ms**, **`max_bss_cnt` = cache size**, and raise **`CONFIG_ESP32_WIFI_DYNAMIC_TX_BUFFER_NUM`** to **96** on the S3 board `.conf`.

---

### SoftAP prov-scan: empty list with active scan (Zephyr driver `k_malloc` vs kernel heap)

**Symptom:** `/prov-scan` completes (encrypted **CmdScanStatus** shows **finished**); Espressif app still shows **no networks**. Logs may include **`WiFi scan done: 0 AP(s)`** after retries, or **`esp32_wifi: Failed to malloc buffer to print scan results`** (module `esp32_wifi`, `CONFIG_WIFI_LOG_LEVEL`).

**Root cause:** In Zephyr’s ESP32 Wi-Fi driver (`zephyr/drivers/wifi/esp32/src/esp_wifi_drv.c`), **`scan_done_handler()`** allocates **`aps * sizeof(wifi_ap_record_t)`** with **`k_malloc()`** before copying AP records. With only the default **~8 KiB** system heap (Kconfig **`HEAP_MEM_POOL_ADD_SIZE_*`** sums), **`esp_wifi_scan_get_ap_num()`** can report enough BSSIDs that the allocation **fails**. The handler then skips **`esp_wifi_scan_get_ap_records()`** but still signals **scan complete** → **zero** **`NET_EVENT_WIFI_SCAN_RESULT`** events → empty provisioning list.

**Fix (app):** Raise the kernel heap explicitly in [`prj.conf`](../prj.conf). **`CONFIG_HEAP_MEM_POOL_SIZE`** must be **≥** the Kconfig sum of **`HEAP_MEM_POOL_ADD_SIZE_*`** (e.g. **80896** for **esp32s3_devkitc** + Wi‑Fi + BLE + board add sizes) or CMake warns and forces that sum anyway. Older trims like **20480** were below the sum. Optional upstream improvement (Zephyr): cap allocation at **`params->max_bss_cnt`** or reuse a static buffer — requires a Zephyr tree change.

---

### Prov-scan “refresh” never rescans (empty list forever)

**Symptom:** First scan finishes (sometimes **0 AP(s)**); Espressif app shows an empty network list; **refresh** or another **CmdScanStart** changes nothing. Last log lines are normal small **HTTP TX** bodies (e.g. **8-byte** encrypted **CmdScanStatus** replies).

**Cause:** **`scan_start()`** treated **`scan_finished != 0`** like a completed **pre-scan** to reuse. **Prescan was removed**, so after any finished scan (including **0** results) the next **`CmdScanStart`** returned **early** and **never** cleared the cache or re-queued **`scan_work_fn`** — only **`scan_resp_start`** was sent again.

**Fix:** Drop that early return; every **`CmdScanStart`** cancels pending scan/timeout work, resets **`scan_ap_count` / `scan_finished` / cache**, and schedules a **new** deferred active scan. Also **`k_work_cancel_delayable(&s_scan_timeout_work)`** on restart so a stale timeout cannot fire mid-restart.

---

### Tight thread stacks vs `STACK_SENTINEL` and stack canaries

**Context:** Provisioning uses **`CONFIG_LOG_MODE_IMMEDIATE`**, mbedTLS, sockets, and Wi‑Fi/BLE coexistence — all of which consume **deep** stacks on the threads that run them.

**Why sentinels/canaries are not enough:** **`CONFIG_STACK_SENTINEL`** checks the magic at the **stack bottom** on **context switch**. If overflow is **small** or smashes **above** the sentinel, or the CPU faults **inside** a deep call chain (e.g. **`__l_vfprintf`** with **VADDR 0** — bogus pointer from corruption) **before** the next switch, you get a **CPU exception** with **no** “stack overflow” framing. **`CONFIG_STACK_CANARIES`** only catch returns from functions compiled with **`-fstack-protector`**; a smash that corrupts the **return address** or **jumps into libc** can still fault **first**. **Conclusion:** when stacks are **too tight**, expect **random-looking** `EXCCAUSE 28` / bad PCs — **raise stack sizes** (`prj.conf`, `K_THREAD_STACK_DEFINE`, dedicated workqueues) rather than relying on detection to warn you in time.

---

### Cancel provisioning on short press (key 0)

**Symptom / need:** User should stop an active provisioning session with a **short** press on the provisioning button (BOOT / key 0).

**Cause:** **`esp_prov_run()`** blocked **main**, so **`buttons_poll()`** never ran during a session. The internal **`esp_prov_shared_stop_request()`** path existed for worker threads, but the **top-level wait loop** in **`esp_prov_run()`** only exited on **success** or **session timeout**, not on **stop** — so cancellation would still sit until timeout.

**Fix:** Public **`esp_prov_cancel()`** (sets stop flag). **`esp_prov_run()`** breaks its deadline loop when **`esp_prov_shared_stop_requested()`** and returns **`ESP_PROV_ERR_CANCELLED`**. Provisioning runs on a **dedicated work queue** (12 KiB stack) so main keeps polling; **`BUTTON_EV_PRESS_EDGE_0`** calls **`esp_prov_cancel()`** when **`k_work_busy_get(&prov_work) != 0`**, and **`long_press_btn0`** in the same poll is ignored so the long-hold start does not immediately cancel. **`CONFIG_MAIN_STACK_SIZE`** lowered to **4096** so **DRAM** still fits (extra workqueue stack).

---

### Short-press cancel “dead” before session ready + cooldown (2026-04-14)

**Superseded (2026-05-19):** Module removed **`esp_prov_user_cancel_may_run()`** and **`CONFIG_ESP_PROV_USER_CANCEL_COOLDOWN_MS`**. DualKey cancel is immediate while **`app_provisioning_is_busy()`**; debounce is **`BUTTONS_DEBOUNCE_MS`** only. Historical module gate: module journal *Cancel API*.

### Key press log `key: short press 1key: short press 1` (no newline) (2026-04-15)

**Symptom:** Fast double-tap showed two messages concatenated on the serial console.

**Cause:** **`printk()`** for key lines interleaved with **`CONFIG_LOG_MODE_IMMEDIATE`** (and other **`LOG_*`** / host output) on the same USB console — line boundaries are not reliably preserved for back-to-back **`printk`** calls in one main-loop iteration.

**Fix:** Use **`LOG_INF("key: short press …")`** for **`CONFIG_DUALKEY_LOG_KEY_PRESS`** in **`main.c`** instead of **`printk`**.

### Short press during BT re-pair → LED auto-off logs (2026-04-15)

**Symptom:** After **`BT re-pair: advertising`**, **`key: short press 1`** lines and later **`LED0` / `LED1` auto-off`** while blue pairing blink should own the UI.

**Cause:** **`dualkey_led_toggle_key()`** ran whenever provisioning was not busy, **without** checking **`dualkey_hid_pairing_mode_active()`** — only **`dualkey_hid_send_digit`** was gated. Toggles armed **`s_auto_off`** and confused state vs modal blue.

**Fix (superseded):** Policy moved to **`app_coordinator.c`** with **`dualkey_led_set_key_logical()`**; pairing / provisioning short-press paths no longer touch LED when modal owns UI.

**Update (2026-04-15):** Per-key **LED auto-off** (**`CONFIG_DUALKEY_LED_AUTO_OFF_MS`**, delayable work in **`led_app.c`**) was **removed** — key LEDs stay on/off until the next toggle; **`references/product_spec.md`** no longer documents a timed auto-off.

### App coordinator + LED as slave (2026-04-15)

**Direction:** **`buttons.c`** only reports **`button_event_t`**. **`app_coordinator.c`** is the policy hub: inputs (button events, **`k_uptime`** phases for boot Wi‑Fi, **`app_provisioning_is_busy()`**) are interpreted there; outputs are explicit commands (**`dualkey_led_*`**, **`dualkey_wifi_sta_*`**, **`k_work_submit`**, HID/MQTT). It decides provisioning start/cancel, BT re-pair start/cancel, factory reset, boot STA join from NVS, and normal short-press behavior (**`policy_key_short_press`** → **`dualkey_led_set_key_logical()`** + MQTT). Thin helpers (**`dualkey_wifi_sta.c`**) perform **`net_mgmt`** / **`esp_wifi_get_config`** only — no product rules. **`led_app`** exposes imperative **`dualkey_led_set_key_logical(key, on)`**; **`dualkey_led_toggle_key`** removed from the public API. **`app_provisioning_is_busy()`** and **`app_coordinator_init`** (starts **`app-coordinator`** thread) live in the coordinator; **`app_hooks.h`** includes **`app_coordinator.h`**. **`main.c`** is bring-up + **`while (1) app_coordinator_run_step()`**.

**Provisioning LED end:** **`dualkey_esp_prov_session_run()`** returns **`esp_prov_result`**; **`prov_work_handler`** calls **`app_coordinator_on_provisioning_finished(result)`** for every terminal return (**OK**, **timeout**, **cancel**, other errors). Product policy clears the provisioning modal LED in that hook (same path for success and timeout unless you branch on **`result`**).

### User cancel cooldown vs product_spec (2026-04-14)

**Superseded (2026-05-19):** Cooldown was a module Kconfig; product spec still requires immediate button cancel during provisioning — implemented in app (**`esp_prov_cancel()`** when busy). See **esp-provisioning sync (2026-05-19)** above.

### BT re-pair: 5 min mode window vs ~30 s SMP stall (2026-04-14)

**Spec:** **`product_spec.md`** — overall **BT pairing** state diagram uses **5 min timeout → normal** (like WiFi provisioning wall clock); stalled SMP on one connection still **~30 s** then re-advertise.

**Prior behavior:** Single **`CONFIG_DUALKEY_BT_PAIR_TIMEOUT_MS`** (**30 s**) also exited pairing mode when **idle** (no ACL), so the user never got a **5 minute** pairing window.

**Fix:** Split into **`CONFIG_DUALKEY_BT_PAIR_MODE_TIMEOUT_MS`** (default **300000**) and **`CONFIG_DUALKEY_BT_PAIR_SMP_STALL_MS`** (default **30000**). **`hog_arm_pairing_session()`** sets an absolute **`s_pairing_deadline_ms`**; **`pairing_timer_reschedule()`** uses **`min(SMP_STALL, mode_remaining)`** when connected and **`mode_remaining`** when idle. Mode expiry mirrors cancel teardown ( **`hog_stop_adv_and_disconnect()`** + **`hog_adv_start()`** ).

**Symptom (2026-04-15):** After ACL drop in BT re-pair, **`HID adv restart after disconnect failed -12`** (**`-ENOMEM`**) and **blue LED kept blinking** — **`pairing_timer_reschedule()`** was skipped on adv failure, so the delayable watchdog never ran while **`pairing_mode`** stayed set.

**Fix:** **`adv_restart_work`** (**~80 ms** after disconnect): **`bt_le_adv_stop()`** if **`hid_adv_on`**, then **`hog_adv_start()`**; **`pairing_timer_reschedule()`** always from disconnect path; retries on **`-ENOMEM` / `-EAGAIN`** (200 ms, max 8). **`hog_stop` / bond success** cancel this work.

### Key 0 provisioning cancel ignored (2026-04-14)

**Symptom:** Short press on key 0 to cancel Wi‑Fi provisioning stopped working; key 1 cancel could still work.

**Cause:** Cancel required **`!long_press_btn0`**. **`BUTTON_EV_SINGLE_LONG_0`** in the same **`buttons_poll`** batch (or a lingering long-hold classification) sets **`long_press_btn0`**, so the cancel branch was skipped while **`k_work_busy_get(prov_work)`** was true.

**Fix:** If **`prov_work`** is busy, handle cancel **first** and **`break`**, without gating on **`long_press_btn0`**. Keep **`!long_press_btn0`** only for the non-provisioning LED/HID path.

### BLE disconnect vs session timeout (Android)

**Symptom:** Phone connects over BLE, then drops the link; provisioning felt “finished” or unusable even though **`esp_prov_run()`** was still running on a wall-clock timeout.

**Cause:** With **`BT_LE_ADV_CONN`**, connectable advertising **stops** when the central connects. We never called **`bt_le_adv_start()`** again after **`ble_disconnected`**, so the device stayed **non-discoverable** on BLE until the whole session ended — the app could not reconnect.

**Fix:** On disconnect, if the session is not finished and not cancelled, **`k_work_submit`** a system work item that calls **`ble_adv_start_internal()`** again (same params as initial start). **`esp_prov_ble_stop()`** **`k_work_cancel`s** that work to avoid racing teardown. **`CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC`** in **`prj.conf`** (wall-clock cap in seconds, 0–32767; including reconnect attempts).

---

### Cancel ignored during SoftAP HTTP (blocking `recv`)

**Symptom:** After DHCP/DNS and **`HTTP TCP peer …`**, short-press **cancel** had no effect for a long time.

**Cause:** **`esp_prov_run()`** exits its wait loop on stop, but **`k_thread_join(prov-http)`** waits for the HTTP thread. That thread blocked in **`read_http_headers()`** with **`SO_RCVTIMEO=30s`** and **1-byte `recv`** loops, so **`esp_prov_shared_stop_requested()`** was not consulted until each slow **`recv`** returned.

**Fix:** Per-client **`SO_RCVTIMEO=250ms`**. **`read_http_headers`** / **`recv_body`** treat **`EAGAIN`/`EWOULDBLOCK`** (and **`ETIMEDOUT`** if defined) as a chance to re-check stop/finished, **`continue`** if still provisioning, else return **`-ECONNRESET`**. Headers are read in **up-to-256-byte** chunks with **`strstr(buf, "\r\n\r\n")`** so end-of-headers detection stays correct across chunk boundaries.

---

### Stuck after `/generate_204`; cancel (escape) dead

**Symptom:** Logs show captive **204** then nothing; app stays on **connecting** (no PoP); physical **cancel** appears ignored.

**Cause (likely):** (1) Some phones stall after captive **204** on a **keep-alive** socket. (2) If **`recv`** returns **`EAGAIN`** without really blocking (misconfigured timeout), **`read_http_headers`** could **`continue`** in a **tight loop** and starve scheduling so **main** rarely runs the button FSM. (3) **`send_all`** had no **stop** check / **send** timeout, so cancel could wait on a blocked **send**.

**Fix (historical):** **`k_msleep(1)`** on **`EAGAIN`** paths in **`read_http_headers`** / **`recv_body`**. **`SO_SNDTIMEO`** same as **`SO_RCVTIMEO`** on the client socket; **`send_all`** checks stop and handles **`EAGAIN`** like recv.

**Update (2026-04):** Captive responses moved to **`HTTP/1.0 204`** (see **findings digest** and **Active HTTP client**). **Cancel** needs **`prov_shutdown_http_client_socket()`** (shutdown + close), not headers alone. **Button / IRQ** race: **`buttons_provisioning_active_set(true)`** before queueing work; short-press **`esp_prov_cancel()`** always.

---

### `esp_prov_cancel`: unblock prov threads (ISR-safe hook)

**Need:** Cancel should not wait only on **`SO_RCVTIMEO`** loops; **prov-http** / **prov-dns** should wake promptly. Optional call from **GPIO IRQ**.

**Fix:** **`esp_prov_cancel()`** (in **`esp_prov_run.c`**) calls **`esp_prov_shared_stop_request()`** then **`k_work_submit(&prov_abort_net_work)`** (**`isr_ok`**). Work handler **`zsock_shutdown(RDWR)`** on **active HTTP client** (**`atomic_t s_http_cfd`**), **listen**, and **DNS** fds, then **`esp_prov_ble_stop()`**. **`esp_prov_shared.c`** no longer defines **`esp_prov_cancel`**.

---

### Unified provisioning debug tiers + BLE prov identity (2026-04-10)

**Symptom / Root cause:** SoftAP always printed **`HTTP … hex`** body previews even when **`ESP_PROV_PKT_LOG`** was off, so logs looked “enabled” on Wi‑Fi but not on BLE. **`ESP_PROV_SOFTAP_NET_HEX`** had no peer concept on BLE. **`DualKey`** could still appear as the logical pairing path while entering Wi‑Fi provisioning if **`pairing_mode`** stayed set from BT re-pair.

**Fix:** (1) Wrap **`http_log_hex`** in **`esp_prov_run.c`** with the same **`CONFIG_ESP_PROV_{PKT_LOG,CONSOLE_PROBE,APP_TRACE}`** guard as **`esp_prov_trace_app`**. (2) Add **`CONFIG_ESP_PROV_DEVELOPER_TRANSPORT`**; **`CONFIG_ESP_PROV_SOFTAP_NET_HEX`** **`depends on`** it; log in **`esp_prov_ble_start()`** that DNS/TCP MSG_PEEK is SoftAP-only. (3) **`dualkey_hid_suspend_for_provisioning()`** clears **`pairing_mode`**, cancels SMP timeout work, and turns off pairing LED modal so HID re-pair state does not overlap provisioning. (4) Default board fragment no longer sets **`CONFIG_BUTTONS_IGNORE_KEY2`** (both keys active on M5 without prj overrides).

**Lessons (dual-transport / UX — design chat, not duplicate of bullets above):**

- **First transport wins:** The **first** successful **BLE central** connection selects BLE and tears down **SoftAP HTTP/DNS** (AP may stay for scan). The **first** HTTP request matching **`http_req_is_provisioning()`** (e.g. **GET `/proto-ver`**) selects SoftAP and **`esp_prov_ble_stop()`** — later BLE connects can be **rejected**. If the phone **associates to `PROV_*` Wi‑Fi** and hits provisioning HTTP **before** finishing BLE-only flow, logs show **SoftAP** winning and **no** GATT **`prov pkt`** lines — that is **policy**, not a missing **`prj.conf`**. Grep **`Provisioning: BLE transport selected`** vs **`Provisioning: SoftAP transport selected`** and **`BLE: rejected — SoftAP provisioning already selected`**.
- **Symmetric “packet” visibility:** Treat **PDU / user / developer** debug as **one decision per tier for both transports**. SoftAP-only extras (**`http_log_hex`**, **`MSG_PEEK`**) must not look “always on” when BLE is quiet under the same build flags — either gate them or parent them (**`DEVELOPER_TRANSPORT`**) and **log once on BLE** that there is no wire-level peer.
- **DualKey vs PROV on the scanner:** User confusion is usually **BLE identity** (complete local name / bonded **DualKey** list / transport race), **not** the fact that **prov** and **re-pair** share the **same blue LED pattern** — product can keep **one** modal blink; fix identity with **state** (**clear re-pair** on prov entry), **ordering** (**`bt_set_name`** + prov adv), and understanding **first-transport** behavior.
- **Second key “dead”:** **`CONFIG_BUTTONS_IGNORE_KEY2=y`** forces **`k2=false`** in **`read_keys()`** — avoid **`prj.conf` vs board `=n`/`=y` wars**; prefer **both keys on** for M5 or **DT-disable `sw1`** for bare DevKit with no GPIO17 key.
- **“Wrong LED” during prov:** **`led_app`** modal uses **both** pixels identically for prov/pair; **per-key** dim/bright is **normal operation** only. If **short-press** seems to light the “other” LED, suspect **WS2812 chain order** (first pushed pixel vs PCB left/right), not provisioning mode logic.

---

### MQTT client + STA HTTP config page (2026-04-10)

**Context:** Product spec calls for Home Assistant–style MQTT (**PRESS** on button topics, **ON**/**OFF** on LED state topics), NVS-backed broker settings, and a minimal LAN config URL (device STA IPv4, port 80), separate from SoftAP provisioning HTTP.

**Implementation (app only):**
- **`dualkey/mqtt` settings tree** — `SETTINGS_STATIC_HANDLER_DEFINE` for host, port, user, pass, client, tls (`mqtt_settings.c`).
- **`dualkey_mqtt` thread** — plain TCP MQTT 3.1.1, `getaddrinfo()` for broker host, `k_msgq` for publish requests (drops when offline/full). **TLS** flag stored but **not implemented** (log + skip connect if tls=y). Fixed topics: `dualkey/button/{0,1}/action` (**PRESS**), `dualkey/led/{0,1}/state` (**ON**/**OFF**, retain on LED).
- **`mqtt-http` thread** — listens on STA **:80** with **`SO_BINDTODEVICE`**; GET form / POST save → `settings_save_subtree`; **303** to **`/?saved=1`**.
- **Button path** — after `dualkey_led_toggle_key`, `dualkey_mqtt_publish_press` + `dualkey_mqtt_publish_led` when not provisioning.

**Kconfig / heap:** `CONFIG_HEAP_MEM_POOL_ADD_SIZE_GETADDRINFO` is not user-settable in Zephyr 4.4 — rely on raised **`CONFIG_HEAP_MEM_POOL_SIZE`** (build may enforce a minimum, e.g. **81984**). **`CONFIG_ZVFS_OPEN_MAX`** raised (HTTP listen + MQTT + DNS sockets).

**Lessons (plan vs first code, worth not rediscovering):**
- **`CONFIG_HEAP_MEM_POOL_ADD_SIZE_GETADDRINFO` in `prj.conf`:** CMake/Kconfig rejects it as “not directly user-configurable” — only indirect via **`DNS_RESOLVER`** + **`POSIX_API`** / heap sums; fix is a higher **`CONFIG_HEAP_MEM_POOL_SIZE`**, not a manual add-size line.
- **`struct mqtt_client` credentials:** **`user_name`** and **`password`** are **`struct mqtt_utf8 *`**, not embedded fields — use static **`struct mqtt_utf8`** objects whose **`.utf8` / `.size`** point at buffers; **`NULL`** means no user/password. If password is set without username, omit password (brokers and the library expect a user when auth is used).
- **STA “has IP” for app logic:** Prefer **`NET_ADDR_ANY_STATE`** (or equivalent) once DHCP is in play — **`NET_ADDR_PREFERRED`** can lag while the address is still **TENTATIVE** (DAD), so MQTT/HTTP workers sleep longer than needed; see **findings digest** row **MQTT / HTTP “no IPv4” vs DHCP tentative**.
- **HTTP config HTML:** A single **`snprintk`** into a small stack buffer truncates long escaped form values and triggers **`-Wformat-truncation`** — use **≥ ~2 KiB** for the page fragment or stream the page with several **`send_str`** chunks.
- **Plan’s `NET_EVENT_L4_*`:** Optional; **polling STA + message queue** in a dedicated thread is enough for v1, at the cost of reacting on the thread’s sleep/poll cadence rather than immediately on L4 events — if you need instant connect/disconnect hooks, add net-mgmt callbacks later.

---

### USB Serial/JTAG monitor “hangs”; older firmware seemed fine (2026-04-14)

**Symptom:** `west espressif monitor` stops showing new lines around early boot (e.g. after BAS); **Ctrl+C** / **Ctrl+]** may not exit until the COM handle errors (e.g. unplug). **LED and BLE HID still work.** Swapping USB cables did not help.

**Context:** Console is **on-chip USB Serial/JTAG (CDC)** (`app.overlay`); not a separate UART. **Older** builds had *more* intentional serial noise (`CONFIG_ESP_PROV_PKT_LOG` / `CONFIG_ESP_PROV_CONSOLE_PROBE` were on in early commits); **current** `prj.conf` turns those **off** — so the regression is **not** explained by “more printk than before” from provisioning taps alone.

**Plausible cause:** Heavier **always-on** stacks in newer firmware (Wi‑Fi **AP+STA**, MQTT + POSIX sockets + DNS, HID + BAS + DIS, larger heaps / BT stacks, coexistence) increase **IRQ load and scheduling contention**. That can (a) make **USB CDC TX** less timely so the host sees a **stalled** stream, and/or (b) leave **pyserial** blocked in a **long `read()`** so the monitor process does not process **SIGINT** until the read fails — **looks like** a hang without the MCU being dead. Not mutually exclusive with **Windows CDC** quirks.

**What to try:** **Git bisect** between a known-good commit and **HEAD** to correlate with a specific change. **A/B** builds: temporarily disable **MQTT init**, or narrow Wi‑Fi (if product allows) to see if monitor stays responsive.

**App toggle:** **`CONFIG_DUALKEY_CONSOLE_HEARTBEAT`** — dedicated **`console-hb`** thread + **`printk`** (see **`main.c`**). If lines **stop** while LEDs/HID still run → USB/CDC or **`printk`** path; if they **continue** → earlier silence was **idle**.

**Stack vs “console locked” (2026-04-14):** **`CONFIG_LOG_MODE_IMMEDIATE`** runs **`vfprintf`** on the **caller’s** stack. Deep BT/net/prov paths + **`LOG_INF`** can blow stacks or **smash adjacent memory** before **`STACK_SENTINEL`** trips — in theory corrupting **printk** / USB state while HID still works. Mitigation: raised **`MAIN_STACK_SIZE`**, **`SYSTEM_WORKQUEUE_STACK_SIZE`**, **`PROV_WQ_STACK_SIZE`**, **`console-hb`** stack; optional **`CONFIG_THREAD_STACK_INFO`** + **`CONFIG_INIT_STACKS`** (commented in **`prj.conf`**) for high-water. **DRAM** is then very tight (~**99.7%** dram0) — watch **`k_malloc`** failures. Alternative experiment: **`CONFIG_LOG_MODE_DEFERRED`** (formatting on log thread; different ordering/latency).

### BLE PoP / sec1 — compare stable commits before blaming crypto (2026-04-14)

**Context:** Espressif app reports Proof of Possession failure; user recalled BLE prov **used to work** on committed trees.

**Findings:** **`esp_prov_sec1.c`** (Curve25519 + PoP XOR + cmd0/cmd1) is **byte-identical** between **`5f8339c`** (“all working”), **`8a6f675`** (HEAD), and the **current working tree** — no crypto/PoP regression in source. **`5f8339c..8a6f675`** also shows **no** change to **`esp_prov_ble.c`** **`prov_write_ep`** session path (same **`RSP_MAX`**, **`ESP_PROV_DEFAULT_POP`**, prepare/execute handling).

**What changed only in uncommitted work:** **`esp_prov_ble.c`** moved from **`BT_GATT_SERVICE_DEFINE`** to **`bt_gatt_service_register`** + **`prov_gatt_registered`** gate in **`ble_connected`**, HID ACL drain, and **`esp_prov_bt_enable()`** gained **`settings_load()`**; **`prj.conf`** gained **`CONFIG_BT_GATT_DYNAMIC_DB`**, **`CONFIG_BT_SETTINGS`**, **`CONFIG_SETTINGS`**, **`CONFIG_BT_DEVICE_NAME_DYNAMIC`**, default name **DualKey**, etc. If PoP fails **only** on that branch, bisect/revert those integration changes first; if it also fails on **`git checkout 8a6f675`** clean build, look outside **`esp_prov_sec1`** (phone PoP string, RF/stack, or capture **`sec1 verifier mismatch`** / **`reject len=… offset=…`** logs).

### Wi‑Fi LED not green after provisioning (2026-04-14)

**Symptom:** After successful Espressif provisioning, WS2812 Wi‑Fi pixel stayed non‑green.

**Root cause:** **`wifi_status_rgb()`** in **`led_app.c`** turns green only when **`sta_has_ipv4()`** is true. Provisioning returned SSID/PSK but the app never called **`NET_REQUEST_WIFI_CONNECT`** on the STA interface after the session ended (by design we avoided STA connect **during** `esp_prov_run()` while SoftAP was active — deferred join in **`dualkey_esp_prov_session.c`**; see module [component.md](../../zephyr/modules/esp-provisioning/references/component.md) SoftAP sequence).

**Fix:** In **`dualkey_esp_prov_session.c`**, on **`ESP_PROV_OK`**, schedule **`NET_REQUEST_WIFI_CONNECT`** (via **`dualkey_wifi_sta_connect_credentials()`**) on the system workqueue after **`STA_AFTER_PROV_DELAY_MS`** (~1.5 s) so AP teardown finishes first; **`k_work_cancel_delayable`** at the start of **`dualkey_esp_prov_session_run()`** cancels a pending join if the user starts another provisioning session. Open = empty PSK + **`WIFI_SECURITY_TYPE_NONE`**, else **`WIFI_SECURITY_TYPE_PSK`**. **`CONFIG_ESP32_WIFI_STA_AUTO_DHCPV4=y`** supplies DHCP for **`sta_has_ipv4()`**.

### BT re-pair: suspend normal op + cancel log (2026-04-15)

**Direction:** During BT re-pair (and Wi‑Fi provisioning), **normal short-press policy is suspended** — no **`dualkey_led_set_key_logical`**, no MQTT from **`policy_key_short_press`**. Modal blue blink is full strip; exit via second long-hold on key 1.

**Cancel UX:** **`BUTTON_EV_SINGLE_LONG_1`** when already in pairing calls **`LOG_INF("Cancelling BT pairing — exiting re-pair mode")`** then **`dualkey_bt_repair_cancel()`** (always at INF, not gated on **`DUALKEY_APP_LIFECYCLE_LOG`**). **Wall-clock pairing timeout** logs **`LOG_INF("BT pairing: mode timeout — exiting re-pair mode …")`** in **`hog_conn.c`** (was **`LOG_WRN`**). **Short press key 1 during BT re-pair:** cancels re-pair (**`dualkey_bt_repair_cancel()`**), same as second long-hold key 1 — **`LOG_INF("Cancelling BT pairing — short press key 1")`**. Short press key 0 during pairing still does not run normal key policy (logged as ignored when **`CONFIG_DUALKEY_LOG_KEY_PRESS`**).

**Update:** A brief experiment allowed key LED commands during re-pair; reverted — pairing must not keep normal operation valid.

### BT pairing ended without “cancel” log — long-hold key 0 (2026-04-15)

**Symptom:** During BT re-pair, user believed **short** presses ended pairing; no **`Cancelling BT pairing`** line.

**Root cause:** **`BUTTON_EV_SINGLE_LONG_0`** starts Wi‑Fi provisioning, which calls **`dualkey_hid_suspend_for_provisioning()`** — that clears **`hog_pairing_mode`** and **`dualkey_led_set_bt_pairing(false)`**, i.e. it **drops BT re-pair** as a side effect (~**3 s** hold on key 0, same threshold as cancel on key 1).

**Fix:** **`SINGLE_LONG_0`** is ignored when **`dualkey_hid_pairing_mode_active()`** (**`LOG_INF`** explains why). **`long_press_btn0`** is set only if that long-hold is not blocked by pairing (so edge suppression stays correct). **`SINGLE_LONG_1`** (start re-pair) is ignored while **`app_provisioning_is_busy()`**.

### Serial: merged log lines + LED command trace (2026-04-15)

**Symptom:** Two **LOG_INF** lines appeared concatenated without a newline between them (e.g. `short press 1[` then next timestamp).

**Cause / fix:** **printk** from **`buttons.c`** (GPIO IRQ log work, init GPIO line) interleaves with the logging subsystem on UART/USB in **immediate** mode differently than **LOG_*** alone. Replaced those **printk** calls with **LOG_INF** / **LOG_DBG** under **`LOG_MODULE_REGISTER(buttons)`**.

**LED debug:** **`CONFIG_DUALKEY_LED_COMMAND_TRACE`** enables **LOG_INF** at each **`dualkey_led_*`** entry in **`led_app.c`**. It **defaults to y when `DUALKEY_APP_LOG_DEBUG`** is selected so **`prj.conf`** with only **`CONFIG_DUALKEY_APP_LOG_DEBUG=y`** already gets **`led_app: cmd: ...`** lines; set **`CONFIG_DUALKEY_LED_COMMAND_TRACE=n`** explicitly if you want Debug without LED trace.

### HID connectable advertising only when bonded (2026-04-15)

**Context:** Save power when no PC/phone has been paired.

**Fix:** **`dualkey_hid.c`** starts legacy connectable advertising only if **`dualkey_hid_is_bonded()`** or BT re-pair mode is active (**`hid_eligible_for_connectable_adv()`**). **`hog_conn.c`** defers adv restart after disconnect only when bonded (or pairing); **`hid_connected`** stops advertising once the HID ACL is accepted; pairing-mode timeout no longer restarts adv without a bond. **`hog_conn`** includes **`dualkey_hid.h`** for **`dualkey_hid_is_bonded()`**.

**Update (2026-04-15):** STA join logic lives in **`dualkey_wifi_sta.c`** (no policy). **`app_coordinator.c`** runs a boot state machine (**`CONFIG_DUALKEY_WIFI_BOOT_DELAY_MS`** then **`CONFIG_DUALKEY_WIFI_BOOT_IPV4_TIMEOUT_MS`**): if NVS has a saved SSID, it issues **`dualkey_wifi_sta_connect_saved()`**; on IPv4 timeout it sets **`s_wifi_boot_yellow_latch`** (yellow Wi‑Fi pixel in **`connectivity_led_apply()`** until IPv4 or cancel). Provisioning start calls **`wifi_boot_cancel()`** so the coordinator remains the only place that decides boot vs session behavior.

**Update (2026-04-16):** Connectivity **RGB policy** (Wi‑Fi + BT pixels) moved fully into **`app_coordinator.c`** (**`connectivity_led_apply()`**); **`led_app`** only renders commanded **`dualkey_led_set_connectivity_pixels`** + modals + key dim — no net/HID queries in **`led_app.c`**.

**Update (2026-04-16):** With **`CONFIG_DUALKEY_LED_COMMAND_TRACE`**, **`connectivity_pixels`** was logged **every main-loop tick** (~50 ms) — console flood. Trace now logs **only when Wi‑Fi/BT RGB values change** (edge-triggered).

### Provisioning starts but does not complete (2026-04-16)

**Symptom:** Espressif provisioning session no longer reached success (worked on earlier trees).

**Likely cause:** **`connectivity_led_apply()`** ran every coordinator iteration (~50 ms) even while **`dualkey_esp_prov_session_run()`** held SoftAP+BLE — STA **`net_mgmt(WIFI_IFACE_STATUS)`**, **`dualkey_wifi_sta_ipv4_ready()`**, etc. contend with the same Wi‑Fi driver / RF as provisioning.

**Fix:** Skip **`connectivity_led_apply()`** while **`app_provisioning_is_busy()`** or **`dualkey_hid_pairing_mode_active()`** (modal LEDs already driven by **`dualkey_led_set_provisioning` / `dualkey_led_set_bt_pairing`**). Resume normal connectivity polling on the next main-loop iteration after the session ends.

### SoftAP unreliable when STA was connected (2026-04-16)

**Symptom:** User reported SoftAP side of provisioning not working (session not completing / AP not usable).

**Likely cause:** **`NET_REQUEST_WIFI_DISCONNECT`** returns before the ESP32 STA has fully left the BSS; **`NET_REQUEST_WIFI_AP_ENABLE`** then races and SoftAP may not come up cleanly in APSTA.

**Fix:** **`dualkey_wifi_sta_prepare_for_provisioning()`** — disconnect STA, then poll up to **2 s** until **`dualkey_wifi_sta_associated()`** is false (called from **`dualkey_esp_prov_session_run()`** before **`esp_prov_run()`**).

**Correlation logs (2026-04-16):** **`LOG_INF("Configuring Wi-Fi: …")`** at every STA reconfigure path (**`dualkey_wifi_sta`**, boot **`connect_saved`**, post-provision workqueue, prepare for SoftAP). Optional **`CONFIG_DUALKEY_LOG_LED_CONNECTIVITY_EACH_FRAME=y`** — **`LOG_INF("LED: connectivity_pixels …")`** every coordinator tick to align timestamps with Wi‑Fi lines.

**Second session BLE churn (2026-04-14):** If the user starts provisioning again while the STA is still on the home network from the previous run, **BLE + SoftAP + STA** coexistence can produce rapid **HCI 0x13** disconnects until session timeout. Mitigation: **`NET_REQUEST_WIFI_DISCONNECT`** on the STA interface at the start of **`dualkey_esp_prov_session_run()`** (after canceling deferred STA connect).

### BLE sec1 `compute_shared -141` (2026-04-14)

**Symptom:** Log **`esp_prov_sec1: compute_shared -141`** during provisioning session (cmd0), not **`sec1 verifier mismatch`**.

**Root cause:** **`-141`** is **`PSA_ERROR_INSUFFICIENT_MEMORY`** (`psa/crypto_values.h`) — **`mbedtls_ecdh_compute_shared`** → **`mbedtls_ecp_mul`** failed because the **PSA / mbedTLS path could not allocate** (kernel heap or PSA-internal pool), not because PoP or Curve25519 math was wrong.

**Fix / direction:** Raise **`CONFIG_HEAP_MEM_POOL_SIZE`** (watch **`dram0_0_seg`** link limit), or defer heavy heap users (e.g. MQTT, extra sockets) until after provisioning; reduce concurrent Wi‑Fi scan/AP load if **`k_malloc`** failures appear elsewhere. **`esp_prov_sec1.c`** logs a dedicated line when **`err == PSA_ERROR_INSUFFICIENT_MEMORY`**.

### Product spec: HA MQTT — trigger vs binary sensor (2026-04-16)

**Context:** The spec had pointed readers at MQTT Light / MQTT Button. Firmware only **publishes** (no `command_topic`). Intended use: **`PRESS`** on `dualkey/button/{n}/action` as an **automation trigger**; retained **`ON`**/**`OFF`** on `dualkey/led/{n}/state` as a **bistable** readout (**MQTT binary sensor**), not remote LED control from HA.

**Fix:** **`references/product_spec.md`** rewritten table + RGB note; references links → binary sensor + MQTT trigger. **`dualkey_mqtt.h`** one-line comment aligned.

### Product spec: LED — brightness vs hue (2026-04-16)

**Direction:** Physical WS2812 feedback is **synaptic** for the **bistable** toggle (**brightness**: dim vs bright per key). **Colour** is **connection status** (Wi‑Fi / BT pixels, G/Y/R). MQTT carries only logical **ON**/**OFF**, not hue.

### Wi‑Fi credentials not persisted after provisioning (2026-04-16)

**Symptom:** After a successful Espressif provisioning session, **`esp_wifi_get_config`** / **`dualkey_wifi_sta_has_saved_credentials()`** still showed no STA profile after reboot.

**Root cause:** Zephyr **`esp32_wifi_connect()`** returns **`-EALREADY`** when the driver STA state is already **CONNECTING** or **CONNECTED**, and returns **before** **`esp_wifi_set_config()`**. In that case the new SSID/PSK never reached NVS.

**Fix (app):** **`dualkey_wifi_sta.c`** calls **`esp_wifi_set_config(ESP_IF_WIFI_STA, …)`** (same fields as the driver) **before** **`NET_REQUEST_WIFI_CONNECT`**, so the profile is stored even if **`net_mgmt` connect** hits the early-return path.

### Wi‑Fi LED stuck red / yellow with working DHCP (2026-04-16)

**Symptom:** STA had a routable IPv4 from DHCP, but the Wi‑Fi pixel stayed **red** (or boot left **degraded** yellow) until long after association.

**Root cause:** **`net_if_ipv4_get_global_addr(..., NET_ADDR_PREFERRED)`** returns **NULL** while the address is still **`NET_ADDR_TENTATIVE`** (common right after DHCP Offer/Ack). LED and **`wifi_boot_poll`** both treated that as “no IPv4 yet.”

**Fix:** Use **`NET_ADDR_ANY_STATE`** for the global (non–link-local) IPv4 check in **`dualkey_wifi_sta_ipv4_ready()`**; coordinator policy uses that helper for green / clearing boot yellow latch instead of **`NET_ADDR_PREFERRED`** alone.

### Credential save must be immediate, not deferred (2026-04-15)

**Symptom:** After provisioning, credentials were only persisted 1.5 s later inside a deferred work item. If the device rebooted or lost power before the work fired, credentials were lost and the next boot saw "no saved credentials."

**Root cause:** `esp_prov_session.c` did `memcpy` + `k_work_reschedule` — the **entire** persist-and-connect was in the deferred handler. Nothing was saved to flash synchronously.

**Fix:** Added `dualkey_wifi_sta_save_credentials()` — a save-only API that writes to Zephyr `wifi_credentials` (settings/flash). It is called **immediately** inside the `ESP_PROV_OK` case, before the deferred connect. The deferred work still handles the connect 1.5 s later (needed for APSTA teardown), but credentials are already in flash.

### Provisioning ends with `result=1` (cancel) seconds after BLE adv — no user action (2026-04-16)

**Symptom:** Log shows **`Provisioning controller: routine exited (result=1)`** (~cancel) a few seconds after **`BLE provisioning advertising`**, with no **`Cancel: short press`** line.

**Historical root cause:** GPIO noise / release bounce after long-hold called **`esp_prov_cancel_isr()`** before the module’s old “session ready” gate.

**Current (2026-05-19):** Mitigate with **`CONFIG_BUTTONS_DEBOUNCE_MS`** and **`buttons_provisioning_active_set`**; module no longer gates cancel — see module journal *Cancel API*.

### Zephyr logging policy — per-subsystem levels + milestones (2026-04-16)

**Context:** Single `CONFIG_LOG_DEFAULT_LEVEL` did not match the product split between integrator-visible provisioning milestones and developer HTTP/packet noise.

**Direction:** Six **`CONFIG_DUALKEY_LOG_LEVEL_*`** symbols (provisioning, pairing, MQTT, BLE HID, app controller, platform); each `.c` uses `#define LOG_LEVEL` before `log.h` and `LOG_MODULE_REGISTER(name)` without a second argument. **`CONFIG_LOG_MAX_LEVEL=4`** is the compile ceiling. Core provisioning INF lines (**started / done / cancel / timeout**) no longer depend on **`ESP_PROV_DIAG_LEVEL`**; diagnostics still gate PDU extras. **`printk`** prov probes were replaced with **`LOG_DBG`**. HTTP per-request and SoftAP DHCP detail in **`esp_prov_run.c`** were demoted to **DBG**; high-signal transport/listen lines stay **INF**. Post-provision **`dualkey_wifi_sta_mark_post_prov_ipv4_pending()`** + **`try_log_post_prov_ipv4_once()`** emit one **INF** with ip/mask/gw. Coordinator emits rate-limited **WRN** when saved credentials exist but STA is not associated.

### BLE PoP (sec1) regression — stack + connect bookkeeping (2026-04-29)

**Symptom:** Espressif app fails **proof of possession** on **BLE** again after Zephyr/crypto churn; journal already documents **`sec1 verifier mismatch`** (real PoP mismatch), **`compute_shared -141`** (heap), and **BT RX WQ** overflow (bogus crypto / crashes).

**Root cause / direction:** Reconfirmed **`esp_prov_sec1.c`** PoP path unchanged vs older “working” commits; likely **BT RX thread stack** still marginal with **TF‑PSA / mbedTLS** depth, compounded by **`work[512]`** on the same stack as **`esp_prov_sec1_process_session()`** in **`prov_write_ep()`**. **`ble_had_central_link = true`** was set **before** **`esp_prov_sec1_transport_open()`** — if RNG init fails and we disconnect, the flag stayed **true**, skewing idle-after-disc logic.

**Fix:** Move GATT decrypt scratch to **`s_prov_gatt_work[RSP_MAX]`** (file scope). Set **`ble_had_central_link`** only **after** successful **`transport_open`**, clear on RNG failure. Static scratch adds **512 B** `.bss` — reduce **`CONFIG_BT_RX_STACK_SIZE`** by **512** (to **11776** here) so net DRAM stays within **`dram0_0_seg`**. Larger stacks (e.g. **16 KiB**) overflow DRAM on this board + `prj.conf`. When debugging, watch for **`sec1 verifier mismatch`** vs **`compute_shared`** / **`ecdh_gen_public`** / **`reject len=… offset=…`**.

### Provisioning buffers to heap + transport-aware bring-up (2026-04-29)

**Symptom / context:** Provisioning, BT re-pair, and normal operation are mutually exclusive by product policy, and within provisioning **BLE and SoftAP transports are mutually exclusive** once the phone has chosen one. Despite that, every **`K_THREAD_STACK_DEFINE`** and every module-scope **`static uint8_t`** array in the provisioning module was permanent **`.bss`** (BLE-only sessions paid for HTTP+DNS scratch + worker stack; SoftAP-only sessions paid for the BLE GATT static buffers). Combined with the recent **BLE PoP** stack work, this kept us close to **`dram0_0_seg`** ceilings.

**Root cause / direction:** Largest fixed footprint was the **prov-http** worker carrying **~13.5 KiB** of stack locals (`hdr` ~601 B + `body` 4096 B + `resp` ~4696 B + a 4096 B `work[]` in each of `prov-config` / `prov-scan`), plus four **512 B** BLE GATT response/scratch arrays in `.bss` (`rsp_scan` / `rsp_sess` / `rsp_cfg` / `s_prov_gatt_work`). Selection of BLE happened on the **GATT connect** callback, so a phone that opened a BLE link but never wrote anything still committed the device to BLE; SoftAP could not be reached on a separate device until that phone disconnected.

**Fix:**
- **HTTP per-session scratch on the heap.** New **`struct prov_http_scratch { hdr, body, resp, work }`** allocated by **`esp_prov_routine_run()`** with **`k_malloc()`** and shared by `prov-config` / `prov-scan` (one **`work`** field instead of two duplicate stack locals). Freed at session teardown or earlier when **BLE wins** (see below). On alloc failure → **`ESP_PROV_ERR_NO_MEM`** with full unwind through the existing `cleanup_sock` / `cleanup_ap` chain.
- **BLE GATT context on the heap.** Replaced **`rsp_scan/rsp_sess/rsp_cfg/s_prov_gatt_work`** statics with **`struct prov_ble_ctx`** allocated in **`esp_prov_ble_start()`** and freed in **`esp_prov_ble_stop()`** after **`bt_gatt_service_unregister()`**. **`rsp_buf_for_ep()`** / **`rsp_len_for_ep()`** resolve fields from a file-scope **`s_ble_ctx`** pointer; if the alloc failed (or the service is being torn down) the helpers return **NULL** and the GATT callback fails closed with **`BT_GATT_ERR(BT_ATT_ERR_UNLIKELY)`**. SoftAP can still proceed without BLE.
- **Transport selection moved to first protocomm WRITE.** **`esp_prov_try_select_ble()`** now runs from **`prov_write_ep`** on the first non-prepare WRITE to **`EP_SCAN`** / **`EP_SESS`** / **`EP_CFG`**; **`EP_VER`** (proto-ver) does not engage, mirroring SoftAP where **`http_req_is_provisioning()`** also skips proto-ver. A bare BLE connect (or a phone that only reads proto-ver) no longer commits the device — SoftAP stays reachable from another device until one side actually writes a real protocomm message. Selection-rejected writes return **`BT_GATT_ERR(BT_ATT_ERR_UNLIKELY)`** and disconnect the central, same outcome as the previous connect-time rejection.
- **Loser tear-down is synchronous.** On **BLE wins**, **`softap_shutdown_work_fn`** now extends past `prov_shutdown_prov_sockets()` to **`k_thread_join`** **`prov-http`** (10 s) + **`prov-dns`** (5 s) and **`k_free`** the HTTP scratch; both joins are idempotent so routine teardown re-runs safely. On **SoftAP wins**, **`esp_prov_ble_stop()`** unregisters the GATT service and **`k_free`**s **`s_ble_ctx`**.
- **Shrunk prov-http stack.** With the HTTP scratch off-stack, **`CONFIG_ESP_PROV_HTTP_WORKER_STACK_SIZE`** default dropped from **16384** (prj.conf override) to **6144** (Kconfig default; override removed in **`prj.conf`**). Net DRAM: roughly **~10 KiB stack saved** + **~2 KiB BLE `.bss` saved**, traded for **~13.5 KiB transient heap** during the SoftAP HTTP path and **~2 KiB transient heap** during the BLE path (mutually exclusive after selection).
- **Heap pool not raised.** **`CONFIG_HEAP_MEM_POOL_SIZE=81984`** already covers Wi‑Fi+BT+mbedTLS peaks (this journal: `compute_shared -141` was traced to heap, not PoP). The transient demand fits within existing headroom; raise only if `k_malloc` ERR lines appear.

**Tradeoff / why no `DYNAMIC_THREAD`:** Heap-allocated thread stacks via **`CONFIG_DYNAMIC_THREAD`** are marked **`select EXPERIMENTAL`** in **`zephyr/kernel/Kconfig`**, so the better fit (one stack region shared by mutually exclusive prov / pair / normal threads) is not available without opting into experimental kernel features. This plan deliberately stays on **`K_THREAD_STACK_DEFINE`** and only moves **buffers** to the heap + skips creating loser-transport allocations once selection happens. **`mqtt_http`** / **MQTT** thread teardown and trimming the always-on knobs (**`SYSTEM_WORKQUEUE_STACK_SIZE`**, **`BT_RX_STACK_SIZE`**, **`NET_PKT_*_COUNT`**) are deferred tiers, not in this change.

**When debugging:** look for **`HTTP scratch alloc … failed`** (route returns **`ESP_PROV_ERR_NO_MEM`**) and **`BLE prov: ctx alloc … failed`** (BLE transport unavailable for this session, SoftAP still proceeds). Two consecutive provisioning sessions should net **`k_malloc`** count == **`k_free`** count at idle.

### sec1 CTR-DRBG pre-seed in calm RF window (2026-04-29)

**Symptom:** Espressif app connects over BLE, device logs **10× `ctr_drbg_seed err -52`** then **`BLE: sec1 transport_open failed (RNG) — disconnecting central`**. Session sits idle until **wall-clock cancel** at **5 min**. Output sometimes only flushes after **`Ctrl+C`** in **`west espressif monitor`** — that part is documented USB-Serial/JTAG buffering, not a hang.

**Root cause:** **`esp_prov_sec1_transport_open()`** is called from **`ble_connected`** on the **BT RX** thread the moment a phone connects. **`rng_ensure()`** then asks **`mbedtls_entropy_func`** to seed CTR-DRBG **while SoftAP HTTP/DNS is still pumping packets and BT is consuming entropy** for connect-time bookkeeping (random RPA / coex). Under that contention the entropy source returns **0 bytes** and seeding fails with **-52** (`MBEDTLS_ERR_ENTROPY_SOURCE_FAILED`). The 10 retries × 20 ms sleep don’t recover within the connect window — they all see the same starved source. Earlier journal entry **“BLE sec1: `ecdh_gen_public -141` after CSRNG-only DRBG seed (2026-04-16)”** documents why we cannot just swap the seed source: **`sys_csrand_get`**-only seeding regressed the PSA/MPI ECDH path. So the source must stay **`mbedtls_entropy_func`**; only the **timing** of the seed can move.

**Fix:** New **`esp_prov_sec1_rng_prewarm()`** wraps **`rng_ensure()`** under the existing **`sec1_crypto_mu`**. **`esp_prov_routine_run()`** calls it **right after the 2 s “RF/coexistence settle” sleep** and **before AP enable / scan / `esp_prov_bt_enable` / BLE adv** — at that point HID adv is suspended, no BLE central is connected, no Wi‑Fi scan is in flight, no protocomm traffic exists, so the entropy source delivers. **`rng_ensure()`** is one-shot (**`if (s_rng_ok) return 0;`**), so the later **`transport_open()`** from **`ble_connected`** (BT RX thread) and from **`http_handle_client → ensure_session`** (prov-http thread) skip the seed entirely and only set the per-session id. On prewarm failure we log a **WRN** and continue — the existing **`transport_open`** retry path is preserved unchanged.

**Why it is safe:** Identical seed source (**`mbedtls_entropy_func` + `s_entropy`**) and identical CTR-DRBG context — only the **wall-clock when the seed runs** changed. Same mutex, same one-shot semantics, no PSA path touched, so the **2026-04-16 -141 regression** does not apply. Idempotent: extra calls cost a single mutex lock + early return.

**When debugging:** the new INF line **`sec1: CTR-DRBG seeded in calm window (BLE/HTTP transport_open will reuse)`** appears once per session right after the 2 s sleep. If you see **`sec1: RNG prewarm failed in calm window`**, the device is still entropy-starved at idle — different bug, look at the **`ENTROPY_GENERATOR`** driver / hw_rng wiring, not at protocomm.

### MQTT + mqtt_http are operation-only — coordinator owns lifecycle (2026-04-29)

**Symptom:** Second provisioning session (after a successful first one + STA reconnect + MQTT/HTTP up) flooded the log with **`esp32_wifi_adapter: memory allocation failed`** as soon as SoftAP came online; SoftAP could not service HTTP requests despite **DHCP OK**, BLE links churned with disconnect reason **`0x13`** (`Remote User Terminated Connection`).

**Root cause / direction:** **`dualkey_mqtt`** and **`mqtt_http`** worker threads were unconditionally created at boot and only **soft-gated** on **`sta_has_ipv4()`** — they idled when STA went down for provisioning, but the **broker socket** (TCP, MQTT) and the **listen socket on STA :80** (TCP, mqtt_http) were closed only on the next loop turn after STA disconnect (≤1 s for HTTP; for MQTT only via the disconnect/abort path). Combined with the vendor Wi‑Fi adapter buffer pool being already pressed by the STA → SoftAP mode flip, that small lingering window plus the ongoing MQTT broker reconnect attempts contended for the same internal heap that **`esp32_wifi_internal_set_mode(WIFI_MODE_AP)`** needed. Architecturally these are **operation-mode** services — they have **nothing to do with provisioning** and should not even be alive while the device is in provisioning or BT re-pair.

**Fix:**
- **Stoppable workers.** **`dualkey_mqtt_start/stop`** (replacing **`dualkey_mqtt_init`**) and **`mqtt_http_start/stop`** (replacing **`mqtt_http_init`**) added in **`src/dualkey_mqtt.[ch]`** and **`src/mqtt_http.[ch]`**. Each has a private **`atomic_t s_running`** (CAS-guarded, idempotent) and **`atomic_t s_stop_req`**; the worker loop checks the stop request between iterations. Stop also wakes the blocking site so join is bounded: **MQTT** calls **`mqtt_abort()`** to close the broker socket and unblock **`zsock_poll`**; **mqtt_http** shortens the inner **`zsock_poll`** timeout to **500 ms** so the worker exits, closes the listen socket, and joins within ½ s.
- **Coordinator owns the boundary.** **`app_coordinator_on_provisioning_started/finished()`** stop services on entry and start them on exit (only if BT re-pair isn’t active). BT re-pair is edge-detected in **`app_coordinator_iteration` → `pairing_mode_track()`** so all exit paths (gesture cancel, **`smp_timeout_fn`**, post-pair **`pairing_success_led_off_work_fn`**) are handled uniformly without sprinkling hooks across **`hog_conn.c`**. Coordinator starts the services once at the end of **`app_coordinator_init()`**; **`main.c`** no longer touches them directly.
- **Subsystems stay decoupled.** Neither **`dualkey_mqtt`** nor **`mqtt_http`** know about provisioning or pairing: the existing publisher-side guard (**`app_provisioning_is_busy()`** in **`may_publish()`**) is now redundant but kept as a belt‑and‑braces (button events are processed slightly before the stop transition). When the coordinator restarts them and STA still lacks IPv4, the workers self-idle on **`sta_has_ipv4()`** the same as before — restart cost is just a thread create.

**Why this matters beyond the heap symptom:** Even if Wi‑Fi adapter heap headroom changes, the architectural rule (`MQTT/mqtt_http run during operation; nothing else`) is what we want product-wise. Provisioning gets a clean radio: no STA broker reconnect attempts, no STA-bound TCP listener, no DNS lookups for the broker hostname during the window the radio is being reconfigured.

**When debugging:**
- Two log INF lines mark each transition: at provisioning entry the **`dualkey-mqtt`** and **`mqtt-http`** threads should disappear from **`kernel threads`**; at exit they reappear. If they don’t, check the **`s_running`** CAS path (a missed start because previous stop didn’t set running=0 → **`atomic_cas(0, 1)`** fails silently).
- Worst-case stop latency: MQTT ≈ time to abort the broker socket + one loop cycle; mqtt_http ≤ 500 ms. If a stop takes longer, the join is in **`K_FOREVER`** by design — log surrounding the call to spot a stuck mbedTLS / TLS handshake (the current build is non-TLS, so this should not happen).
- The `esp32_wifi_adapter: memory allocation failed` flood, if it returns, is no longer caused by these subsystems — look at vendor driver state on STA→SoftAP mode flip and at the **`esp_wifi_internal`** buffer counters instead.

### SoftAP regression: prov scratch on heap starved Wi-Fi adapter (2026-04-29)

**Symptom:** Phone joins **`PROV_DualKey`** SoftAP, completes DHCP (e.g. allocated **192.168.4.10**), then provisioning **times out**. Console floods with **`<err> esp32_wifi_adapter: memory allocation failed`** for tens of seconds; HTTP requests on **192.168.4.1:80** never make it through. BLE peers cycling **connect → disconnect reason 0x13** in <500 ms each. Reproduces every session even when STA was never associated. HEAD commit message at the time was self-aware: **`Provisioning: BT working. SoftAP not.`**

**Root cause:** Earlier RAM optimization (journal: *"Provisioning buffers to heap + transport-aware bring-up (2026-04-29)"*) moved per-session provisioning scratch onto the kernel heap:
- **`prov_http_scratch`** (~13.5 KiB: `hdr` 601 B + `body` 4096 B + `resp` 4696 B + `work` 4096 B), `k_malloc`'d at the top of **`esp_prov_routine_run()`**.
- **`prov_ble_ctx`** (~2 KiB: `rsp_scan` / `rsp_sess` / `rsp_cfg` / `work`, 4 × 512 B), `k_malloc`'d in **`esp_prov_ble_start()`**.

Both allocations come from **`CONFIG_HEAP_MEM_POOL_SIZE=81984`** — the same pool that **`esp_wifi`** uses via **`wifi_malloc`** in `modules/hal/espressif/components/esp_wifi/esp32s3/esp_adapter.c` (`esp_wifi_malloc_func` → **`k_malloc`** when `ESP_WIFI_HEAP_SYSTEM`). With ~15.5 KiB of the pool committed for the duration of the session, plus BT host bookkeeping, sec1 mbedTLS contexts, prov-scan cache, and DHCP/Net stacks active, the Wi‑Fi adapter ran out of headroom for the burst of RX bufs needed when a STA / SoftAP client associated. Every dropped packet meant the phone could not finish TCP handshake on `:80`.

LKG commit **`3981b0f`** ("Button Cancellation Working") had **all four** scratch areas on the **prov-http worker stack** + **`.bss`** statics — none of them touched the heap pool, so the Wi‑Fi adapter kept its full budget. Previous note ("Heap pool not raised. ... raise only if k_malloc ERR lines appear") underestimated the demand: the `ERR` lines did appear, just from the vendor driver and not labeled "k_malloc".

**Fix:** Surgical revert of the heap migration only; everything else from the recent provisioning work (RNG prewarm, BLE selection on first WRITE, MQTT/HTTP coordinator-owned lifecycle) stays.

- **`modules/esp-provisioning/src/esp_prov_run.c`**: deleted **`struct prov_http_scratch`** + **`s_http_scratch`**. **`http_handle_client()`** has stack locals **`hdr[HTTP_HDR_MAX + 1]`**, **`body[HTTP_BODY_MAX]`**, **`resp[HTTP_HDR_MAX + HTTP_BODY_MAX]`**; the **`work[HTTP_BODY_MAX]`** scratch is declared inside the **`prov-config`** / **`prov-scan`** branches (mutually exclusive within one HTTP request). All **`k_malloc/k_free`** sites + the alloc-fail return path / `ESP_PROV_ERR_NO_MEM` were dropped. **`softap_shutdown_work_fn`** still **`k_thread_join`**s **`prov-http`** + **`prov-dns`** when BLE wins, so the scratch on the worker stack is reclaimed at the right moment.
- **`modules/esp-provisioning/src/esp_prov_ble.c`**: deleted **`struct prov_ble_ctx`** + **`s_ble_ctx`**. **`rsp_scan` / `rsp_sess` / `rsp_cfg` / `s_prov_gatt_work`** are file-scope **`.bss`** again; helpers **`rsp_buf_for_ep`** / **`rsp_len_for_ep`** read them directly. **`esp_prov_ble_start`** zeros the lengths instead of allocating; **`esp_prov_ble_stop`** no longer frees a context. **`prov_write_ep`** drops the **`work == NULL`** guard.
- **`prj.conf`**: **`CONFIG_ESP_PROV_HTTP_WORKER_STACK_SIZE=16384`** restored (must hold the ~13.5 KiB scratch). **`CONFIG_ESP_PROV_DNS_STACK_SIZE`** trimmed from **16384 → 6144** (UDP responder + LOG_MODE_IMMEDIATE vfprintf only) to keep the DRAM budget balanced.
- **`Kconfig`**: defaults flipped to match (HTTP 16384, DNS 6144) with help text documenting why moving the scratch back to the heap is wrong.

**RAM impact (`esp32s3_devkitc/esp32s3/procpu`):**
- **`dram0_0_seg`**: 386624 → 388664 B (97.38%) — net +2040 B (BLE 4 × 512 B back as `.bss`, HTTP stack +10 KiB cancels DNS stack -10 KiB). ~10 KiB free.
- Heap pool peak demand: **~15.5 KiB lower during provisioning** — Wi-Fi adapter regains headroom.
- HTTP scratch lifetime is unchanged: bound to the **`prov-http`** worker thread which exists only while the SoftAP transport is active (or until BLE wins and `softap_shutdown_work_fn` joins it).

**Why not just bump `CONFIG_HEAP_MEM_POOL_SIZE`:** Heap pool comes from `dram0_0_seg`. With DRAM already at 96.87% before the bump, adding 16 KiB of pool overflows the segment (the previous 12 KiB free is consumed by the existing build, not available for pool growth). Reverting to stack/`.bss` is net **less DRAM** because `prov-http` stack and BLE statics are paid for either way (stack frames vs. `k_malloc` of the same size), while removing the heap demand returns the budget to **`wifi_malloc`** without a DRAM cost.

**Lesson — when "move to heap" is wrong:** The ESP32 Wi-Fi adapter shares **one** Zephyr system heap with the application via **`esp_wifi_malloc_func → k_malloc`** (default, `ESP_WIFI_HEAP_SYSTEM`). Anything we **`k_malloc`** during provisioning competes for the same pool the driver needs for incoming Wi-Fi packets. Stack / `.bss` allocations do not. Until the project enables PSRAM (**`CONFIG_ESP_WIFI_HEAP_SPIRAM`** + a board with PSRAM) so the adapter can move to **`shared_multi_heap`**, large per-session provisioning scratch must stay off the system heap.

**When debugging:** if `esp32_wifi_adapter: memory allocation failed` returns, the first thing to check is whether new code added a `k_malloc` of >1 KiB during the AP/BLE active window. Confirm by temporarily reverting the new alloc and re-running the same scenario; if the flood disappears, the alloc lives in the wrong heap.

### SoftAP captive-portal observability promoted to INF (2026-04-29)

**Context:** After the heap revert silenced the **`esp32_wifi_adapter: memory allocation failed`** flood, SoftAP provisioning still timed out: phone associated, DHCP allocated **192.168.4.10**, and then the console showed nothing — only the BLE adv churn (peer connect / disconnect reason **0x13**) from background BLE scanners. Question raised: *"Are we replying to Android's connection check properly?"* Could not be answered from the logs because every captive / DNS / HTTP RX path used **`LOG_DBG`** while **`CONFIG_DUALKEY_LOG_LEVEL_PROVISIONING=3`** (info), so the entire SoftAP request/response chain was invisible at the default level.

**Direction (diagnostic, not behavioral):** Promote the four critical SoftAP-side events from **`LOG_DBG`** to **`LOG_INF`** in **`modules/esp-provisioning/src/esp_prov_run.c`**. Captive-portal handling itself is unchanged — the same **`r204_captive`** body, the same **`captive_paths[]`** match list, the same root-probe shortcut.

- **DNS RX** (line ~1086): `LOG_INF("DNS RX from %s ... qname=%s -> A 192.168.4.1")`. If this never appears after DHCP allocation, the phone never picked up our DHCPv4 DNS option (**`CONFIG_NET_DHCPV4_SERVER_OPTION_DNS_ADDRESS`**). If it appears with **`gstatic.com`** / **`connectivitycheck`** / **`apple.com`** etc., the captive-DNS poison is working.
- **HTTP TCP accept** (line ~1545): `LOG_INF("HTTP TCP accept from %s:%u (SoftAP client)")`. Confirms the phone reached **192.168.4.1:80**. If DNS RX appears but accept doesn't, the phone resolved but never opened TCP — usually means it gave up on the captive check or routed through cellular instead.
- **Captive 204 sent** (lines ~1228–1247): `LOG_INF("HTTP TX 204 captive (root probe GET /)")` and `LOG_INF("HTTP TX 204 captive (path=%s)")`. This is the direct answer to *"are we replying to Android's connection check?"* — if you see this line with **`/generate_204`** (Android), **`/hotspot-detect.html`** (iOS), **`/connecttest.txt`** or **`/ncsi.txt`** (Windows), the OS marked the network *Internet OK* and the Espressif app should be free to open **`/proto-ver`** next.
- **`/proto-ver` GET** (line ~1265): `LOG_INF("HTTP RX GET /proto-ver (Espressif app reached protocomm)")`. Milestone: after this, **`esp_prov_try_select_softap()`** stops BLE provisioning (also INF: *"Provisioning: SoftAP transport selected"*) and the rest of the flow is sec1 + protocomm.

**How to read the next log:**
- `BLE peer connect → disconnect 0x13` cycles **with no DNS RX / HTTP accept** = phone associated to SoftAP but never made a Wi-Fi-side request. Most often the phone fell back to cellular because some other captive probe path failed (check the phone's *Network details*: "no internet"). At that point, look at coexistence and whether STA reassociates on its own.
- `DNS RX qname=*.gstatic.com` → `HTTP TCP accept` → `HTTP TX 204 captive (path=/generate_204)` = captive flow is correct; if `/proto-ver` does **not** follow, the user hasn't opened the Espressif app yet (or it's hitting BLE first; check the BLE WRITE log).
- `HTTP RX GET /proto-ver` → `Provisioning: SoftAP transport selected — stopping BLE provisioning` = success path; failures from here are sec1 / protocomm and have their own WRN/ERR.

**Why DBG was not enough:** raising **`CONFIG_DUALKEY_LOG_LEVEL_PROVISIONING=4`** would surface these lines but also brings in everything else (per-byte hex previews, idle ticks, request-sizing math) and pushes us over the **`LOG_BUFFER`** budget on **`LOG_MODE_IMMEDIATE`** — already seen as `<wrn> net_if: Skipped N messages` during AP bring-up. The four promoted lines are session-rare (≤ 1 per phone action), so they don't hit the buffer ceiling.

**No code-flow changes:** captive paths list, transport auto-select, stack vs heap layout, and the **`s_tls_probe_fd`** :443 close are unchanged from the previous entry. This is purely a logging-level change so future regressions in this area answer themselves.

### idf_monitor host wedge -- garbage from non-ASCII LOG strings + LOG_MODE_IMMEDIATE byte interleave (2026-04-29)

**Symptom:** `west espressif monitor` (Python idf_monitor on Windows) freezes mid-session. The PC console stops printing while the device keeps running fine. Pressing **Ctrl+C** sometimes "declogs" it, but eventually pyserial reports `ClearCommError failed (PermissionError(13, ...))` and the COM port is unrecoverable until the cable is unplugged. Volume of data is *not* the cause -- 115200 baud is trivial for any modern host. Reproducible.

**Pattern in captured terminal output (`terminals/1.txt`):**
- Every wedge happens at a line containing the string `BLE: advertising restarted -- phone can reconnect until session timeout` (previously `--` was an em-dash `\u2014`, UTF-8 `E2 80 94`).
- At that exact line, idf_monitor's *own* banner `To exit from IDF monitor please use "Ctrl+]" or "Ctrl+C"` is spliced into the byte stream mid-line.
- A `\uFFFD` replacement char follows, then the rest of the firmware string.
- Other points in the log (e.g. line 142, 360, 443) show byte-level interleaving across threads, e.g. `<i[00:00:14.518,000] <inf> ...nf> esp_prov_ble: ...` -- one thread's `<inf>` token literally split between two threads.

**Root cause:** Two interacting facts.
1. **`CONFIG_LOG_MODE_IMMEDIATE=y`** writes each LOG_* line *synchronously from the caller context*. There is **no per-line atomicity** between threads; if a higher-priority thread runs while a lower-priority one is mid-line on the UART, the bytes interleave at the *byte* granularity. (The `Skipped N messages` warnings from `<wrn> net_if` are a separate symptom of the same byte-stream contention.)
2. The most-frequent LOG strings contained **multi-byte UTF-8 characters** (em-dash `\u2014` 3 bytes, right-arrow `\u2192` 3 bytes, non-breaking hyphen `\u2011` 3 bytes, etc. -- 174 occurrences across `src/`). When a 3-byte UTF-8 sequence gets split across thread boundaries, the resulting byte stream contains *invalid* UTF-8: a leading byte without continuations, or continuation bytes without a leader. idf_monitor's Python pipeline (`serial.tools.miniterm` -> regex line splitter -> color filter -> panic-decode -> stdout) goes through several `.decode('utf-8', ...)` and regex passes; once it sees enough garbage in a row -- specifically `\xE2` followed by `[` (timestamp open-bracket) followed by `\x80\x94` later in the buffer -- one of those passes wedges. The wedge is *deterministic* on the em-dash because that string fires every ~1 s during BLE adv churn (every disconnect/restart cycle), guaranteeing eventual byte-split.

The em-dash itself doesn't wedge a single time -- the boot-time `HID: no bond -- ...` line emits it once and the host parses it cleanly. The wedge needs *repeated* multi-byte UTF-8 emitted *frequently from one thread* while *another thread is also logging frequently*. That combination only existed once SoftAP was up: BT RX WQ ("BLE: advertising restarted") + DNS thread (`DNS RX from 192.168.4.10 ...`) + sys workqueue (`<wrn> net_if`) -- three threads logging concurrently, em-dash on the busiest one.

**Fix:** Strip *all* non-ASCII characters from `src/**/*.{c,h}` (LOG strings *and* comments, just to be safe -- comments don't emit but tools sometimes copy comment bytes into __FILE__-like macros and we don't want to relitigate this). Replacements:
- `\u2014` em-dash -> `--`
- `\u2013` en-dash -> `-`
- `\u2011` non-breaking hyphen -> `-`  (was used in "Wi-Fi" with U+2011 instead of `-`)
- `\u2192` right-arrow -> `->`
- `\u2194` left-right-arrow -> `<->`
- `\u2264` <= -> `<=`
- `\u201C\u201D` smart quotes -> `"`
- `\u2026` ellipsis -> `...`
- `\u00D7` multiplication -> `x`
- `\uFEFF` BOM -> removed
- 174 substitutions across 27 files, build size delta -52 bytes flash (ASCII shorter than UTF-8).

**Why not fix `LOG_MODE_IMMEDIATE` itself:** Switching to `LOG_MODE_DEFERRED` (line-atomic) would also fix the wedge but trades cause/effect ordering for atomicity -- a panic right after a LOG line might land in the LOG buffer and never make it to the UART before the reset. With ASCII-only output, byte interleaving is still *ugly* (lines like `<i[00:00:14.518]<inf>...nf>`) but never produces *invalid* bytes that crash a host parser. Pure-ASCII byte-mixing degrades gracefully.

**Lesson -- pure-ASCII firmware logs:** Even on a system that internally handles UTF-8 fine, the *receiving host pipeline* (idf_monitor, serial loggers, CI consumers) often has fragile UTF-8 handling. With `LOG_MODE_IMMEDIATE` (or any logging that doesn't serialize lines), multi-byte chars are an unforced error -- they will eventually split mid-sequence and produce invalid UTF-8 in the byte stream. **Stick to ASCII (`--`, `->`, `<=`, `...`)** in firmware log strings unless you've explicitly verified line-level atomicity end-to-end.

**How to spot this regression next time:** in the host log, look for the pattern `<replacement-char>` followed by ASCII text *where a non-ASCII char was supposed to be*. If you see `\uFFFD`, the host has already been handed garbage -- check the LOG strings for any non-ASCII codepoint and remove it. A one-liner check: `python -c "import os; [print(p) for r,_,fs in os.walk('src') for f in fs if f.endswith(('.c','.h')) for p in [os.path.join(r,f)] if any(ord(c)>127 for c in open(p,'r',encoding='utf-8').read())]"`.

**Confirmation (2026-04-29):** the same SoftAP repro that previously wedged at em-dash collision now runs end-to-end without a single console hang. Cited milestones from the post-fix run (`terminals/1.txt` ~lines 683-962):

- `00:01:00.426` -- `HTTP TCP accept from 192.168.4.10:56058 (SoftAP client)`
- `00:01:00.442` -- `HTTP TX 204 captive (path=/generate_204)` (Android marks Internet OK)
- `00:01:01.899` -- `HTTP TCP accept from 192.168.4.10:56064` (Espressif app opens `/proto-ver` TCP)
- `00:01:01.907` -- `Provisioning: SoftAP transport selected -- stopping BLE provisioning`
- `00:01:17.034` -- `Provisioning done: ssid="Sttars" -- STA join in 1500 ms`
- `00:01:21.093` -- `MQTT HTTP listening on STA :80` (back to normal operation)

No `\uFFFD`, no `ClearCommError`, no idf_monitor banner injected mid-line.

**Important side note -- the "SoftAP regression" reports were really host-side blindness:** the earlier 2026-04-29 entries ("SoftAP regression: prov scratch on heap starved Wi-Fi adapter", "SoftAP captive-portal observability promoted to INF") diagnosed device-side culprits (heap starvation, captive paths, socket binding) and applied genuine improvements. **But none of those was the reason the user saw "SoftAP gets stuck after DHCP".** The device was already serving 204 and `/proto-ver` correctly; the host just never *printed* those bytes because idf_monitor had already wedged on the first em-dash collision earlier in the BLE adv churn. With ASCII-only output the host pipeline survives, and the same firmware (with the heap revert + captive-portal INF logs from the previous entries) demonstrates a clean end-to-end run.

**Triage rule for "X is stuck after Y" symptoms on this host:** before hypothesising device-side stalls, **count expected milestones in the printed log**. If you expect to see `HTTP TCP accept` / `HTTP TX 204 captive` / `HTTP RX GET /proto-ver` and you see *nothing* between two firmware events that should be ~ms apart, suspect the host pipeline (idf_monitor wedge, USB driver buffer, terminal regex) **before** firmware. A simple sanity check: tail the raw COM port with **`python -m serial.tools.miniterm --rts 0 --dtr 0 COM7 115200`** for 30 s while reproducing -- if miniterm prints lines that idf_monitor doesn't, the wedge is host-side.

**Cleanup after fix (2026-04-29):** the `[H1]`/`[H2]`/`[H3]`/`[H4]` diagnostic instrumentation in `modules/esp-provisioning/src/esp_prov_run.c` was removed once HG1 was confirmed; the unused `bound_specific` local in the HTTP listener path was dropped at the same time. The captive-portal `LOG_INF` lines (`DNS RX`, `HTTP TCP accept`, `HTTP TX 204 captive`, `HTTP RX GET /proto-ver`) initially stayed because they were useful for host-pipeline triage.

**Update (2026-04-30):** after the host UTF-8 issue was fixed, those HTTP/captive/cached-scan lines became too chatty for normal product logs. Direction: demote internal HTTP accepts, captive 204, and cached scan-cache reuse to `LOG_DBG`; keep user-visible milestones at `LOG_INF` (SoftAP up, DNS/listen ready, transport selected, provisioning done/failure).

---

### Production overlay disabled stack-overflow detection (2026-04-29)

**Symptom:** BT pairing failed silently (phone connects, no SMP completion) on builds produced with `-DEXTRA_CONF_FILE=production.conf`. Same source on a dev build worked.

**Root cause:** `production.conf` set `CONFIG_STACK_SENTINEL=n`; `prj.conf` already had `CONFIG_STACK_CANARIES=n`. Both mechanisms disabled. `CONFIG_BT_RX_STACK_SIZE=11776` is marginal for sec1 Curve25519 + mbedTLS stack depth during `prov_write_ep` / SMP. A stack overflow corrupted state silently rather than faulting.

**Fix:** Drop `CONFIG_STACK_SENTINEL=n` from `production.conf` -- sentinel stays on in all builds. Bump `CONFIG_BT_RX_STACK_SIZE` from 11776 to 12288 in `prj.conf` to close the margin gap.

---

### HID suspend / ACL drain lifted out of provisioning (2026-04-30)

**Context:** `esp_prov_ble_start()` was calling `dualkey_hid_suspend_for_provisioning()` + `hog_wait_hid_acl_cleared()` and `esp_prov_routine_run()` was calling `dualkey_hid_resume_after_provisioning()`. This was a layering inversion: the provisioning subsystem owned the HID lifecycle.

**Fix:** Both calls moved to `app_coordinator_on_provisioning_started()` and `app_coordinator_on_provisioning_finished()`. Provisioning now receives a clean BT stack from the coordinator and never touches HID directly.

---

### BLE prov auto-cancel after committed peer disconnects (2026-04-30)

**Symptom:** After a BLE provisioning peer disconnected, the device kept the session open until the user pressed cancel.

**Root cause:** `CONFIG_ESP_PROV_BLE_IDLE_AFTER_DISCONNECT_SEC` defaulted to 0 (off) since an early 0x13-churn regression where background scanners caused false cancels. The `esp_prov_try_select_ble()` committed-transport predicate was added later to gate against background scanners, but the default was never re-enabled.

**Fix:** Default changed to 5 s. The cancel is only scheduled when `esp_prov_transport_choice() == ESP_PROV_TP_BLE` (committed), so background BLE scanners connecting and disconnecting without writing a protocomm endpoint are unaffected.

---

### prov LOG module consolidation (2026-04-30)

Six log module banners (`esp_prov_run`, `esp_prov_ble`, `esp_prov_sess`, `esp_prov_shared`, `esp_prov_sec1`, `prov_ctrl`) consolidated to four: `prov_ble`, `prov_softap`, `prov_session`, `prov_pkt`. The new `prov_pkt` module owns `esp_prov_trace_app()` / `esp_prov_trace_note()` (moved to `modules/esp-provisioning/src/esp_prov_trace.c`) so packet sniffing has a clean dedicated stream. All four modules still gate on `CONFIG_DUALKEY_LOG_LEVEL_PROVISIONING`.

---

### Wi-Fi retry should not re-request while STA is associating (2026-04-30)

**Symptom:** Boot logs showed repeated `Wi-Fi: STA connect requested -- re-check in 3000 ms` plus `net_wifi_mgmt: Connection request failed (-120)` before DHCP eventually arrived. One trace even showed DHCP being received while a later connect request still reported `-120`.

**Root cause:** The coordinator retried `dualkey_wifi_sta_connect_saved()` purely on a time cadence until IPv4 was ready. During the associate-to-DHCP window, Zephyr/ESP32 can report a connection already in progress (`-EALREADY` / `-120`), which is not a real failure. Treating it as failure set the yellow latch and generated unnecessary retries.

**Fix:** `wifi_sta_offline_poll()` now checks `dualkey_wifi_sta_associated()` before calling `connect_saved()`. If STA is already associating, it arms the IPv4 watch and skips the duplicate request. Normal retry still runs later if the STA never associates or DHCP never completes.

---

### Post-provision Wi-Fi handoff gap can race normal retry (2026-04-30)

**Symptom:** After provisioning success, a `Wi-Fi: STA connect requested` line appeared before `Resuming normal operation`. In the same window HID advertising resume failed with `-120`.

**Root cause:** `app_coordinator_on_provisioning_finished()` cleared `s_prov_session_active` before finishing the modal-exit work (`dualkey_hid_resume_after_provisioning()` and `resume_normal_operation()`). That allowed the coordinator's normal cycle to run `wifi_sta_offline_poll()` during the handoff gap.

**Direction:** Keep the provisioning gate active until HID resume and `resume_normal_operation()` complete. If provisioning left STA connected, the coordinator will stay quiet. If Wi-Fi goes bad after normal operation resumes, the existing retry loop handles it.

---

### Zephyr wifi_credentials is authoritative; ESP-IDF mirror is best-effort (2026-04-30)

**Symptom:** SoftAP provisioning completed and logged `Wi-Fi: credentials saved (Zephyr wifi_credentials / settings)`, then the deferred STA join failed because `esp_wifi_set_config(STA)` returned `-EIO` and `dualkey_wifi_sta_connect_credentials()` aborted before issuing `NET_REQUEST_WIFI_CONNECT`.

**Root cause:** The code treats the ESP-IDF STA config mirror (`esp_wifi_set_config`) as fatal even after the authoritative Zephyr `wifi_credentials` save succeeds. That mirror is useful for compatibility/migration, but it should not block the immediate join path.

**Direction:** Keep `dualkey_wifi_sta_save_credentials()` as the authoritative store. Make `persist_sta_config_to_nvs()` best-effort in the post-provision connect path: warn if the ESP-IDF mirror fails, but continue to issue `NET_REQUEST_WIFI_CONNECT`.

---

### BLE provisioning discoverability and BT state visibility (2026-04-30)

**Symptom:** The device logged `BLE provisioning advertising as "PROV_DualKey"` and later `BLE provisioning peer connected`, but the user could not reliably find a `PROV_DualKey` entity while scanning. Normal boot also had Wi-Fi state logs but no equivalent BT/HID state line unless advertising failed.

**Root cause:** The provisioning full name is only in the scan response; the primary advertisement carries flags plus the 128-bit Espressif provisioning UUID. Generic scanners may not show the scan-response name consistently. Separately, normal HID advertising/no-bond state logs were gated or debug-level, leaving the product log Wi-Fi-heavy.

**Direction:** Put a shortened provisioning name (for example `PROV_DK`) in the primary advertisement while keeping full `PROV_DualKey` in the scan response for the Espressif app. Add concise BT HID `LOG_INF` milestones for boot/resume/recovery: advertising when bonded, advertising off when no bond, and advertising restarted after recovery. Keep retry internals at `DBG`/`WRN`.

---

## How to use this journal

When you learn something worth keeping (symptom, cause, fix), add a short entry under the right section (or start a new dated subsection for big milestones). Write it for someone recreating the project from this repository with AI assistance: include the observed log or behaviour, the local file/config surface, and the reproducible fix. Do not depend on comparisons to material that is not included here.

**Conventions:** Use **###** headings with a **short title** and **(YYYY-MM-DD)** when the entry is time-bound. If a fix **supersedes** an older bullet, add an **Update (YYYY-MM-DD):** line rather than deleting history—unless the old text is actively misleading, then strike through or replace in place and note why.

**New contributors:** Read **Zephyr workflow — tutorial first, pin `zephyr/`** near the top (tutorial + pin **`zephyr/`**), skim the **findings digest**, then search this file for your symptom (**EXCCAUSE**, **DHCP**, **PoP**, **Android**, etc.).
