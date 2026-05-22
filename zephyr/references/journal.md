# Journal

Lab notebook for this Zephyr bring-up: problems we hit, what caused them, and how we fixed them. Think of it as a **journal of the quest**—append as you go.

**Reading order:** (1) **Zephyr workflow** — tutorial first, then pin **`zephyr/`** when switching versions. (2) **Findings digest** — table of current app fixes. (3) Dated sections below (West manifest notes, toolchain, then long-tail **EXCCAUSE** / BLE / SoftAP archaeology).

For step-by-step setup, see [env_setup.md](env_setup.md). For product and provisioning design, see [product_spec.md](product_spec.md) and [provisioning.md](provisioning.md).

**SoftAP / APSTA:** Application checklist + how to re-apply the Zephyr Wi-Fi driver patch: [esp32_wifi_apsta.md](esp32_wifi_apsta.md) and [patches/esp32-wifi-drv-apsta.patch](patches/esp32-wifi-drv-apsta.patch).

### Zephyr workflow — tutorial first, pin `zephyr/` when switching versions (2026-04-10)

**Direction / best practice:** Treat the **official Getting Started tutorial** (install dependencies, **`west init`**, **`west update`**, **`west build`** for a sample) as the baseline. That validates Python, the SDK, West, and a known-good board build before you layer product apps.

**Multiple projects or Zephyr versions:** Relying on a single “floating” **`main`** checkout is how you end up on the wrong OS revision without noticing (see **Zephyr version vs workspace reality** below). Practical approach:

1. Keep **West** + **`modules/`** driven by **`zephyr/west.yml`** at the commit you checked out.
2. When you need a **different Zephyr version for another project**, **change the distro in the `zephyr/` folder deliberately**: **`cd zephyr`**, **`git fetch`**, **`git checkout vX.Y.Z`** (or another ref), then **West topdir** → **`west update`** so modules match that manifest.
3. Rebuild apps with **`west build -p always`** (or a clean **`build/`**) after a Zephyr jump.

**Why manual checkout in `zephyr/`:** It is explicit, diffable, and matches how teams pin releases. Workspace-level manifest experiments (alternate **`west.yml`** locations) are easy to misconfigure; the tutorial + pinned **`zephyr/`** Git ref stays the reliable pattern.

**Related:** Section **West manifest at workspace topdir** below for manifest history in this repo, and **Zephyr version vs workspace reality — how to update** for **`west build -p`** vs changing **`zephyr/`** contents.

### Provisioning / SoftAP / buttons — findings digest (2026-04-10)

Cross-reference for the main fixes we validated in **`esp-ble-provisioning`** (details in the dated sections below).

