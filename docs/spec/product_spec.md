# Product spec: M5 Dual Key MQTT firmware

Firmware for the M5 Dual Key (ESP32-S3): WiFi provisioning via SoftAP (Espressif protocomm), HTTP config page for MQTT, two toggle buttons with LEDs and MQTT reporting, and BLE HID to send 0/1 when connected to a computer. WiFi and BT coexist.

---

## Table of contents

- [Product summary](#product-summary)
- [Operating modes](#operating-modes)
- [Provisioning](#provisioning)
- [Config page](#config-page)
- [Buttons and LEDs](#buttons-and-leds)
- [Entering WiFi provisioning or Bluetooth pairing](#entering-wifi-provisioning-or-bluetooth-pairing)
- [BT to computer](#bt-to-computer)
- [Hardware](#hardware)
- [Software](#software)
- [Out of scope](#out-of-scope)
- [References](#references)
- [Open decisions](#open-decisions)

---

## Product summary

- **Device**: M5 Dual Key (SKU C147), ESP32-S3FN8, two mechanical push buttons, two RGB LEDs.
- **Firmware**: DualKey product firmware (two implementations in this repo; **Rust** is integrated in round A, **Zephyr** planned).
  - **Rust (`rust/`)**: `no_std` Rust (see [Software](#software)).
  - Provision WiFi via the **Espressif ESP BLE Provisioning** app (SoftAP transport); configure **MQTT** via HTTP config page.
  - **Normal operation**: Button and LED mechanics (toggle, state) always apply.
  - **Connected via WiFi** → device sends **MQTT** (key press, LED state).
  - **Connected via BT** and not in provisioning mode → sends **0/1** via BLE HID.
  - **WiFi and BT coexist**; one button press can drive both MQTT and HID when both links are up.
  - Holding **button 1 alone for ~3 s** (see `LONG_HOLD_MS` in `button_panel.rs`) enters **WiFi provisioning**: **SoftAP** SSID **`PROV_DualKey`** and **BLE GATT** provisioning run **together**; the ESP BLE Provisioning app may use **SoftAP** or **BLE** transport (same PoP); no config wipe; 5 min timeout or cancel **reboots**.
  - Holding **button 2 alone for ~3 s** clears the stored BLE bond, assigns a **new random BLE address**, and restarts the **BLE HID** stack so the host can pair fresh with **`DualKey`** (keyboard keys **0** / **1**). **No reboot** (only an internal stack restart). LEDs **blink blue** until pairing completes.
  - Holding **both buttons for ~3 s** performs a **factory reset**: clears WiFi credentials and BLE bond from NVS, then **reboots**.
  - **RGB status colors** (WS2812): based on **live** links (not NVS alone): **red** = no **IPv4** on Wi‑Fi (e.g. no DHCP yet) and no BLE HID link; **yellow** = HID connected but no Wi‑Fi IPv4; **orange** = Wi‑Fi has an address but no HID link; **green** = **both** IPv4 **and** HID; **blinking blue** = WiFi provisioning or Bluetooth pairing.

---

## Operating modes

The device has **four** top-level behaviors (three sustained modes plus factory reset). Transitions:

- **Normal operation** — After boot or after returning from provisioning / BT pairing timeout or successful bond. Buttons toggle logical LED state and MQTT as before. WS2812 pixels show **connectivity status color** (see [Buttons and LEDs](#buttons-and-leds)): red / yellow / orange / green from **live** Wi‑Fi **IPv4** (DHCP) + BLE HID link (not NVS-only, not 802.11 associate-only); each pixel is brighter when that key’s LED is logically ON, dimmer when OFF. If connected via WiFi → send MQTT (key press, LED state). If connected via BT and not in a pairing/provisioning mode → send 0/1 via BLE HID. Both can apply at once when both links are up.
- **WiFi provisioning mode** — Entered when **button 1 alone** is held for **~3 s**. Stored WiFi and MQTT config are **not** cleared. **SoftAP** (SSID **`PROV_DualKey`**, **192.168.4.1**) with HTTP **protocomm** and **BLE** advertising **`PROV_DualKey`** with the Espressif provisioning GATT run **concurrently**; **whichever transport delivers credentials first wins**. **LEDs blink blue**; BLE HID is stopped for the session. Use the **ESP BLE Provisioning** app with **SoftAP** or **BLE** and PoP **`abcd1234`**. If provisioning completes, credentials are saved and the device **reboots**. If **5 minutes** elapse or button 1 is pressed (cancel), the device also **reboots** (AP/stack resources are consumed; a reset is required to restore normal WiFi).
- **Bluetooth re-pair (button 2 long hold)** — Entered when **button 2 alone** is held for **~3 s** while **button 1 is not** held. Clears the BLE bond (and related NVS state), draws a **new random static address**, and restarts the **BLE HID** task. The device advertises as **`DualKey`** as a **HID keyboard (0x1812)** with **Battery (0x180F)** so hosts (e.g. Android) complete GATT setup. **LEDs blink blue** until a new bond is stored. **No full device reboot** on success; bond persistence runs from the main loop. If a central connects but **SMP pairing does not finish**, firmware disconnects after **~30 s** per attempt and keeps re-advertising (unlike the provisioning **5 minute** window).
- **Factory reset** — Entered when **both buttons** are held for **~3 s**. Clears WiFi credentials and BLE bond (including cryptographic keys) from NVS, then **reboots** into a clean state.

State flow (text, for viewers that do not render Mermaid):

```text
  [*] --> Normal operation    (boot or after timeout / bond / reboot after WiFi prov)
  Normal operation --> WiFi provisioning   (button 1 alone ~3 s)
  Normal operation --> BT re-pair          (button 2 alone ~3 s)
  Normal operation --> Factory reset       (both buttons ~3 s → clears WiFi + bond NVS → reboot)
  WiFi provisioning --> Normal operation   (5 min timeout or cancel → reboot; success → reboot)
  BT pairing --> Normal operation          (bond → reboot → HID; or 5 min timeout → normal)

  Normal operation:  Status LED colors; buttons/LED toggle; WiFi → MQTT; BT → 0/1 HID
  WiFi provisioning: SoftAP "PROV_DualKey" + BLE "PROV_DualKey" (race); ESP BLE Prov app; blue blink; always reboots on exit
  BT re-pair:        Clear bond + new addr; HID "DualKey"; OS Bluetooth UI; blue blink until bonded; no reboot on success
  Factory reset:     Clears WiFi credentials + BLE bond from NVS → reboot
```

<details>
<summary>Mermaid diagram (e.g. GitHub / Mermaid-compatible viewer)</summary>

```mermaid
stateDiagram-v2
  direction LR
  [*] --> NormalOp : boot / timeout / bond / reboot
  NormalOp --> WiFiProv : button 1 alone ~3s
  NormalOp --> BtPair : button 2 alone ~3s
  NormalOp --> Reboot : both ~3s factory reset
  WiFiProv --> Reboot : success / 5 min timeout / cancel
  Reboot --> NormalOp : boot
  BtPair --> NormalOp : bond saved (no reboot) or keep advertising
  note right of NormalOp : Status colors; toggle; WiFi→MQTT; BT→HID
  note right of WiFiProv : SoftAP+BLE PROV_DualKey; first transport wins; blue blink
  note right of BtPair : DualKey HID; clear bond + new addr; blue blink
```

</details>

Entering provisioning does not wipe stored config.

---

## Provisioning

The device gets WiFi credentials from the **Espressif ESP BLE Provisioning** app using the
**SoftAP** transport.  There is no custom provisioning webpage.  Protocol is Espressif
**protocomm** (sec1 + WiFi config protobuf) over **HTTP POST** to the device's AP.
Implementation details (Rust): [PROVISIONING_IMPL.md](../rust/PROVISIONING_IMPL.md).

### SoftAP provisioning

1. Hold **button 1 for ~3 s** — the device starts provisioning: WiFi AP **`PROV_DualKey`** and BLE **`PROV_DualKey`** (use either transport in the app).
2. On your phone (SoftAP path): connect to the **`PROV_DualKey`** WiFi network.
3. Open the **ESP BLE Provisioning** app, tap **Provision Device**, choose **SoftAP** transport.
4. Enter PoP (proof-of-possession) **`abcd1234`** when prompted.
5. Select your home WiFi network and enter its password — the app sends credentials to the device.
6. Device saves credentials and reboots; LED turns green once it connects.

Or scan the QR code in the app's scanner instead of searching manually:

```
{"ver":"v1","name":"PROV_DualKey","pop":"abcd1234","transport":"softap"}
```

- **Phone app**: [Android (Play Store)](https://play.google.com/store/apps/details?id=com.espressif.provble) · [iOS (App Store)](https://apps.apple.com/us/app/esp-ble-provisioning/id1473590141)
- **Protocol**: Espressif protocomm + SoftAP transport. See [ESP-IDF provisioning](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/wifi_provisioning.html), [Android provisioning repo](https://github.com/espressif/esp-idf-provisioning-android).
- **Concurrent transports:** SoftAP and BLE provisioning both run; whichever the phone completes first wins.

---

## Config page

After the device is provisioned (has WiFi), a **config page** is available to set **MQTT** settings. Reach it at **`http://<device-ip>`** (user on the same network as the device; replace with the device’s actual IP).

| Field        | Description                    | Storage  |
|-------------|--------------------------------|----------|
| Server host | MQTT broker hostname or IP     | NVS      |
| Port        | MQTT port (e.g. 1883, 8883)   | NVS      |
| User        | Broker username               | NVS      |
| Password    | Broker password               | NVS      |
| Client ID   | MQTT client ID (optional)     | NVS      |
| TLS         | Enable TLS (optional)         | NVS      |

- **Delivery**: HTTP — device serves a small web UI. Stored in **NVS** or equivalent non-volatile storage. Storage layout (namespace, keys) is implementation-defined; use the simplest approach that works.
- **UI source**: Recycle the HTTP config page UI from the [ESP-IDF provisioning examples](https://github.com/espressif/esp-idf/tree/master/examples/provisioning) (e.g. `wifi_prov_mgr`); they are in C—use as inspiration and copy source via GitHub; no need to vendor the full repo.

---

## Buttons and LEDs

Two momentary push buttons and two LEDs. Each button toggles its LED between on and off and reports state on MQTT; **every toggle** (whether from a button press or from auto-off) is reported to Home Assistant so HA always reflects the current LED state. MQTT payloads follow **Home Assistant** conventions for easy integration.

### MQTT payloads (Home Assistant)

| Role | Convention | Payload / state | Reference |
|------|------------|-----------------|-----------|
| **Key / button press** | [HA MQTT Button](https://www.home-assistant.io/integrations/button.mqtt/) | Publish **`PRESS`** on each physical press (default `payload_press`). | Button press event for HA triggers / automations. |
| **LED state** | [HA MQTT Light](https://www.home-assistant.io/integrations/light.mqtt/) | Publish **`ON`** / **`OFF`** on state topic (defaults `payload_on` / `payload_off`). For RGB LEDs, expose **color** per HA MQTT Light so users can set color from HA; device stores and applies **last color** when turning ON. | LED/backlight state in HA. |

- **Key**: One message per press with payload **PRESS** (optionally on a dedicated topic per button for HA button entities).
- **LED**: State topic per LED with payload **ON** or **OFF** (and color when RGB, per HA MQTT Light); use retain if needed so HA restores state after restart. Every state change (each toggle and the 1-minute auto-off) is published to the LED state topic so Home Assistant stays in sync.

### Behavior (per button/LED pair)

| Event        | MQTT                    | LED   |
|-------------|--------------------------|-------|
| First press | Publish state "ON"       | ON    |
| Second press| Publish state "OFF"      | OFF   |
| After 1 min from last toggle (LED ON) | Publish state "OFF" | OFF   |

- Each button acts as a **toggle** for its LED and for the state reported on MQTT.
- **LED status** is reported as **ON** or **OFF** on the state topic (Home Assistant MQTT Light convention).
- **Auto-off**: Per LED, **1 minute from last toggle** (on→off or off→on). Any toggle of that button/LED pair resets that LED’s timer. After 1 minute with no toggle, if that LED is ON, the device turns it OFF and publishes **OFF** on the LED state topic (Home Assistant is notified).

### RGB LEDs and color (WS2812)

If the LED is RGB (WS2812): expose **color** in Home Assistant via the HA MQTT Light color capability so users can set color from HA. On the **device** (key), behavior is **on/off using last color** (no per-key color UI in v1). The device stores and applies the last color when turning the LED ON.

#### Connectivity status (device-local, normal operation)

Outside provisioning and BT pairing, both WS2812 pixels use the same **hue** from **current** WiFi + BLE HID state (credentials or bond in NVS alone do **not** turn the LED green):

| Wi‑Fi IPv4 configured (e.g. DHCP lease) | BLE HID connected to a central | Color (typical) |
|----------------------------------------|----------------------------------|-----------------|
| No | No | **Red** |
| No | Yes | **Yellow** |
| Yes | No | **Orange** |
| Yes | Yes | **Green** |

Implementation note: the Wi‑Fi column becomes “yes” after **DHCP has returned an IPv4 lease** during the boot STA bring-up (not merely 802.11 associated). If the link drops later without a reboot, the hue may not update until a future firmware enhancement.

Each pixel’s **brightness** still reflects that button’s logical LED ON/OFF (dim when OFF, brighter when ON) so toggle feedback remains visible.

While **WiFi provisioning** or **Bluetooth pairing** is active, both pixels **blink blue** (pairing in progress). Firmware uses a **`LedStripController`** (color, ON/OFF, Toggle, Blink) plus a **blink phase task**; the main loop calls `frame()` so only one place drives the WS2812. **`DualKeyButtons`** emits press edges and long-hold gestures; the **app** maps those to provisioning, pairing, and toggles.

Example (Home Assistant–friendly):

```text
# Key press (each physical press)
Topic:   e.g. dualkey/button/1/action   (or per your topic scheme)
Payload: PRESS

# LED state (toggle state)
Topic:   e.g. dualkey/led/1/state
Payload: ON  |  OFF
```

### Entering WiFi provisioning, Bluetooth pairing, or factory reset

- **WiFi provisioning:** **Button 1 alone** held **~3 s** (see [Operating modes](#operating-modes)). Stored WiFi and MQTT config are **not** cleared. The device **blinks blue**, runs **SoftAP `PROV_DualKey`** and **BLE provisioning** together, and **always reboots** when provisioning ends — on success (credentials saved), on 5-minute timeout, or on button 1 cancel.
- **Bluetooth re-pair:** **Button 2 alone** held **~3 s** (not with button 1 — **both** keys held is **factory reset**, not provisioning). Clears the bond in NVS, sets a **new BLE address**, and restarts **HID** advertising as **`DualKey`**. **No reboot** on success. Use the OS Bluetooth UI to pair the keyboard; stalled SMP on a connection attempt times out after **~30 s** and advertising resumes.
- **Stale BLE bond (host forgot device, firmware still “bonded”):** Use the same **button 2 ~3 s** gesture: firmware **clears bond state and keys in NVS** and applies a **new address** so you can pair again (remove the old **`DualKey`** entry on the host if it still appears).
- **Factory reset:** **Both buttons** held **~3 s**. Clears WiFi credentials and BLE bond (flag + crypto keys) from NVS, then **reboots** (status LED per firmware; ready to provision from scratch).

In **normal operation**, button/LED toggle, MQTT, and BLE HID behave as described in this document.

---

## BT to computer

**Pairing:** The device advertises as **`DualKey`** (BLE HID keyboard). First-time pairing or **button 2 long hold (~3 s)** clears NVS bond and applies a **new BLE address** so the OS can pair again. Bonding state and keys are stored in NVS (`ble` namespace). If the **host removed** the device but NVS still says bonded, use **button 2 ~3 s** (see [Entering WiFi provisioning or Bluetooth pairing](#entering-wifi-provisioning-or-bluetooth-pairing)). Full **bond/encryption key persistence** in the controller stack may still need alignment with the host; NVS tracks bond material the firmware saves.

When the device is **connected by Bluetooth to a computer** and **not in provisioning or pairing mode**:

- **Button 1** sends **"0"**.
- **Button 2** sends **"1"**.

| Aspect       | Choice / behavior |
|-------------|--------------------|
| **Transport** | **BLE HID** (keyboard or custom HID report). |
| **When** | Only when BT is connected and the device is **not** in WiFi provisioning or Bluetooth pairing mode. |
| **Coexistence** | **WiFi and BT coexist.** When connected via WiFi the device sends MQTT; when connected via BT (and not provisioning/pairing) it sends 0/1 via BLE HID. Button/LED toggle behavior applies in both cases. |

---

## Hardware

- **Device**: M5 Dual Key (ESP32-S3FN8), 2 buttons (momentary), 2 programmable RGB LEDs (WS2812).
- **Pinout** (from [M5DualKey-UserDemo](https://github.com/m5stack/M5DualKey-UserDemo) / [Chain DualKey docs](https://docs.m5stack.com/en/chain/Chain_DualKey)):

| Function        | GPIO | Notes                    |
|-----------------|------|--------------------------|
| KEY_1 (button 1)| 0    | Left key                 |
| KEY_2 (button 2)| 17   | Right key                |
| WS2812 data     | 21   | LED data (both LEDs)     |
| WS2812_PWR      | 40   | LED power enable         |

---

## Software

| Implementation | Path | Stack |
|----------------|------|--------|
| **Rust** (in repo) | [`rust/`](../../rust/) | `no_std` Rust; **esp-hal**, **esp-radio** (WiFi + BLE) |
| **Zephyr** (integration pending) | `zephyr/` (local; not yet in upstream tree) | Zephyr RTOS — round B |

**Rust provisioning:** Espressif protocomm over **SoftAP + HTTP** and **BLE GATT** concurrently (`rust/src/esp_prov/`). SSID and BLE name **`PROV_DualKey`**. Protocol: sec1 (Curve25519 + AES-256-CTR), WiFi config + scan protobuf. App: ESP BLE Provisioning (**SoftAP** or **BLE** transport). Protocol modules (`sec1.rs`, `protocomm.rs`) are transport-agnostic. Details: [PROVISIONING_IMPL.md](../rust/PROVISIONING_IMPL.md).
- **MQTT**: no_std-capable MQTT client; config from NVS (set via config page). Reconnect to broker when WiFi is restored after disconnect. When WiFi or the broker is unavailable, key press and LED state MQTT messages are **dropped** (not queued) until connected.
- **Reference**: For no_std provisioning ideas, see e.g. [esp32_rust_provisioning](https://github.com/mzakharo/esp32_rust_provisioning) (Rust WiFi provisioning on ESP32).

---

## Out of scope

- **Chain expansion** / other nodes.
- **USB HID** (not in v1).
- BLE HID **is in scope** (BT-to-computer 0/1).

---

## References

| Resource | Link |
|----------|------|
| ESP BLE Provisioning (Android) | [Play Store](https://play.google.com/store/apps/details?id=com.espressif.provble) |
| ESP BLE Provisioning (iOS) | [App Store](https://apps.apple.com/us/app/esp-ble-provisioning/id1473590141) |
| ESP-IDF WiFi provisioning | [docs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/wifi_provisioning.html) |
| esp-idf-provisioning-android | [GitHub](https://github.com/espressif/esp-idf-provisioning-android) |
| M5DualKey-UserDemo (pinout, behavior) | [GitHub](https://github.com/m5stack/M5DualKey-UserDemo) |
| Home Assistant MQTT Button | [docs](https://www.home-assistant.io/integrations/button.mqtt/) |
| Home Assistant MQTT Light | [docs](https://www.home-assistant.io/integrations/light.mqtt/) |
| Rust on ESP Book | [docs](https://docs.espressif.com/projects/rust/book/) |
| no_std training | [docs](https://docs.esp-rs.org/no_std-training/) |
| Root README (links) | [README](../../README.md) |

---

## Open decisions

| # | Decision | Status |
|---|----------|--------|
| 1 | **MQTT topic and payload format** | **Resolved.** Key: [Home Assistant MQTT Button](https://www.home-assistant.io/integrations/button.mqtt/) — payload **PRESS**. LED: [Home Assistant MQTT Light](https://www.home-assistant.io/integrations/light.mqtt/) — state **ON**/**OFF**. |
