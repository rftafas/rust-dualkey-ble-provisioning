# Provisioning — implementation reference

WiFi provisioning delivers credentials (SSID + passphrase) to the device using the
Espressif **protocomm** protocol.  The protocol is transport-agnostic; the
same protobuf messages run over GATT characteristics (BLE transport) or HTTP POST
bodies (SoftAP transport).  The **ESP BLE Provisioning** app supports both.

---

## Current transport: SoftAP (HTTP)

**Code:** `app/src/wifi_ap_prov.rs`, `app/src/esp_prov/` (`protocomm.rs`, `sec1.rs`).

When button 1 is held for 10 s:

1. The device does a one-shot WiFi scan (to populate `/prov-scan` results).
2. WiFi is switched to **AP mode** with SSID **`DualKey`** at **192.168.4.1/24**.
3. A DHCP server is started on UDP port 67 (`edge-dhcp`).
4. An HTTP server listens on TCP port 80.
5. The phone opens the **ESP BLE Provisioning** app, selects **SoftAP** transport, and connects
   to the `DualKey` network.
6. The app exchanges protocomm messages over HTTP POST; the device validates the PoP PIN
   (`abcd1234`), receives the target SSID and password, and reboots.

**QR code payload** (scan in the app instead of searching manually):

```
{"ver":"v1","name":"DualKey","pop":"abcd1234","transport":"softap"}
```

### HTTP endpoints

Each protocomm endpoint is a `POST` to the corresponding path.  Request and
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

After provisioning ends for any reason the device **always reboots**, because the AP
device and the embassy-net stack resources are consumed and cannot be reclaimed without
a reset.

---

## Protocol layer: protocomm + sec1

The protocol is identical across BLE and SoftAP transports.  The two modules in
`app/src/esp_prov/` are fully transport-agnostic and work on raw byte slices:

### `sec1.rs` — security 1 handshake

Implements the Espressif sec1 session establishment (Curve25519 key exchange +
PoP-derived AES-256-CTR):

1. **Cmd0 / Resp0** — client sends its Curve25519 public key; device responds with its
   public key and a random nonce.
2. **Cmd1 / Resp1** — client sends AES-CTR-encrypted device public key (proof of
   shared secret and PoP); device responds with AES-CTR-encrypted client public key.
3. After step 2, both sides hold the same AES-256-CTR keystream starting at byte 64
   (`PostHandshakeCipher`).  All subsequent messages are encrypted in-place.

```rust
// sec1 API used by wifi_ap_prov (and formerly by ble_prov_loop):
let resp = sec1::handle_session(request_bytes, &mut state, rng, pop, &mut resp_buf);
let cipher = state.post_handshake_cipher(); // Some after Cmd1 succeeds
cipher.apply(&mut plaintext_slice);         // encrypt/decrypt in-place
```

### `protocomm.rs` — WiFi config and scan

Handles three message types on `prov-config` and `prov-scan` (after decryption):

| Message | Handler | Response |
|---------|---------|----------|
| `CmdSetConfig` | store SSID + passphrase | `RespSetConfig` (success) |
| `CmdApplyConfig` | signal apply | `RespApplyConfig` (success) |
| `CmdGetStatus` | report connected/not | `RespGetStatus` |
| `CmdScanStart` / `CmdScanStatus` / `CmdScanResult` | read cached scan | `RespScan*` |

`handle_prov_config_write` and `handle_prov_scan_write` both take and return plain
bytes; the caller encrypts/decrypts with `PostHandshakeCipher`.

---

## WiFi scan cache

Before switching to AP mode, `wifi_ap_prov::run` briefly starts WiFi in STA mode,
calls `controller.scan_with_config`, and caches up to 16 results in
`esp_prov::cache_scan_results`.  The cached results are served via `/prov-scan` so
the provisioning app can show nearby networks.

---

## Future: dual transport (BLE + SoftAP simultaneously)

A natural next step is to run **both** transports at once and let the first one to
complete win.  The current `wifi_ap_prov::run()` already returns a `Future`; the BLE
provisioning loop (`ble_prov_loop` in the archived code) was the same.  The
implementation reduces to a `select`:

```rust
// Sketch — not yet implemented
let result = embassy_futures::select::select(
    wifi_ap_prov::run(&mut controller, ap_device, &spawner, &mut rng, &key1),
    esp_prov::ble_prov_loop(adapter, on_apply, &mut rng),
).await;
```

The app receives whichever channel the phone used; the other future is dropped (and
its radio resources freed on reboot).

This would require the BLE prov loop to be reintroduced alongside the SoftAP server,
and the `BT` peripheral to be acquired alongside the AP device when provisioning is
entered.  Both existed simultaneously in earlier firmware revisions; the BLE code
remains in the repository for reference (`scratch/app_main.rs`, archived gatt.rs).

---

## Future: provisioning crate

The provisioning machinery (sec1, protocomm, DHCP server, HTTP server, BLE GATT
server, QR code generation) is a reusable component that does not belong in the
application.  The intended crate boundary is:

**Application responsibility:**
- Define a *trigger* — the condition that starts provisioning (e.g. button long-hold,
  GPIO pin level, fresh boot with no credentials, serial command).
- Choose one or more *transports* — SoftAP, BLE, or both.
- Provide radio/stack resources (WiFi controller, BLE connector, spawner).
- Receive credentials (SSID + passphrase) on success, or handle timeout.

**Crate responsibility:**
- sec1 session negotiation.
- protocomm WiFi config and scan encoding/decoding.
- HTTP server (SoftAP transport).
- GATT server (BLE transport).
- DHCP server (SoftAP transport).
- WiFi scan before provisioning starts.
- Timeout.

Sketch of the intended API:

```rust
// Hypothetical future crate
use esp_wifi_provisioning::{Provisioning, Transport, Options};

let creds = Provisioning::new(Options {
    device_name: "DualKey",
    pop:         "abcd1234",
    timeout:     Duration::from_secs(300),
})
.with_transport(Transport::SoftAp { wifi_controller: &mut ctrl, ap_device })
.with_transport(Transport::Ble   { connector: ble_conn })
.run(&spawner)
.await;

match creds {
    Ok((ssid, pass)) => { save_and_reboot(ssid, pass); }
    Err(ProvisioningError::Timeout)    => { reboot(); }
    Err(ProvisioningError::Cancelled)  => { /* return to normal */ }
}
```

The trigger is defined by the *caller*: the app awaits its trigger condition (e.g.
`button_panel.wait_long_hold(0).await`) and then calls `Provisioning::run`.  This
keeps the crate trigger-agnostic; different products can start provisioning on
button, power-on, NVS empty, or any other event without changing the crate.

---

## Reference: C IDF example

`scratch/app_main.c` is the unmodified [ESP-IDF `wifi_prov_mgr` example](https://github.com/espressif/esp-idf/blob/v5.5.3/examples/provisioning/wifi_prov_mgr/main/app_main.c) — the authoritative C reference for the same protocol.
`scratch/app_main.rs` is a direct Rust translation of the same flow (non-compiling, for reference only).

---

## Further reading

- [product_spec.md](product_spec.md) — user-facing provisioning + product modes
- [ESP-IDF provisioning](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/wifi_provisioning.html)
- [ESP-IDF protocomm](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/protocomm.html)
- [esp-idf-provisioning-android](https://github.com/espressif/esp-idf-provisioning-android) — app source; protocomm message shapes