| Area | Finding | Mitigation in tree |
|------|---------|-------------------|
| **Wall-clock timeout** | Millisecond Kconfig was easy to mis-set; product wanted **seconds** as an int (**0–32767**). | **`CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC`** (product **300** s = 5 min); **`prov_controller`** uses **`k_uptime_get() + sec * 1000`**. **`0`** → zero added ms (first poll cancels). |
| **Kernel heap CMake warning** | **`CONFIG_HEAP_MEM_POOL_SIZE=20480`** was **below** the Kconfig sum of **`HEAP_MEM_POOL_ADD_SIZE_*`** (e.g. **51200 + 25600 + 4096 = 80896** on esp32s3_devkitc + Wi‑Fi + BT + board). Build **forced** the higher value anyway. | Set **`CONFIG_HEAP_MEM_POOL_SIZE=80896`** in **`prj.conf`** to match the sum and silence the warning (same runtime RAM as before). |
| **mbedTLS CMake WARNING** | **`CONFIG_MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS=y`** triggers **`legacy_support.cmake`** **`message(WARNING …)`** — intentional upstream noise until PSA-only consumers. | Keep for **hostap** + **sec1** legacy includes; comment in **`prj.conf`**. Removing it needs a larger refactor, not a one-line toggle. |
| **Cancel / timeout stuck on HTTP** | **`zsock_shutdown()`** alone did not always unblock **`recv()`** on ESP32 Wi‑Fi offload; **`prov-http`** stayed in **`read_http_headers()`**. | **`prov_shutdown_http_client_socket()`**: **shutdown + `atomic_cas` + `zsock_close`** on the active client fd; accept path avoids double-close. |
| **Android “kicking” / cellular bypass** | **HTTP/1.1** captive **204** + **`Connection: close`** correlated with captive flaps again; Rust used **HTTP/1.0 204**. | Captive probes: **`HTTP/1.0 204`**, **`Content-Length: 0`** only; extra path tokens **`gen_204`**, **`captiveportal`**, **`networkcheck`**. |
| **Cancel button ignored** | (1) **`s_prov_active`** was only set when **`prov_work_handler`** started → **IRQ** saw **0** during work-queue delay. (2) IRQ-only mode **disabled** main-thread **`esp_prov_cancel()`**, which does **immediate** socket shutdown. | **`buttons_provisioning_active_set(true)`** **before** **`k_work_submit_to_queue(prov_work)`**; short press **always** calls **`esp_prov_cancel()`** when busy; IRQ remains an extra path. |
| **Early `ESP_PROV_ERR_CANCELLED` (~6 s)** | **`result=1`** is **cancel**, not **`ESP_PROV_ERR_TIMEOUT`**. Short press / GPIO IRQ right after bring-up (release bounce after long-hold start, noise) called **`esp_prov_cancel()`** / **`esp_prov_cancel_isr()`**. | **Spec default:** **`CONFIG_ESP_PROV_USER_CANCEL_COOLDOWN_MS=0`** so cancel is **immediate** (product_spec). Optional **non-zero** **`esp_prov_user_cancel_may_run()`** gate: lab debounce only. **`prov_controller`** timeout still **`esp_prov_cancel()`** ungated. |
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
| **Espressif app fails at “checking provisioning status”** | **`RespGetStatus`** used **`WifiStationState.Connecting(1)`** before apply (Rust uses **Disconnected(2)**) and, when “done”, nested **`WifiConnectedState`** with **only `ssid`** — strict clients expect **`ip4_addr`** etc. or **no** `state` oneof (Rust sends **only** `status` + `sta_state=Connected`). | **`esp_prov_pb.c`**: pre-apply GetStatus → **Disconnected**; success → **Connected** with **no** nested `WifiConnectedState` (Rust **`encode_resp_get_status`** parity). |
| **App failure after device “success” (`HTTP TX 200 aborted`)** | **`signal_finished()`** ran inside **`esp_prov_shared_dispatch_config`** before **`respond_bin()`**. **`prov_http_dns_abort()`** includes **`esp_prov_shared_is_finished()`**, so **`send_all()`** aborted and the **last encrypted prov-config bytes never left the TCP socket** — phone saw incomplete response; firmware still logged provisioning done. | **`esp_prov_shared_signal_finished()`** only after transport TX: HTTP after **`respond_bin`**, BLE after notify/buffer; dispatch only sets **`finished_out`**. |
| **BLE last step + HCI 0x16 after `RSP-BUFFERED(expect-READ)`** | **`bt_gatt_notify`** failed (no CCCD / **-EINVAL**); app uses **Read** on FF52. **`signal_finished()`** still ran immediately → **`wait_done`** → **`esp_prov_ble_stop()`** dropped the link **before** the phone read the 8-byte final response. | **`ble_cfg_finish_signal_after_read`**: if **`finished`** and **`notify != 0`**, defer **`signal_finished()`** until **`prov_read_ep`** has delivered **`offset+ret >= rsp_cfg_len`**. |
| **Zephyr style / upstream DHCP** | Ad-hoc C style in OS patches; need a single reference for **`checkpatch`** and contribute docs. | **`.cursor/rules/zephyr-coding-standards.mdc`** + pointer in **`references/env_setup.md`**. |
| **SoftAP IP vs DHCP option 6 drift** | **`AP_IP_ADDR`** / **`DHCP_BASE`** were **`#define`** in **`esp_prov_run.c`** while **`CONFIG_NET_DHCPV4_SERVER_OPTION_*`** lived in **`prj.conf`** — easy to desync DNS vs gateway. | App Kconfig **`CONFIG_ESP_PROV_SOFTAP_IPV4_*`** / **`CONFIG_ESP_PROV_SOFTAP_DHCP_POOL_BASE`**; **`CONFIG_NET_DHCPV4_SERVER_OPTION_*`** in **`prj.conf`** (Zephyr DHCP); **`strcmp`** **WRN** if DNS option ≠ gateway. |
| **DHCP opt114 naming / empty URI** | Long **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL_URI`**; empty string skips option (RFC 8910). | Naming matches **`NET_DHCPV4_SERVER_OPTION_*`** trend; empty string = off (no extra bool) — see plan / Zephyr **`Kconfig` help. |
| **HID + provisioning GATT coexistence** | Static **`BT_GATT_SERVICE_DEFINE`** registers provisioning at boot → HID + prov both in ATT; **`bt_gatt_service_*`** missing at link time without **`CONFIG_BT_GATT_DYNAMIC_DB`**. | Prov service → runtime **`bt_gatt_service_register`** / **`unregister`**; **`CONFIG_BT_GATT_DYNAMIC_DB=y`**; prov **`ble_connected`** gated by **`prov_gatt_registered`**. |
| **Second key dead + LED0 flicker with console** | **`BUTTONS_IGNORE_KEY2`** forced **`k2=false`**; USB **`LOG_IMMEDIATE`** IRQs preempted **SPI2** WS2812 bitstream → first pixel unstable. | Kconfig optional **`CONFIG_BUTTONS_IGNORE_KEY2`**; default board fragment **no longer** forces **`y`** (use Kconfig only if GPIO17 unwired). **`led_strip_update_rgb`** wrapped in **`irq_lock()`** / **`irq_unlock()`**. |
| **Prov log asymmetry (HTTP hex vs BLE)** | **`http_log_hex`** always ran for SoftAP 200 bodies; BLE only via **`esp_prov_trace_*`**. | **`http_log_hex`** gated by **`PKT_LOG`/`CONSOLE_PROBE`/`APP_TRACE`**; **`ESP_PROV_DEVELOPER_TRANSPORT`** parent for **`SOFTAP_NET_HEX`**; BLE logs SoftAP-only MSG_PEEK note. |
| **DualKey vs PROV overlap at prov entry** | **`pairing_mode`** could stay set after BT re-pair. | **`dualkey_hid_suspend_for_provisioning()`** clears **`pairing_mode`**, SMP timeout work, pairing LED modal. |
| **“DualKey” on BLE during SoftAP prov; one dim blue LED** | First HTTP prov endpoint calls **`esp_prov_try_select_softap()`** → **`esp_prov_ble_stop()`**, which used to **`dualkey_hid_resume_after_provisioning()`** → HID advertised **DualKey** while HTTP session still running. Modal blue used **`apply_rgb(..., s_led_logical_on[k])`** so one pixel could stay dim. | **`esp_prov_ble_stop()`** no longer resumes HID; **`dualkey_hid_resume_after_provisioning()`** only after **`esp_prov_routine_run()`** exits. Provisioning/pairing modal: both pixels **`apply_rgb(..., true)`**. |
| **Board `boards/*.conf` split** | **`boards/esp32s3_devkitc_procpu.conf`** duplicated APSTA / Wi‑Fi buffer tuning / dev-transport flags vs **`prj.conf`**. | Merged into **`prj.conf`**; removed the fragment — build targets one board; provisioning remains portable source. |
| **BLE prov drops immediately (HCI 0x16) + “reject connection while provisioning”** | **`hid_connected`** ran for **every** ACL; when **`hid_suspended`** (Wi‑Fi prov active) it called **`bt_conn_disconnect`** — that was the **provisioning** central, not a stray HID client. Rust **`ble_hid`** stops the HID task before prov; Zephyr must **ignore** the link, not tear it down. | **`hid_suspended`**: **`return`** only (no disconnect). |
| **BT HID layout + pairing UX (2026-04-10)** | Monolithic **`dualkey_hog.c`**; second key‑2 long‑press re‑entered repair; SMP watchdog only ran after **`connected`**; Windows centrals often expect **GAP Appearance** in AD. | Split: **`src/bt_hid/`** — **`hog_gatt.c`**, **`hog_adv.c`** (**`BT_APPEARANCE_HID_KEYBOARD`** + optional **`CONFIG_DUALKEY_BT_ADV_NAME_IN_AD`**), **`hog_conn.c`** (**`bt_conn_auth_cb`**: **`pairing_confirm`** + **`cancel`**), **`dualkey_hid.c`**. **`dualkey_bt_repair_cancel()`** when **`dualkey_hid_pairing_mode_active()`**. Pairing: **`CONFIG_DUALKEY_BT_PAIR_MODE_TIMEOUT_MS`** (5 min mode) + **`CONFIG_DUALKEY_BT_PAIR_SMP_STALL_MS`** (~30 s per ACL); **`hog_arm_pairing_session()`** / **`pairing_timer_reschedule()`**. |
| **Provisioning packet / SoftAP “sniff” logs** | Legacy per-symbol toggles; noisy on serial. | **`Kconfig`**: **`ESP_PROV_DIAG_LEVEL`** (Off / User / Extended / Packet sniffing) derives **`ESP_PROV_PKT_LOG`**, **`CONSOLE_PROBE`**, **`APP_TRACE`**, **`DEVELOPER_TRANSPORT`**, **`SOFTAP_NET_HEX`**. **`trace-app.conf`** sets **Packet sniffing**. |
| **Per-pixel WS2812 + Rust-style LED controller** | One combined Wi‑Fi+HID hue lit **both** pixels; product/Rust use **Wi‑Fi pixel vs BT pixel** independently. | **`led_app.c`**: `wifi_status_rgb` / `bt_status_rgb` (**`NET_REQUEST_WIFI_IFACE_STATUS`**, **`dualkey_hid_is_bonded`**), **`LED_PIXEL_FOR_KEY`** chain swap, internal **solid vs blink** + **`frame_to_pixels`**. |
| **Factory reset incomplete** | **`dualkey_factory_reset`** only cleared BLE bonds. | **`esp_wifi_restore()`** + **`dualkey_mqtt_settings_factory_reset()`** (`settings_save_subtree("dualkey/mqtt")`) + **`bt_unpair`** + reboot. |
| **GPIO IRQ printk flood + bounce → duplicate press edges** | **`prov_irq_log_work_fn`** ran every edge; **`fsm_poll`** emitted a **`PRESS_EDGE`** on every 0→1 without a quiet window. | **`CONFIG_BUTTONS_DEBUG_GPIO_IRQ`** (default off): no IRQ log spam; when on, **sw0/sw1** label + **200 ms** rate limit. **`CONFIG_BUTTONS_DEBOUNCE_MS`** (default **60**): min interval between accepted press edges per key. |
| **BLE prov adv `bt_le_adv_start -12` after HID** | HID **`bt_conn_disconnect`** + prov **`bt_le_adv_start`** back-to-back; controller/host not ready (**`-ENOMEM`**). | **`hog_wait_hid_acl_cleared(1500)`** after **`dualkey_hid_suspend_for_provisioning()`** in **`esp_prov_ble_start()`**. **`hid_connected`**: still **no disconnect** when suspended (provisioning phone uses same ACL rule as journal). |
| **“Nothing on console” vs hang** | No lines: wrong COM / not the USB‑JTAG CDC port; or boot never reached app. “Hang”: long **silent** stretches are often **normal** — prov routine **2 s** RF delay, **~1.5 s** HID ACL drain, then SoftAP/HTTP bring-up. **`LOG_MODE_IMMEDIATE`** + full USB TX can still **block** the caller if the host does not read. | **`CONFIG_BOOT_BANNER=y`** (kernel line); **`printk("main: init done (console alive)")`** after init; **`LOG_INF`** before **`k_sleep(2 s)`** in prov routine and before/after HID ACL wait in **`esp_prov_ble_start()`**. Use **`west espressif monitor`** on the **USB** device from **`app.overlay`** (`zephyr,console = &usb_serial`). |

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

**Change:** **`C:\Projetos\zephyrprojects\west.yml`** is the single manifest (West topdir = `zephyrprojects`). **`.west/config`:** `manifest.path = .`, `manifest.file = west.yml`. **`git init`** at the topdir tracks only **`west.yml`** + **`.gitignore`** (ignore `zephyr/`, `modules/`, `esp-ble-provisioning/`). Removed **`esp-ble-provisioning/west.yml`**. Updated [README.md](../README.md) and [env_setup.md](env_setup.md).

### West manifest back to default (`zephyr/west.yml`) (2026-04-08)

**Context / direction:** Prefer the **upstream default** layout: **`.west/config`** **`manifest.path = zephyr`**, **`manifest.file = west.yml`**. OS + module pins follow **`zephyr/`** Git state + **`west update`**.

**Change:** Removed workspace-root **`zephyrprojects/west.yml`**. Set **`.west/config`** back to **`path = zephyr`**. Refreshed [README.md](../README.md) and [env_setup.md](env_setup.md) (bootstrap uses **`west init -m … --mr v4.2.0`** as example).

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

**Likely causes:** (1) Android marks the network “no internet” and keeps app traffic on cellular until captive checks pass; (2) with **APSTA**, **`bind(INADDR_ANY)`** on TCP :80 may not match how the offload stack delivers packets to the SoftAP address (Rust binds HTTP to **`192.168.4.1`** only).

**Fix (app `esp_prov_run.c`):** Bind the HTTP listen socket to **`192.168.4.1`** first, fall back to **`INADDR_ANY`** if bind fails. Treat **`GET /`** (and **`GET /?…`**) as captive **204**. Extend captive path substrings (**`connectivitycheck`**, **`gstatic`**, **`msftconnecttest`**, etc.). Log DNS **qname** so logs show whether **`connectivitycheck.gstatic.com`** (or Private DNS bypass) is in play.

**Follow-up (still no TCP on :80 while DNS OK):** With **APSTA**, TCP to **`192.168.4.1:80`** can be routed to the **STA** `net_if` when using **`INADDR_ANY`** / default context — **`zsock_setsockopt(..., ZSOCK_SO_BINDTODEVICE, &ifr)`** on HTTP, DNS, and a **`:443`** “TLS probe” listen (accept + close; no TLS stack) after **`bind()`** to the SoftAP **netdev** name. Logs **`TCP accept on :443`** confirm HTTPS-only captive probes; **`HTTP TCP peer`** on **:80** should follow once routing is correct.

**SO_BINDTODEVICE errno=2:** Passing **`net_if_get_device()->name`** (devicetree label, e.g. **`wifi_ap`**) is wrong — **`device_get_binding("wifi_ap")`** fails → **ENOENT**. Use **`net_if_get_name(s_ap, …)`** (e.g. **`wlan1`**) with **`CONFIG_NET_INTERFACE_NAME=y`**. **`esp32_wifi_adapter: memory allocation failed`** under HTTPS/DNS load: align **`CONFIG_HEAP_MEM_POOL_SIZE`** with the Kconfig **`HEAP_MEM_POOL_ADD_SIZE_*`** sum (see **findings digest**; app uses **80896** on current board + options).

### Zephyr DHCP option 114 (RFC 8910 captive portal URI) for SoftAP HTTP :80 (2026-04-09)

**Context:** Rust **`wifi_ap`** sets **`captive_url = "http://192.168.4.1/generate_204"`** in DHCP (RFC 8910); ESP-IDF **lwIP** **`dhcpserver.c`** supports **`DHCP_OPTION_CAPTIVEPORTAL_URI`**. Upstream Zephyr **`net_dhcpv4_server`** had no option **114**, so Android was not steered to **HTTP :80** for captive checks (only **HTTPS :443** to poisoned DNS names).

**Fix:** Patch **`zephyr/subsys/net/lib/dhcpv4/`** — **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL_URI`**, encoder **`dhcpv4_encode_captive_portal_uri_option()`**, included in **Offer** and **ACK** before **END**. App **`prj.conf`:** **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL_URI="http://192.168.4.1/generate_204"`**. Re-apply from **`references/patches/zephyr-dhcpv4-captive-portal-uri.patch`** after **`west update`**. Long-term: upstream PR to Zephyr.

**Verify:** **`west build`** must use **`zephyrprojects/zephyr`** (patched tree). A separate **`C:/Projetos/zephyr`** checkout **without** this patch has **no** opt **114** in **`dhcpv4_server.c`**. **`build/zephyr/.config`** should contain **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL_URI="..."`**. At runtime, **`enable_dhcp_and_ip()`** logs **`DHCP Offer/ACK include opt114 (RFC8910): …`** when the string is non-empty. Android may still prefer **HTTPS** probes first; opt **114** does not force **:80** on all OS versions.

### SoftAP “packet” visibility (app socket layer) (2026-04-09)

**Context:** Full **Wi‑Fi / Ethernet** capture on ESP32+Zephyr needs **`NET_CAPTURE`** + IPIP export or an external sniffer — not wired in this app.

**App aid:** **`CONFIG_ESP_PROV_SOFTAP_NET_HEX=y`** (requires **`CONFIG_ESP_PROV_DEVELOPER_TRANSPORT=y`**) — **`prov_net_hexdump()`** logs every **DNS UDP** RX/TX byte; **`zsock_recv(..., ZSOCK_MSG_PEEK)`** logs first bytes on accepted **TCP :80** and **:443** without consuming HTTP/TLS data. Board fragment still enables it for bring-up; disable when done. DHCP stays invisible unless Zephyr server logs are raised.

**Update (2026-04-10):** **`http_log_hex()`** (SoftAP HTTP body preview) is gated by the same Kconfig as **`esp_prov_trace_*`** (PDU tier). BLE logs once that MSG_PEEK/DNS taps are SoftAP-only when developer transport is on.

### Android SoftAP log: only :443 + DNS, no :80 (2026-04-09)

**Symptom:** After DHCP/DNS hijack, many **`TCP accept on :443`** with **`16 03 01`…** (TLS ClientHello) and **SNI `www.google.com`** in extensions; **no** **`TCP:80`** / HTTP request lines.

**Interpretation:** Stock captive detection resolves **`www.google.com`** / **`connectivitycheck.gstatic.com`** to the AP (**poisoned DNS**), then opens **HTTPS** to those names. That hits **:443** on the ESP; there is **no** requirement that the phone opens **plain HTTP** to **`192.168.4.1`** unless the OS shows the sign-in page (DHCP opt **114** helps but is not always enough). **Espressif PoP** still expects **`http://192.168.4.1/...`** — use the app or manual HTTP.

**Misleading log:** **`HTTP: idle — no TCP accept on :80 or :443`** meant “no new connection in ~10s” (poll idle), not “lifetime zero accepts”; message updated in **`esp_prov_run.c`**.

### SoftAP: end-to-end path to PoP (proto-ver → `/prov-session`) — working recipe (2026-04-10)

**Goal:** Phone reaches **`POST /proto-ver`** then **`POST /prov-session`** (sec1 proof-of-possession) on **HTTP :80** to **`192.168.4.1`**, same as Rust / ESP-IDF expectations.

**Stack / config (checklist):**

1. **Zephyr tree:** **`zephyrprojects/zephyr`** with **DHCP option 114** patch ( **`dhcpv4_encode_captive_portal_uri_option()`** in Offer + ACK ). **`prj.conf`:** **`CONFIG_NET_DHCPV4_SERVER_OPTION_CAPTIVE_PORTAL_URI="http://192.168.4.1/generate_204"`** — boot log **`DHCP Offer/ACK include opt114 (RFC8910): …`**.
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

**Android regression (2026-04):** HTTP/1.1 **`204`** + **`Connection: close`** correlated with captive checks flapping / cellular bypass again. **Captive probes** now use **`HTTP/1.0 204`** + **`Content-Length: 0`** only (Rust **`wifi_ap`** parity); extra path substrings **`gen_204`**, **`captiveportal`**, **`networkcheck`**. Preemptive cancel still uses **`prov_shutdown_http_client_socket()`** (not header-dependent).

### `CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC` (replaces `_MS`) (2026-04-10)

**Direction:** Wall-clock limit is **`CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC`** (int **0–32767**): unit is **seconds** (5 → 5s, 32767 → 32767s). **`0`** adds **0** ms to the deadline (cancel on first controller poll). Default **30**. **`prov_controller`** uses **`k_uptime_get() + sec * 1000`**.

---

## Provisioning controller + prov-routine thread (2026-04-08)

**Symptom / context:** Session wall-clock limit and cancel should be decided **outside** the HTTP server thread so a stuck `prov-http` path does not have to self-diagnose.

**Change:** `esp_prov_routine_run()` holds the former body of `esp_prov_run()` without the outer deadline loop; `prov_controller_run_blocking()` (caller thread) creates **`prov-routine`**, joins with `K_NO_WAIT` in a 200 ms loop, and on **`CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC`** calls `esp_prov_cancel()` then returns **`ESP_PROV_ERR_TIMEOUT`**. User cancel still returns **`ESP_PROV_ERR_CANCELLED`**.

**DRAM:** Extra static stack (`CONFIG_ESP_PROV_ROUTINE_STACK_SIZE`, default 12 KiB) plus a smaller provisioning workqueue (4 KiB) overflowed **`dram0_0_seg`** by ~2.3 KiB at one point; trimming **`CONFIG_HEAP_MEM_POOL_SIZE`** below the Kconfig **minimum sum** only triggers a CMake warning and gets overridden — see **findings digest** and **`CONFIG_HEAP_MEM_POOL_SIZE=80896`** in **`prj.conf`**. If Wi-Fi scan **`k_malloc`** fails in dense RF, raise heap or lower routine stack with care vs link map.

### BLE `/prov-scan` AP list — align with Rust (cache before GATT) (2026-04-08)

**Context:** Rust `ble_prov` never runs Wi‑Fi scan during BLE: `wifi_ap::run` calls `scan_wifi_for_prov()` **before** starting the SoftAP (`wifi_ap.rs`), filling `cache_scan_results`; GATT `handle_prov_scan_write` only reads `cached_scan_results()` and `encode_resp_scan_status` always sends **scan_finished=true** with the cached count. ESP‑IDF instead starts scan from `CmdScanStart` via `wifi_prov_mgr_wifi_scan_start` (`manager.c`).

**Change (Zephyr app):** After `NET_REQUEST_WIFI_AP_ENABLE` succeeds, **`esp_prov_shared_prescan_after_ap()`** blocks until one SAP `NET_REQUEST_WIFI_SCAN` completes (same workqueue path as on-demand). **`CmdScanStart`** skips a new scan when **`s_scan_prewarmed`** is set (matches Rust BLE behaviour). Prescan remains **after** AP up to avoid the historical double-`esp_wifi_start` fault before AP enable.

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

### `wifi_apsta_mode` sample as a local scratch app (no Zephyr tree edits)

**Context:** Compare SoftAP + DHCP behaviour with upstream `samples/net/wifi/apsta_mode` without patching Zephyr or passing `EXTRA_CONF_FILE` / `DTC_OVERLAY_FILE` on the command line.

**Test location (canonical):** `zephyrprojects/scratch/wifi_apsta_mode/` — includes `boards/esp32s3_devkitc_procpu.{conf,overlay}` (second `espressif,esp32-wifi` node + `&intc` tweak for S3 DTC). **`CMakeLists.txt` sets default `BOARD` to `esp32s3_devkitc/esp32s3/procpu`** so `west build` from the app directory works without `-b`. **`prj.conf` sets `CONFIG_ESP32_PHY_MAX_TX_POWER=10`** (Kconfig floor is 10 dBm) so the DevKitC has margin vs brownout / coexistence under load; esp-ble-provisioning matches this.

**Build:**

```powershell
cd zephyrprojects/scratch/wifi_apsta_mode
west build
```

**Flash:** `west flash` from that directory after a successful build.

*(A copy may also exist under `esp-ble-provisioning/scratch/` for version control; day-to-day APSTA comparison uses the `zephyrprojects/scratch` tree.)*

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

**Fix:** Move the workspace and app under a path without spaces (for example `C:\Projetos\zephyrprojects`, not `C:\Users\Your Name\...`).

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

- **`CONFIG_ESP32_PHY_MAX_TX_POWER=10`** — next step down from Rust **11 dBm** (`esp_wifi_set_max_tx_power(40)` would match **40 × 0.25 = 10 dBm**). Zephyr SoC Kconfig only allows **10–20** dBm; use **10** on marginal USB after EXCCAUSE in `wifi` during SoftAP traffic.

**Update (Zephyr 4.4.0-rc3):** Checked **`zephyr/soc/espressif/common/Kconfig`** — **`ESP32_PHY_MAX_TX_POWER`** is unchanged: **`range 10 20`**, **`default 20`**. No new “lower than 10 dBm” Kconfig in this RC; still cap at **10** in **`prj.conf`** for minimum RF output via OS config.

Scratch / APSTA comparison: **`zephyrprojects/scratch/wifi_apsta_mode/prj.conf`** carries the **same** option so tests match the product app’s RF stress.

**Note:** On ESP32-S3, **`CONFIG_BT_CTLR_TX_PWR`** does not apply (Espressif uses **`CONFIG_BT_ESP32`**, not the Zephyr BLE Controller). SoC Kconfig **`CONFIG_ESP32_PHY_MAX_TX_POWER`** drives Wi‑Fi PHY init. For **explicit BLE** caps matching that target (ADV/DEFAULT/SCAN + connection handle 0), the app calls **`esp_ble_tx_power_set()`** from the HAL (`esp_bt.h`) after **`bt_enable()`** — see [`esp_prov_ble.c`](../src/esp_prov/esp_prov_ble.c). Power snaps to Espressif’s discrete **3 dB** steps (-24 … +21 dBm). Controller **stack** size: **`CONFIG_ESP32_BT_CONTROLLER_STACK_SIZE`** (`drivers/bluetooth/hci/Kconfig.esp32`).

---

### EXCCAUSE 28 in thread `wifi` during first SoftAP HTTP (DHCP/DNS already OK)

**Symptom (example):** Log shows **DHCP ALLOCATED**, many **DNS RX** lines from `192.168.4.x`, then first **`POST /proto-ver`**; crash **EXCCAUSE 28 (load prohibited)**, **Current thread: `wifi`**.

**Context:** Coexistence + SoftAP + HTTP paths are active; failure may be **memory corruption** (stack/heap), **concurrency**, or **vendor Wi‑Fi task** state—not necessarily application HTTP parsing.

**Mitigations without editing `esp_wifi_drv.c`:** Keep **`CONFIG_STACK_SENTINEL`**, **`CONFIG_STACK_CANARIES`**, **`CONFIG_THREAD_NAME=y`** in [`prj.conf`](../prj.conf). Use **`CONFIG_ESP32_PHY_MAX_TX_POWER=10`** (minimum in Kconfig) if crashes persist after **`POST /proto-ver`** with **`wifi`** thread and power is suspected. Increase **`CONFIG_ESP32_BT_CONTROLLER_STACK_SIZE`** (default 4096) if BLE + SoftAP stress the vendor controller task. Use **addr2line** / gdb on **PC** from the fault dump to see whether the fault is in blob, driver, or net code. Temporarily **skip BLE init** to see if the crash disappears (isolates coexistence).

---

### EXCCAUSE 28 in `__l_vfprintf` on thread **BT RX WQ** (~first BLE activity)

**Symptom:** Log shows truncated line like `esp_prov_ble: BLE p…` then **load prohibited**, **PC in `__l_vfprintf`**, **VADDR 0**, **Current thread: BT RX WQ**.

**Root cause:** With **`CONFIG_BT_RECV_WORKQ_BT`**, Zephyr runs GATT callbacks on the host **RX workqueue**; **`CONFIG_BT_RX_STACK_SIZE` defaults to 1200**. Our **`prov_write_ep()`** uses **`work[512]`** on stack and calls **`esp_prov_sec1_process_session()`**, which pulls in **mbedTLS ECDH (Curve25519)** with large stack use in [`esp_prov_sec1.c`](../src/esp_prov/esp_prov_sec1.c). That overflows the 1200-byte stack; the next **`LOG_*`** corrupts **`vfprintf`**’s state (null / bogus `%s`).

**Fix:** Set **`CONFIG_BT_RX_STACK_SIZE=8192`** in [`prj.conf`](../prj.conf) (same order of magnitude as **`CONFIG_ESP32_BT_CONTROLLER_STACK_SIZE`** for the vendor controller task).

**Same fault during a DNS burst (misread as “Wi‑Fi”):** One capture showed **EXCCAUSE 28** in **`__l_vfprintf`**, **`VADDR 0`**, right after many **`DNS RX`** lines while SoftAP + phone were active—but **Current thread: unknown**. That pattern is still **logging/stack corruption**, not `esp_wifi` TX/RX. Heavy DNS is only **coincident** (phone probes after DHCP); the **BT RX WQ** overflow (above) can surface as **`vfprintf`** on whatever runs next, and unnamed threads make the dump look ambiguous. [`esp_prov_run.c`](../src/esp_prov/esp_prov_run.c) now sets thread names **`prov-http`** and **`prov-dns`** so the next fault names the real context.

---

### BLE prov-scan: `Failed to send packet` burst when scan starts; first scan “fails” in app

**Symptom:** Right after **`prov-scan`** / **`WiFi scan queued`**, several **`esp32_wifi: Failed to send packet`** lines; Espressif app may show first scan failed (timeout / empty) even though a later status shows APs.

**Context:** `esp32_wifi_scan()` calls **`esp_wifi_start()`** + **`esp_wifi_scan_start()`** while SoftAP + BLE are active. That window contends on **`esp_wifi_internal_tx`** (beacon / coexistence). A **short defer** before **`NET_REQUEST_WIFI_SCAN`** reduces collisions with the preceding ATT exchange.

**Fix (app):** [`esp_prov_shared.c`](../src/esp_prov/esp_prov_shared.c) schedules the scan work **280 ms** after **`CmdScanStart`** and, if **`SCAN_DONE`** reports **0 AP(s)**, performs **one** automatic passive rescan after **450 ms** (`s_scan_empty_rescan_budget`). Still uses **`net_if_get_wifi_sap()`** for the driver **`scan_cb`** quirk.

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

**Design:** `esp_prov_run()` owns neither reboot nor NVS—same contract as Rust `esp_prov`. **Key 0** long hold is detected in [`src/buttons.c`](../src/buttons.c); `main.c` disables gestures, calls [`esp_prov_run_logged()`](../src/esp_prov/esp_prov_session.c) (Zephyr `LOG_MODULE` `esp_prov_sess`), then `buttons_resync()`. **Stub:** `esp_prov_run` in `esp_prov_stub.c` returns `ESP_PROV_ERR_NOT_IMPLEMENTED` until transports are linked.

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

1. **Wrong Protobuf field ordering in `RespScanStatus`.** The previous "fix" placed `scan_finished` at field 2 and `result_count` at field 3. The Rust reference (`protocomm.rs` `encode_resp_scan_status`) and the phone app both expect **field 1 = scan_finished, field 2 = result_count** (no `Status` field at position 1).

2. **Wrong architecture: WiFi scan ran during an active BLE connection.** Even with passive scan, the ESP32-S3 ignores the `dwell_time_passive` hint and uses its ~360 ms default per channel. With 14 channels that is ~5 s of radio monopolisation. During that window the phone sends 4–5 more `CmdScanStatus` ATT writes, but all are dropped by the shared radio. After its internal timeout (~5 s) the phone disconnects and shows an empty list. Confirmed by comparing with the Rust reference (`ble_prov.rs` line 364): `cached_scan_results()` — it **never** scans during BLE. The cache is populated before BLE starts, and `encode_resp_scan_status` always returns `{finished=true, count=N}` immediately.

**Fix:**

- **`esp_prov_pb.c` `esp_prov_pb_build_scan_resp_status`:** Reverted to always encode field 1 = `scan_finished`, field 2 = `result_count` (both always present; proto3 treats 0-values as absent/default, which is the correct "not done yet" state).

- **`esp_prov_shared.c`:** Added `esp_prov_shared_prescan()`: calls the existing `scan_work_fn` via the dedicated workqueue and then **blocks** (with 27 s timeout) until `scan_finished == 1`. Refactored `scan_start()` to call a shared `scan_wq_ensure_started()` helper and to short-circuit immediately if pre-scan already ran.

- **`esp_prov_run.c`:** Added `esp_prov_shared_prescan()` call right after `SoftAP` comes up, before the HTTP thread and BLE advertising start. Startup is ~5–10 s longer, but by the time the phone connects over BLE the scan cache is populated and all `CmdScanStatus` responses return `{finished=true, count=N}` without any further WiFi radio activity.

---

### SoftAP provisioning — Android routes traffic through cellular

**Symptom:** Phone connects to the `PROV_DualKey` SoftAP and gets a DHCP lease, but the HTTP provisioning protocol never starts — zero `[prov-c]` packets appear in the console log. The provisioning app times out and shows "device not responding". Android silently drops the WiFi a few seconds later.

**Root cause:** Android evaluates every new WiFi association by probing `connectivitycheck.gstatic.com`. On an isolated SoftAP that name cannot be resolved, so Android marks the network "no internet" and silently routes **all** app traffic through cellular. The provisioning app's HTTP requests to `192.168.4.1` are sent over LTE, never reach the ESP32.

Confirmed by comparing with the Rust reference (`wifi_ap.rs`), which solves this with three cooperating mechanisms:

1. **DHCP option 6 (DNS server)** — `ap_dhcp_task` sets `dns = [AP_GW]` so Android knows to ask `192.168.4.1` for DNS resolution.
2. **Minimal DNS server on UDP:53** — `ap_dns_task` responds to every A-record query with `192.168.4.1`, so `connectivitycheck.gstatic.com` resolves to the device.
3. **HTTP 204 for captive-portal probes** — `ReqKind::CaptiveCheck` → `HTTP/1.0 204 No Content` for `/generate_204`, `/hotspot-detect`, `/ncsi.txt`, etc. Android's connectivity test succeeds → network marked "has internet" → all traffic stays on WiFi.

**Fix:**

- **`prj.conf`:** Added `CONFIG_NET_DHCPV4_SERVER_OPTION_DNS_ADDRESS="192.168.4.1"` — Zephyr's built-in DHCP server encodes option 6 automatically when this Kconfig string is set.
- **`esp_prov_run.c`:** Added `dns_server_thread` (UDP:53, 2 KB stack) — minimal DNS responder that returns an A-record pointing to `192.168.4.1` for every query, same algorithm as Rust `ap_dns_task`. Added captive-check handler in `http_handle_client` that returns `HTTP/1.0 204 No Content` for Android/iOS/Windows connectivity-probe paths. DNS thread is started alongside the HTTP thread and joined at teardown.

---

### SoftAP: AP-STA joined but no DHCP — ESP32 WiFi driver never registered AP RX until *after* first STA event

**Symptom:** Log shows `AP-STA joined` but no `net_dhcpv4_server` activity, no DNS/HTTP from the phone. Not explained by ICMP probe alone (`CONFIG_NET_DHCPV4_SERVER_ICMP_PROBE_TIMEOUT=0` already set).

**Root cause (code in tree):** In `zephyr/drivers/wifi/esp32/src/esp_wifi_drv.c`, with `CONFIG_ESP32_WIFI_AP_STA_MODE`, `esp_wifi_internal_reg_rxcb(WIFI_IF_AP, wifi_esp32_ap_iface_rx)` was called only inside `esp_wifi_handle_ap_connect_event`, and only when `ap_connection_cnt` went from 0 → 1. Until that moment **no SoftAP frames were delivered into the Zephyr stack**. DHCP Discover is often sent immediately after association; it can arrive **before** the STACONNECTED path finishes or in the same race window, so the stack never sees UDP/67 and the DHCP server never logs.

**Fix:** For `CONFIG_ESP32_WIFI_AP_STA_MODE`, register `wifi_esp32_ap_iface_rx` on `WIFI_EVENT_AP_START` and unregister on `WIFI_EVENT_AP_STOP`. Remove register/unregister from STA connect/disconnect (keep `ap_connection_cnt` for bookkeeping only in AP_STA mode).

**Note:** This is a Zephyr driver change (local tree under `zephyrprojects/zephyr`); upstream or a `west` patch should carry the same diff for upgrades.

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

2. **Application lease snapshots** — in [`src/esp_prov/esp_prov_run.c`](../src/esp_prov/esp_prov_run.c), `prov_log_dhcp_leases()` walks the lease table with `net_dhcpv4_server_foreach_lease(s_ap, dhcp_lease_trace_cb, …)` on L2 join, ~0.8 s and ~2.5 s later, and on disconnect. Grep the console for **`DHCP server`** (our `LOG_INF` prefix): uptime, slot state (RESERVED / ALLOCATED), **IPv4 offered**, client id (Ethernet **MAC** when decodable), and an explicit **`assigned … (fully bound)`** line when the lease is ALLOCATED.

**Enable / level:**

- Baseline: [`prj.conf`](../prj.conf) already uses `CONFIG_LOG=y`, `CONFIG_LOG_MODE_IMMEDIATE=y`, and UART/USB console — good for ordered logs.
- Our lease lines use **`LOG_INF`** under module `esp_prov_run` (`CONFIG_LOG_DEFAULT_LEVEL` must allow INFO, typically default 3).
- Optional per-module: `CONFIG_LOG_MODULE_LEVEL` for `esp_prov_run` if you need DBG only there.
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

**Symptom:** `zephyrprojects/scratch/wifi_apsta_mode` on ESP32-S3 DevKitC (with `CONFIG_ESP32_PHY_MAX_TX_POWER=10` or `11`): phone associates to `ESP32-AP` but does not get an IPv4; console shows repeated `esp32_wifi: Failed to send packet`. Same behaviour as esp-ble-provisioning SoftAP — **rules out provisioning app logic** as the root cause.

**Root cause (bugs in `zephyr/drivers/wifi/esp32/src/esp_wifi_drv.c`, APSTA only):**

1. **AP RX:** `esp_wifi_internal_reg_rxcb(WIFI_IF_AP, …)` ran only inside `esp_wifi_handle_ap_connect_event` on the first `WIFI_EVENT_AP_STACONNECTED`. DHCP Discover can arrive immediately after 802.11 association, before that path completes, so the stack often never saw UDP/67.

2. **AP TX:** `esp32_wifi_send()` used `data->state == ESP32_AP_CONNECTED` to pick `ESP_IF_WIFI_AP` vs `ESP_IF_WIFI_STA`. In APSTA mode the **SAP** `net_if` uses `esp32_data` (first DT instance), but **`WIFI_EVENT_AP_*` had been updating `esp32_ap_sta_data.state`**. The SAP device’s `state` therefore stayed in STA-related values, so DHCP replies went out **`ESP_IF_WIFI_STA`** and `esp_wifi_internal_tx` failed.

3. **STA vs SAP state on wrong `esp32_wifi_runtime`:** `WIFI_EVENT_STA_*` updated **`esp32_data`**, while `esp32_wifi_connect()` runs on the STA `net_if` and reads **`dev->data` → `esp32_ap_sta_data`**. After `WIFI_EVENT_STA_START`, `esp32_ap_sta_data.state` was never `ESP32_STA_STARTED`, so `esp32_wifi_connect()` hit **“Wi‑Fi not in station mode”** and returned **after** a second **`esp_wifi_start()`** — the same class of radio restart that hides the SoftAP SSID (see `apsta_mode` calling `connect_to_wifi()` right after AP enable).

**Fix (local Zephyr tree):** `ESP32_WIFI_STA_RUNTIME` / `ESP32_WIFI_SAP_RUNTIME` macros: STA events and STA connect/disconnect helpers update `esp32_ap_sta_data` in APSTA mode; AP events update `esp32_data`. Add `iface_is_sap` in `esp32_wifi_init`; `esp32_wifi_send` uses it in APSTA mode. Register AP RX on `WIFI_EVENT_AP_START`, unregister on `WIFI_EVENT_AP_STOP`. Non-APSTA build unchanged (both macros → `&esp32_data`).

**Scratch `prj.conf`:** `CONFIG_SYSTEM_WORKQUEUE_STACK_SIZE=4096` added so AP_START / IPv6 on sysworkq does not overflow (matches main app).

**Carry forward:** Submit upstream or keep a `west`/patch file so updates do not drop the diff.

**Verified (2026-04-08):** After the full driver fix set (SAP/STA state on correct `esp32_wifi_runtime`, `iface_is_sap` TX, AP RX on `AP_START`, scratch `CONFIG_SYSTEM_WORKQUEUE_STACK_SIZE=4096`), **`zephyrprojects/scratch/wifi_apsta_mode`** shows **ESP32-AP** and behaviour matches expectations; provisioning app path unblocked as well.

---

### EXCCAUSE 28 after prescan — SAP interface IPv4 config wiped by STA scan

**Symptom:** After `esp_prov_shared_prescan()` completes successfully (5 APs found), the system crashes with `EXCCAUSE 28 (load prohibited) VADDR 0x13` inside `enable_dhcp_and_ip()` at `net_if_ipv4_set_gw(s_ap, ...)`.

**Root cause:** `s_ap = net_if_get_wifi_sap()` was called **before** the prescan. On the ESP32-S3 the STA and SAP interfaces share internal driver state. Activating STA mode during scan wipes the SAP interface's `config.ip.ipv4` pointer to NULL. `net_if_ipv4_set_gw` then dereferences `NULL->gw` at offset 0x13 → load prohibited.

**Fix:**

- **`esp_prov_run.c`:** Moved `esp_prov_shared_prescan()` **before** `net_if_get_wifi_sap()` and all SAP IP/DHCP setup. The scan no longer stomps on an already-configured interface. Event callback registration also moved to after the prescan.
- **Board conf:** Lowered `CONFIG_ESP32_PHY_MAX_TX_POWER` from 14 to 10 dBm to reduce power draw and RF interference on the shared radio (Rust reference uses 11 dBm via `esp_wifi_set_max_tx_power(44)`).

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

- **Path matching:** Request line can be `GET /proto-ver?transport=softap HTTP/1.1`. Exact `strcmp(path+1, "proto-ver")` failed → 404. Now `path_matches()` accepts `?query` like Rust `classify()`.
- **Missing `Content-Length`:** Treated as `clen < 0` → no HTTP response. Empty POST bodies often omit the header; default to `0`.
- **Case-insensitive `Content-Length`:** Some stacks send `content-length:`.
- **`proto-ver` body:** Add `"sec_patch_ver":0` to match ESP-IDF `wifi_provisioning` / Rust `PROTO_VER_JSON`. Respond with **`Content-Type: application/octet-stream`** (Rust `send_ok`), not `application/json`.
- **`/prov-session` errors:** Rust returns 4-byte Sec0 fallback `10 00 52 00` on parse/handshake issues; we previously sent nothing → client error.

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

**Files changed:** `src/esp_prov/esp_prov_run.c` (removed prescan call + updated comment), `src/esp_prov/esp_prov_shared.c` (removed `esp_prov_shared_prescan()` function), `src/esp_prov/esp_prov_internal.h` (removed declaration).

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

**Fix:** Raise DNS thread stack to **8192** in [`esp_prov_run.c`](../src/esp_prov/esp_prov_run.c). Optional: rate-limit or downgrade DNS query logging under load.

**Update:** DNS stack is now **Kconfig** `CONFIG_ESP_PROV_DNS_STACK_SIZE` default **16384**; HTTP worker default **12288**; broader `prj.conf` bumps (main 16k, syswq/net 8k, BT 12k, scan WQ 8k) — see git history / `prj.conf`.

---

### SoftAP prov-scan: empty list + `Failed to send packet` (passive scan under APSTA)

**Symptom:** After `/prov-session`, `/prov-scan` runs; logs show **`esp32_wifi: Failed to send packet`** then **`WiFi passive scan started`**; Espressif app shows **no Wi‑Fi networks** (refresh unchanged).

**Cause:** **Passive** scan only hears beacons. Under **SoftAP + BLE + coexistence**, channel hops and TX contention often yield **zero BSSIDs** even though the scan “completes”. Driver TX errors during that window make it worse.

**Fix (app):** Use **`WIFI_SCAN_TYPE_ACTIVE`** in [`esp_prov_shared.c`](../src/esp_prov/esp_prov_shared.c), **longer** start defer (**900 ms**), **two** empty-result retries spaced **800 ms**, **`max_bss_cnt` = cache size**, and raise **`CONFIG_ESP32_WIFI_DYNAMIC_TX_BUFFER_NUM`** to **96** on the S3 board `.conf`.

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

**Symptom:** Buttons felt inert during provisioning (no cancel, no LED) until long after bring-up.

**Cause:** **`esp_prov_user_cancel_may_run()`** is **false** until **`s_user_cancel_ok_after_ms`** is set at “Provisioning session ready” **and** **`CONFIG_ESP_PROV_USER_CANCEL_COOLDOWN_MS`** elapses after that. Before then, short-press cancel was a **silent no-op** (no log). IRQ path same gate.

**Fix:** **`LOG_INF`** when provisioning is busy but cancel is ignored (“wait for session ready + cooldown”). Reset **`s_user_cancel_ok_after_ms = -1`** on all **`esp_prov_routine_run`** exit paths.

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

**Direction:** **`buttons.c`** only reports **`button_event_t`**. **`app_coordinator.c`** is the policy hub: inputs (button events, **`k_uptime`** phases for boot Wi‑Fi, **`app_provisioning_is_busy()`**) are interpreted there; outputs are explicit commands (**`dualkey_led_*`**, **`dualkey_wifi_sta_*`**, **`k_work_submit`**, HID/MQTT). It decides provisioning start/cancel, BT re-pair start/cancel, factory reset, boot STA join from NVS, and normal short-press behavior (**`policy_key_short_press`** → **`dualkey_led_set_key_logical()`** + MQTT). Thin helpers (**`dualkey_wifi_sta.c`**) perform **`net_mgmt`** / **`esp_wifi_get_config`** only — no product rules. **`led_app`** exposes imperative **`dualkey_led_set_key_logical(key, on)`**; **`dualkey_led_toggle_key`** removed from the public API. **`app_provisioning_is_busy()`** and **`app_coordinator_init` / `app_coordinator_run_step`** live in the coordinator; **`app_hooks.h`** includes **`app_coordinator.h`**. **`main.c`** is bring-up + **`while (1) app_coordinator_run_step()`**.

**Provisioning LED end:** **`esp_prov_run_logged()`** returns **`esp_prov_result`**; **`prov_work_handler`** calls **`app_coordinator_on_provisioning_finished(result)`** for every terminal return (**OK**, **timeout**, **cancel**, other errors). Product policy clears the provisioning modal LED in that hook (same path for success and timeout unless you branch on **`result`**).

### User cancel cooldown vs product_spec (2026-04-14)

**Context:** **`rust-mqtt-dualkey/references/spec/product_spec.md`** states Wi‑Fi provisioning ends on **5 min timeout** or **button 1 pressed (cancel)** — **no** “wait for session ready + cooldown” delay.

**Direction:** **`prj.conf`** sets **`CONFIG_ESP_PROV_USER_CANCEL_COOLDOWN_MS=0`** ( **`Kconfig` default 0** ). Non-zero remains available **only** as optional debounce for bring-up noise; it **deviates** from the published product behavior.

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

---

### MQTT client + STA HTTP config page (2026-04-10)

**Context:** Product spec calls for Home Assistant–style MQTT (**PRESS** on button topics, **ON**/**OFF** on LED state topics), NVS-backed broker settings, and a minimal LAN config URL (device STA IPv4, port 80), separate from SoftAP provisioning HTTP.

