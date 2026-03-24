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
- **Firmware**: `no_std` Rust.
  - Provision WiFi via the **Espressif ESP BLE Provisioning** app (SoftAP transport); configure **MQTT** via HTTP config page.
  - **Normal operation**: Button and LED mechanics (toggle, state) always apply.
  - **Connected via WiFi** → device sends **MQTT** (key press, LED state).
  - **Connected via BT** and not in provisioning mode → sends **0/1** via BLE HID.
  - **WiFi and BT coexist**; one button press can drive both MQTT and HID when both links are up.
  - Holding **button 1 alone for 10 s** enters **WiFi provisioning** (device creates a SoftAP `DualKey`; use the ESP BLE Provisioning app with **SoftAP** transport; no config wipe; 5 min timeout or cancel **reboots**).
  - Holding **button 2 alone for 10 s** enters **Bluetooth pairing** so the host can bond with the device; on success the device **reboots** and then runs a **BLE HID keyboard** (keys **0** / **1**) when the host reconnects. **5 min** pairing timeout returns to normal without bond.
  - Holding **both buttons for 10 s** performs a **factory reset**: clears WiFi credentials and BLE bond from NVS, then **reboots**.
  - **RGB status colors** (WS2812): based on **live** links (not NVS alone): **red** = no **IPv4** on Wi‑Fi (e.g. no DHCP yet) and no BLE HID link; **yellow** = HID connected but no Wi‑Fi IPv4; **orange** = Wi‑Fi has an address but no HID link; **green** = **both** IPv4 **and** HID; **blinking blue** = WiFi provisioning or Bluetooth pairing.

---

## Operating modes

The device has **three** modes. Transitions:

