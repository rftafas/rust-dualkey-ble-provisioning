# Provisioning — implementation reference

WiFi provisioning delivers credentials (SSID + passphrase) to the device using the
Espressif **protocomm** protocol. The protocol is transport-agnostic; the
same protobuf messages run over GATT characteristics (BLE transport) or HTTP POST
bodies (SoftAP transport). The **ESP BLE Provisioning** app supports both.

User-facing behavior and modes: [product_spec.md](product_spec.md). Build and flash: [env_setup.md](env_setup.md). Lab notes (problems and fixes): [journal.md](journal.md). Firmware sources: [`../src/`](../src/).

---

## Subsystems (ownership + logging)

Firmware is grouped into **six** subsystems. Each has its own Zephyr **compile-time** log level via `CONFIG_DUALKEY_LOG_LEVEL_*` in Kconfig (see **DualKey — subsystems and logging**). Optional future layout (not required today):

| Subsystem | Kconfig level | Typical sources |
|-----------|----------------|-----------------|
| **1 — Provisioning** | `DUALKEY_LOG_LEVEL_PROVISIONING` | `src/esp_prov/*` |
| **2 — Pairing** | `DUALKEY_LOG_LEVEL_PAIRING` | `hog_conn.c` (SMP / bond policy) |
| **3 — MQTT + config HTTP** | `DUALKEY_LOG_LEVEL_MQTT` | `dualkey_mqtt.c`, `mqtt_http.c`, `mqtt_settings.c` |
| **4 — BLE HID** | `DUALKEY_LOG_LEVEL_BLE_HID` | `hog_gatt.c`, `hog_adv.c`, `dualkey_hid.c` |
| **5 — App controller** | `DUALKEY_LOG_LEVEL_APP_CONTROLLER` | `main.c`, `app_coordinator.c`, `dualkey_wifi_sta.c` |
| **6 — Platform** | `DUALKEY_LOG_LEVEL_PLATFORM` | `buttons.c`, `led_app.c`, `app_wdt.c` |

**Global ceiling:** `CONFIG_LOG_MAX_LEVEL` must be at least as high as the highest subsystem level (typically **4** if any domain uses debug).

---

## Session controller vs provisioning routine

**Public API:** `esp_prov_run()`, `esp_prov_run_logged()` (returns **esp_prov_result**), `esp_prov_cancel()` (thread), `esp_prov_cancel_isr()` (ISR-safe), and `CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC`.

**Implementation:** Protocomm (SoftAP, DHCP, DNS, `prov-http` / `prov-dns`, BLE, sec1, shared dispatch) runs in **`esp_prov_routine_run()`** on thread **`prov-routine`** (`CONFIG_ESP_PROV_ROUTINE_STACK_SIZE`). The **caller** of `esp_prov_run()` (e.g. the app provisioning workqueue) runs **`prov_controller_run_blocking()`**: it polls `k_thread_join()` and compares `k_uptime_get()` to the session deadline. When the deadline expires, the controller calls **`esp_prov_cancel()`** and maps the outcome to **`ESP_PROV_ERR_TIMEOUT`** (user cancel without expiry remains **`ESP_PROV_ERR_CANCELLED`**).

**Why:** The HTTP server thread spends most of its time blocked in `poll` / `recv`. Detecting a wedged server from inside that thread is brittle; an **external** deadline + cancel + join is a single place to “pull the plug.”

**Software vs hardware watchdog:** Session timeout is **software liveness** (uptime + cancel), not the SoC **`wdt`**. A hardware watchdog detects CPU starvation / deadlock, not “phone never completes protocomm.” Optionally, a product may install a **WDT callback** (SoC-dependent) to call `esp_prov_cancel()` from an ISR for last-chance teardown before reset; tune feed interval vs `CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC`.

**DRAM:** Splitting stacks adds static RAM vs running the whole session on one 12 KiB workqueue; this app trims `CONFIG_HEAP_MEM_POOL_SIZE` to link on ESP32-S3 (see [journal.md](journal.md)).