**Implementation (app only):**
- **`dualkey/mqtt` settings tree** — `SETTINGS_STATIC_HANDLER_DEFINE` for host, port, user, pass, client, tls (`mqtt_settings.c`).
- **`dualkey_mqtt` thread** — plain TCP MQTT 3.1.1, `getaddrinfo()` for broker host, `k_msgq` for publish requests (drops when offline/full). **TLS** flag stored but **not implemented** (log + skip connect if tls=y). Fixed topics: `dualkey/button/{0,1}/action` (**PRESS**), `dualkey/led/{0,1}/state` (**ON**/**OFF**, retain on LED).
- **`mqtt-http` thread** — listens on STA **:80** with **`SO_BINDTODEVICE`**; GET form / POST save → `settings_save_subtree`; **303** to **`/?saved=1`**.
- **Button path** — after `dualkey_led_toggle_key`, `dualkey_mqtt_publish_press` + `dualkey_mqtt_publish_led` when not provisioning. **Auto-off** publishes **OFF** via `dualkey_mqtt_publish_led` from `led_app.c`.

**Kconfig / heap:** `CONFIG_HEAP_MEM_POOL_ADD_SIZE_GETADDRINFO` is not user-settable in Zephyr 4.4 — rely on raised **`CONFIG_HEAP_MEM_POOL_SIZE`** (build may enforce a minimum, e.g. **81984**). **`CONFIG_ZVFS_OPEN_MAX`** raised (HTTP listen + MQTT + DNS sockets).

---

### USB Serial/JTAG monitor “hangs”; older firmware seemed fine (2026-04-14)

**Symptom:** `west espressif monitor` stops showing new lines around early boot (e.g. after BAS); **Ctrl+C** / **Ctrl+]** may not exit until the COM handle errors (e.g. unplug). **LED and BLE HID still work.** Swapping USB cables did not help.

**Context:** Console is **on-chip USB Serial/JTAG (CDC)** (`app.overlay`); not a separate UART. **Older** builds had *more* intentional serial noise (`CONFIG_ESP_PROV_PKT_LOG` / `CONFIG_ESP_PROV_CONSOLE_PROBE` were on in early commits); **current** `prj.conf` turns those **off** — so the regression is **not** explained by “more printk than before” from provisioning taps alone.

**Plausible cause:** Heavier **always-on** stacks in newer firmware (Wi‑Fi **AP+STA**, MQTT + POSIX sockets + DNS, HID + BAS + DIS, larger heaps / BT stacks, coexistence) increase **IRQ load and scheduling contention**. That can (a) make **USB CDC TX** less timely so the host sees a **stalled** stream, and/or (b) leave **pyserial** blocked in a **long `read()`** so the monitor process does not process **SIGINT** until the read fails — **looks like** a hang without the MCU being dead. Not mutually exclusive with **Windows CDC** quirks.

**What to try:** **Git bisect** between a known-good commit and **HEAD** to correlate with a specific change. **A/B** builds: temporarily disable **MQTT init**, or narrow Wi‑Fi (if product allows) to see if monitor stays responsive.

**App toggle:** **`CONFIG_DUALKEY_CONSOLE_HEARTBEAT`** — dedicated **`console-hb`** thread + **`printk`** (see **`main.c`**). If lines **stop** while LEDs/HID still run → USB/CDC or **`printk`** path; if they **continue** → earlier silence was **idle**.

**Stack vs “console locked” (2026-04-14):** **`CONFIG_LOG_MODE_IMMEDIATE`** runs **`vfprintf`** on the **caller’s** stack. Deep BT/net/prov paths + **`LOG_INF`** can blow stacks or **smash adjacent memory** before **`STACK_SENTINEL`** trips — in theory corrupting **printk** / USB state while HID still works. Mitigation: raised **`MAIN_STACK_SIZE`**, **`SYSTEM_WORKQUEUE_STACK_SIZE`**, **`PROV_WQ_STACK_SIZE`**, **`console-hb`** stack; optional **`CONFIG_THREAD_STACK_INFO`** + **`CONFIG_INIT_STACKS`** (commented in **`prj.conf`**) for high-water. **DRAM** is then very tight (~**99.7%** dram0) — watch **`k_malloc`** failures. Alternative experiment: **`CONFIG_LOG_MODE_DEFERRED`** (formatting on log thread; different ordering/latency).

### BLE PoP / sec1 — git forensics vs working commits (2026-04-14)

**Context:** Espressif app reports Proof of Possession failure; user recalled BLE prov **used to work** on committed trees.

**Findings:** **`esp_prov_sec1.c`** (Curve25519 + PoP XOR + cmd0/cmd1) is **byte-identical** between **`5f8339c`** (“all working”), **`8a6f675`** (HEAD), and the **current working tree** — no crypto/PoP regression in source. **`5f8339c..8a6f675`** also shows **no** change to **`esp_prov_ble.c`** **`prov_write_ep`** session path (same **`RSP_MAX`**, **`ESP_PROV_DEFAULT_POP`**, prepare/execute handling).

**What changed only in uncommitted work:** **`esp_prov_ble.c`** moved from **`BT_GATT_SERVICE_DEFINE`** to **`bt_gatt_service_register`** + **`prov_gatt_registered`** gate in **`ble_connected`**, HID ACL drain, and **`esp_prov_bt_enable()`** gained **`settings_load()`**; **`prj.conf`** gained **`CONFIG_BT_GATT_DYNAMIC_DB`**, **`CONFIG_BT_SETTINGS`**, **`CONFIG_SETTINGS`**, **`CONFIG_BT_DEVICE_NAME_DYNAMIC`**, default name **DualKey**, etc. If PoP fails **only** on that branch, bisect/revert those integration changes first; if it also fails on **`git checkout 8a6f675`** clean build, look outside **`esp_prov_sec1`** (phone PoP string, RF/stack, or capture **`sec1 verifier mismatch`** / **`reject len=… offset=…`** logs).

### Wi‑Fi LED not green after provisioning (2026-04-14)

**Symptom:** After successful Espressif provisioning, WS2812 Wi‑Fi pixel stayed non‑green.

**Root cause:** **`wifi_status_rgb()`** in **`led_app.c`** turns green only when **`sta_has_ipv4()`** is true. Provisioning returned SSID/PSK but the app never called **`NET_REQUEST_WIFI_CONNECT`** on the STA interface after the session ended (by design we avoided STA connect **during** `esp_prov_routine_run()` while SoftAP was active — see **`references/esp32_wifi_apsta.md`**).

**Fix:** In **`esp_prov_session.c`**, on **`ESP_PROV_OK`**, schedule **`NET_REQUEST_WIFI_CONNECT`** (via **`dualkey_wifi_sta_connect_credentials()`**) on the system workqueue after **`STA_AFTER_PROV_DELAY_MS`** (~1.5 s) so AP teardown finishes first; **`k_work_cancel_delayable`** at the start of **`esp_prov_run_logged()`** cancels a pending join if the user starts another provisioning session. Open = empty PSK + **`WIFI_SECURITY_TYPE_NONE`**, else **`WIFI_SECURITY_TYPE_PSK`**. **`CONFIG_ESP32_WIFI_STA_AUTO_DHCPV4=y`** supplies DHCP for **`sta_has_ipv4()`**.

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

**Update (2026-04-15):** STA join logic lives in **`dualkey_wifi_sta.c`** (no policy). **`app_coordinator.c`** runs a boot state machine (**`CONFIG_DUALKEY_WIFI_BOOT_DELAY_MS`** then **`CONFIG_DUALKEY_WIFI_BOOT_IPV4_TIMEOUT_MS`**): if NVS has a saved SSID, it issues **`dualkey_wifi_sta_connect_saved()`**; on IPv4 timeout it commands **`dualkey_led_set_wifi_degraded(true)`** (yellow Wi‑Fi pixel until IPv4 or cancel). Provisioning start calls **`wifi_boot_cancel()`** so the coordinator remains the only place that decides boot vs session behavior.

**Second session BLE churn (2026-04-14):** If the user starts provisioning again while the STA is still on the home network from the previous run, **BLE + SoftAP + STA** coexistence can produce rapid **HCI 0x13** disconnects until session timeout. Mitigation: **`NET_REQUEST_WIFI_DISCONNECT`** on the STA interface at the start of **`esp_prov_run_logged()`** (after canceling deferred STA connect).

### BLE sec1 `compute_shared -141` (2026-04-14)

**Symptom:** Log **`esp_prov_sec1: compute_shared -141`** during provisioning session (cmd0), not **`sec1 verifier mismatch`**.

**Root cause:** **`-141`** is **`PSA_ERROR_INSUFFICIENT_MEMORY`** (`psa/crypto_values.h`) — **`mbedtls_ecdh_compute_shared`** → **`mbedtls_ecp_mul`** failed because the **PSA / mbedTLS path could not allocate** (kernel heap or PSA-internal pool), not because PoP or Curve25519 math was wrong.

**Fix / direction:** Raise **`CONFIG_HEAP_MEM_POOL_SIZE`** (watch **`dram0_0_seg`** link limit), or defer heavy heap users (e.g. MQTT, extra sockets) until after provisioning; reduce concurrent Wi‑Fi scan/AP load if **`k_malloc`** failures appear elsewhere. **`esp_prov_sec1.c`** logs a dedicated line when **`err == PSA_ERROR_INSUFFICIENT_MEMORY`**.

---

## How to use this journal

When you learn something worth keeping—symptom, cause, fix—add a short entry under the right section (or start a new dated subsection for big milestones). Future you (and teammates) will thank you.

**Conventions:** Use **###** headings with a **short title** and **(YYYY-MM-DD)** when the entry is time-bound. If a fix **supersedes** an older bullet, add an **Update (YYYY-MM-DD):** line rather than deleting history—unless the old text is actively misleading, then strike through or replace in place and note why.

**New contributors:** Read **Zephyr workflow — tutorial first, pin `zephyr/`** near the top (tutorial + pin **`zephyr/`**), skim the **findings digest**, then search this file for your symptom (**EXCCAUSE**, **DHCP**, **PoP**, **Android**, etc.).