- **Normal operation** — After boot or after returning from provisioning / BT pairing timeout or successful bond. Buttons toggle logical LED state and MQTT as before. WS2812 pixels show **connectivity status color** (see [Buttons and LEDs](#buttons-and-leds)): red / yellow / orange / green from **live** Wi‑Fi **IPv4** (DHCP) + BLE HID link (not NVS-only, not 802.11 associate-only); each pixel is brighter when that key’s LED is logically ON, dimmer when OFF. If connected via WiFi → send MQTT (key press, LED state). If connected via BT and not in a pairing/provisioning mode → send 0/1 via BLE HID. Both can apply at once when both links are up.
- **WiFi provisioning mode** — Entered when **button 1 alone** is held for more than **10 s**. Stored WiFi and MQTT config are **not** cleared. Device creates a SoftAP named **`DualKey`** at **192.168.4.1**, starts a DHCP server, and serves the Espressif **protocomm** protocol over HTTP (same payload format as BLE, different transport). **LEDs blink blue**; no button/MQTT/HID during provisioning. Connect your phone to the `DualKey` network and open the **ESP BLE Provisioning** app — select **SoftAP** transport and enter PoP **`abcd1234`**. If provisioning completes, credentials are saved and the device **reboots**. If **5 minutes** elapse or button 1 is pressed, the device also **reboots** (AP and stack resources are consumed; a reset is required to restore normal WiFi). **Future:** both SoftAP and BLE may run simultaneously; the first transport to complete wins.
- **Bluetooth pairing mode** — Entered when **button 2 alone** is held for more than **10 s**. Device advertises a minimal GATT (Battery service) as **`M5-DualKey`**, **blinks blue**, and is **bondable** so the OS can complete pairing. If a bond is established, the device saves bond state to NVS and **reboots**; after reboot it advertises **HID (0x1812)** so the bonded host can reconnect and receive **keyboard** scancodes **0** and **1** for the two keys. If **5 minutes** elapse without a bond, it returns to normal operation (no reboot). **Note:** Like WiFi provisioning, awkward BLE sessions can **consume the BT controller until reboot**; a reboot is always safe.
- **Factory reset** — Entered when **both buttons** are held for more than **10 s**. Clears WiFi credentials and BLE bond (including cryptographic keys) from NVS, then **reboots** into a clean state.

State flow (text, for viewers that do not render Mermaid):

```text
  [*] --> Normal operation    (boot or after timeout / bond / reboot after WiFi prov)
  Normal operation --> WiFi provisioning   (button 1 alone 10 s)
  Normal operation --> BT pairing          (button 2 alone 10 s)
  Normal operation --> Factory reset       (both buttons 10 s → clears WiFi + bond NVS → reboot)
  WiFi provisioning --> Normal operation   (5 min timeout or cancel → reboot; success → reboot)
  BT pairing --> Normal operation          (bond → reboot → HID; or 5 min timeout → normal)

  Normal operation:  Status LED colors; buttons/LED toggle; WiFi → MQTT; BT → 0/1 HID
  WiFi provisioning: SoftAP "DualKey" + HTTP; ESP BLE Prov app (SoftAP); blue blink; always reboots on exit
  BT pairing:        System Bluetooth UI; blue blink; bond → reboot → HID; 5 min timeout → normal
  Factory reset:     Clears WiFi credentials + BLE bond from NVS → reboot
```

<details>
<summary>Mermaid diagram (e.g. GitHub / Mermaid-compatible viewer)</summary>

```mermaid
stateDiagram-v2
  direction LR
  [*] --> NormalOp : boot / timeout / bond / reboot
  NormalOp --> WiFiProv : both buttons 10s
  NormalOp --> BtPair : single button 10s
  WiFiProv --> NormalOp : 5 min timeout (reboot)
  WiFiProv --> Reboot : BLE provision success
  Reboot --> NormalOp : boot
  BtPair --> NormalOp : bond or 5 min timeout
  note right of NormalOp : Status colors; toggle; WiFi→MQTT; BT→HID
  note right of WiFiProv : SoftAP DualKey; ESP BLE Prov app (SoftAP); blue blink
  note right of BtPair : M5-DualKey; bond→reboot→HID 0/1
```

</details>

Entering provisioning does not wipe stored config.

---

## Provisioning

The device gets WiFi credentials from the **Espressif ESP BLE Provisioning** app using the
**SoftAP** transport.  There is no custom provisioning webpage.  Protocol is Espressif
**protocomm** (sec1 + WiFi config protobuf) over **HTTP POST** to the device's AP.
Implementation details: [PROVISIONING_IMPL.md](PROVISIONING_IMPL.md).

### SoftAP provisioning

1. Hold **button 1 for 10 s** — the device creates a WiFi AP named **`DualKey`**.
2. On your phone: connect to the **`DualKey`** WiFi network.
3. Open the **ESP BLE Provisioning** app, tap **Provision Device**, choose **SoftAP** transport.
4. Enter PoP (proof-of-possession) **`abcd1234`** when prompted.
5. Select your home WiFi network and enter its password — the app sends credentials to the device.
6. Device saves credentials and reboots; LED turns green once it connects.

Or scan the QR code in the app's scanner instead of searching manually:

```
{"ver":"v1","name":"DualKey","pop":"abcd1234","transport":"softap"}
```

- **Phone app**: [Android (Play Store)](https://play.google.com/store/apps/details?id=com.espressif.provble) · [iOS (App Store)](https://apps.apple.com/us/app/esp-ble-provisioning/id1473590141)
- **Protocol**: Espressif protocomm + SoftAP transport. See [ESP-IDF provisioning](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/wifi_provisioning.html), [Android provisioning repo](https://github.com/espressif/esp-idf-provisioning-android).
- **Future:** both SoftAP and BLE transports may run in parallel; whichever the phone uses first wins.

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

- **WiFi provisioning:** **Button 1 alone** held for more than **10 seconds** (see [Operating modes](#operating-modes)). Stored WiFi and MQTT config are **not** cleared. The device **blinks blue** and creates a SoftAP `DualKey` for the ESP BLE Provisioning app (SoftAP transport). The device **always reboots** when provisioning ends — on success (credentials saved), on 5-minute timeout, or on button 1 cancel.
- **Bluetooth pairing:** **One** button only held for more than **10 seconds** (not both — both keys start WiFi provisioning). The device **blinks blue** and advertises as **`M5-DualKey`**. On bond success, bond state is stored in NVS and the device **reboots** into HID mode; on **5 minute** timeout, pairing mode ends without changing the bond flag.
- **Stale BLE bond (host forgot device, firmware still “bonded”):** If NVS still says bonded, the radio is used for **HID** and normal Battery pairing cannot start. Hold **button 2** for **10 s** again: the firmware **clears the bond flag in NVS** and **reboots** so you can pair from scratch (remove **`M5-DualKey`** on the host if it still appears). This is the same gesture as pairing when `BT` is free; when `BT` is busy **and** NVS bonded, it becomes a **reset bond** action instead of opening pairing.
- **Factory reset:** **Both buttons** held for more than **10 seconds**. Clears WiFi credentials and BLE bond (flag + crypto keys) from NVS, then **reboots** (red LED, ready to provision from scratch).

In **normal operation**, button/LED toggle, MQTT, and BLE HID behave as described in this document.

---

## BT to computer

**Pairing:** Use **Bluetooth pairing mode** (single button 10 s) so the OS can bond with the device; the advertised name is **`M5-DualKey`**. Bonding state is stored in NVS (`ble` namespace). If the **host removed** the device but NVS still says bonded, **single-button 10 s** clears NVS and reboots so pairing works again (see [Entering WiFi provisioning or Bluetooth pairing](#entering-wifi-provisioning-or-bluetooth-pairing)). Full **bond/encryption key persistence** in the controller stack may still need alignment with the host; NVS only tracks UX state for HID vs pairing mode.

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

- **Stack**: `no_std` Rust; **esp-hal**, **esp-radio** (WiFi + BLE).
- **Provisioning**: Espressif protocomm over **SoftAP + HTTP** (transport: `softap`).  Protocol: sec1 (Curve25519 + AES-256-CTR), WiFi config + scan protobuf.  App: ESP BLE Provisioning (SoftAP mode).  Protocol modules (`sec1.rs`, `protocomm.rs`) are transport-agnostic; a future dual-transport mode (SoftAP + BLE simultaneously) would add only the BLE GATT server on top.  Long-term: extract into a standalone crate that accepts a trigger and one or more transports.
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