**Single active transport:** The phone app chooses SoftAP or BLE before meaningful protocomm traffic. The firmware mirrors that: **the first path to “commit” wins** — BLE GATT connect selects BLE and stops **SoftAP HTTP/DNS** (listen sockets torn down); the **AP interface itself stays up** until the session ends so **`NET_REQUEST_WIFI_SCAN` always uses the SAP net_if** (required by the Espressif Zephyr driver; STA-based scan faulted the `wifi` thread). The first real HTTP provisioning request (`/proto-ver`, `/prov-session`, etc., **not** captive `/generate_204`) selects SoftAP and stops BLE. Session teardown still disables the AP.

---

## Current transports: SoftAP (HTTP) + BLE (GATT), concurrent

**Implementation (Zephyr):** Lives under [`../src/`](../src/) — SoftAP + HTTP + DNS, BLE GATT provisioning service, shared protocomm/sec1. Both are brought up briefly until **one transport is chosen** (see above); credentials still flow through the same shared layer on the winning transport.

When **button 1 alone** is held **~3 s** (threshold via Kconfig or constant):

1. BLE HID is stopped so the radio can run provisioning.
2. The device does a one-shot WiFi scan (to populate `/prov-scan` results on the SoftAP path).
3. **SoftAP:** WiFi **AP mode** with SSID **`PROV_DualKey`** at the gateway from **`CONFIG_ESP_PROV_SOFTAP_IPV4_*`** (default 192.168.4.1/24), DHCP on UDP 67 (pool base **`CONFIG_ESP_PROV_SOFTAP_DHCP_POOL_BASE`**), HTTP on TCP 80. Zephyr DHCP server sets option 6 (DNS) and RFC 8910 option 114 (captive portal URI) via **`CONFIG_NET_DHCPV4_SERVER_OPTION_*`** in **`prj.conf`**; keep those strings aligned with the gateway address.
4. **BLE:** Advertises **`PROV_DualKey`** with the Espressif provisioning service UUID; GATT endpoints mirror protocomm.
5. The phone uses the **ESP BLE Provisioning** app with **SoftAP** or **BLE** transport and PoP **`abcd1234`**.
6. The app exchanges protocomm messages (HTTP POST or GATT writes); after sec1, the device receives the target SSID and password, then the firmware **reboots** when the provisioning session ends.

**QR code payload (SoftAP)** (scan in the app instead of searching manually):

```
{"ver":"v1","name":"PROV_DualKey","pop":"abcd1234","transport":"softap"}
```

**QR payload (BLE)** uses the same `name` with `"transport":"ble"`.

### HTTP endpoints

Each protocomm endpoint is a `POST` to the corresponding path. Request and
response bodies are raw protobuf bytes (binary, not JSON), encrypted with
AES-256-CTR after the sec1 handshake.

| Endpoint        | Path             | Role                                     |
|-----------------|------------------|------------------------------------------|
| `proto-ver`     | `/proto-ver`     | Protocol version JSON (unencrypted)      |
| `prov-session`  | `/prov-session`  | sec0/sec1 handshake                      |
| `prov-config`   | `/prov-config`   | WiFi SetConfig / ApplyConfig / GetStatus |
| `prov-scan`     | `/prov-scan`     | WiFi scan results                        |

Response header: `HTTP/1.0 200 OK` with `Content-Type: application/octet-stream`.

### Exit conditions

| Event | Action |
|-------|--------|
| `GetStatus` received after `ApplyConfig` | Save credentials → reboot |
| 5-minute timeout | Reboot (credentials unchanged) |
| Button 1 press during ignore window | Reboot |

After provisioning ends for any reason the device **always reboots** (product requirement): SoftAP and related stack state are torn down and a clean boot restores normal STA operation.

---

## Protocol layer: protocomm + sec1

The protocol is identical across BLE and SoftAP transports. Shared logic should be **transport-agnostic** and work on raw byte slices (C modules under [`../src/`](../src/)).

### sec1 — security 1 handshake

Implements the Espressif sec1 session establishment (Curve25519 key exchange +
PoP-derived AES-256-CTR):

1. **Cmd0 / Resp0** — client sends its Curve25519 public key; device responds with its
   public key and a random nonce.
2. **Cmd1 / Resp1** — client sends AES-CTR-encrypted device public key (proof of
   shared secret and PoP); device responds with AES-CTR-encrypted client public key.
3. After step 2, both sides hold the same AES-256-CTR keystream starting at byte 64
   (`PostHandshakeCipher`). All subsequent messages are encrypted in-place.

Illustrative C-style API (actual names live in [`../src/`](../src/)):

```c
/* After prov-session: decrypt/encrypt application payloads */
int sec1_handle_session(const uint8_t *req, size_t req_len,
                        struct sec1_session *state,
                        uint8_t *resp, size_t *resp_len,
                        const char *pop);

const struct post_handshake_cipher *sec1_post_handshake_cipher(
                        const struct sec1_session *state);
void cipher_apply(struct post_handshake_cipher *c, uint8_t *buf, size_t len);
```

### protocomm — WiFi config and scan

Handles message types on `prov-config` and `prov-scan` (after decryption):

| Message | Handler | Response |
|---------|---------|----------|
| `CmdSetConfig` | store SSID + passphrase | `RespSetConfig` (success) |
| `CmdApplyConfig` | signal apply | `RespApplyConfig` (success) |
| `CmdGetStatus` | report connected/not | `RespGetStatus` |
| `CmdScanStart` / `CmdScanStatus` / `CmdScanResult` | read cached scan | `RespScan*` |

Config and scan handlers consume and return plain bytes; the caller encrypts/decrypts with `PostHandshakeCipher`.

---

## WiFi scan cache

Before switching to AP mode, firmware briefly runs WiFi in STA mode, performs a scan, and caches results (e.g. up to 16 entries) for `/prov-scan` so the provisioning app can list nearby networks.

---

## Dual transport status

**Target behavior:** SoftAP and BLE provisioning run **concurrently**. Whichever side completes the credential exchange first ends the session; the device saves WiFi credentials (if any) and reboots.

---

## Future: reusable Zephyr module

The provisioning machinery (sec1, protocomm, DHCP server, HTTP server, BLE GATT
server) is a natural candidate for a **reusable Zephyr module** or small out-of-tree library.

**Application responsibility:**

- Define a *trigger* — e.g. button long-hold, GPIO, empty credentials on boot.
- Choose one or more *transports* — SoftAP, BLE, or both.
- Provide stack integration (WiFi AP/STA, Bluetooth peripheral).
- On success: persist credentials and reboot; on timeout/cancel: reboot per product spec.

**Module responsibility:**

- sec1 session negotiation.
- protocomm WiFi config and scan encoding/decoding.
- HTTP server (SoftAP transport).
- GATT server (BLE transport).
- DHCP server (SoftAP transport).
- WiFi scan before provisioning starts.
- Session timeout.

Sketch of orchestration (pseudocode):

```c
struct prov_options {
    const char *device_name;  /* "PROV_DualKey" */
    const char *pop;          /* "abcd1234" */
    int32_t timeout_ms;       /* e.g. 300000 */
};

int provisioning_run(const struct prov_options *opt,
                     struct net_if *ap_if,
                     struct bt_conn *ble_ctx);
/* On success: NVS write + sys_reboot(); on timeout: sys_reboot() */
```

---

## Reference: ESP-IDF example (upstream)

The authoritative C flow for the same protocol is the [ESP-IDF `wifi_prov_mgr` example](https://github.com/espressif/esp-idf/blob/master/examples/provisioning/wifi_prov_mgr/main/app_main.c) — use as a behavioral reference; this Zephyr project does not require vendoring that file.

---

## Further reading

- [product_spec.md](product_spec.md) — user-facing provisioning + product modes
- [env_setup.md](env_setup.md) — Zephyr build and flash
- [ESP-IDF provisioning](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/wifi_provisioning.html)
- [ESP-IDF protocomm](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/protocomm.html)
- [esp-idf-provisioning-android](https://github.com/espressif/esp-idf-provisioning-android) — app source; protocomm message shapes
