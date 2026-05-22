# Product spec: M5 Dual Key MQTT firmware

Firmware for the M5 Dual Key (ESP32-S3): WiFi provisioning via the **Espressif ESP BLE Provisioning** app (**SoftAP and/or BLE** transport, Espressif protocomm), HTTP config page for MQTT, two toggle buttons with LEDs and MQTT reporting, and BLE HID to send 0/1 when connected to a computer. WiFi and BT coexist.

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
- **Firmware**: **Zephyr RTOS** (application C code under [`../src/`](../src/)).
  - Provision WiFi via the **Espressif ESP BLE Provisioning** app (**SoftAP** or **BLE** transport); configure **MQTT** via HTTP config page.
  - **Normal operation**: Button and LED mechanics (toggle, state) always apply.
  - **Connected via WiFi** → device sends **MQTT** (key press, LED state).
  - **Connected via BT** and not in provisioning mode → sends **0/1** via BLE HID.
  - **WiFi and BT coexist**; one button press can drive both MQTT and HID when both links are up.
  - Holding **button 1 alone for ~3 s** (long-hold threshold is a **Kconfig** or compile-time constant) enters **WiFi provisioning**: **SoftAP** SSID **`PROV_DualKey`** and **BLE GATT** provisioning run **together**; the ESP BLE Provisioning app may use **SoftAP** or **BLE** transport (same PoP); no config wipe; 5 min timeout or cancel **reboots**.
  - Holding **button 2 alone for ~3 s** clears the stored BLE bond, assigns a **new random BLE address**, and restarts the **BLE HID** stack so the host can pair fresh with **`DualKey`** (keyboard keys **0** / **1**). **No reboot** (only an internal stack restart). LEDs **blink blue** until pairing completes.
  - Holding **both buttons for ~3 s** performs a **factory reset**: clears WiFi credentials, **MQTT** settings subtree, and BLE bond from NVS, then **reboots**.
  - **RGB status colors** (WS2812): **per-pixel** roles: **pixel 0 / key 1** = Wi‑Fi (green = IPv4; yellow = associated but no IPv4 yet; red = no link); **pixel 1 / key 2** = BLE HID (green = connected; yellow = bonded but not connected; red = no bond). Each pixel is brighter when that key’s logical LED is ON, dimmer when OFF. **Blinking blue** = WiFi provisioning or Bluetooth pairing (both pixels).

---

## Operating modes

The device has **four** top-level behaviors (three sustained modes plus factory reset). Transitions:

- **Normal operation** — After boot or after returning from provisioning / BT pairing timeout or successful bond. Buttons toggle logical LED state and MQTT as before. WS2812 pixels show **per-pixel** connectivity hues (Wi‑Fi pixel vs BT pixel; see [Buttons and LEDs](#buttons-and-leds)). If connected via WiFi → send MQTT (key press, LED state). If connected via BT and not in a pairing/provisioning mode → send 0/1 via BLE HID. Both can apply at once when both links are up.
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
  BT re-pair --> Normal operation          (bond saved, no reboot; or ~30 s SMP timeout → keep advertising)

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
  BtPair --> NormalOp : bond saved no reboot or SMP timeout
  note right of NormalOp : Status colors; toggle; WiFi→MQTT; BT→HID
  note right of WiFiProv : SoftAP+BLE PROV_DualKey; first transport wins; blue blink
  note right of BtPair : DualKey HID; clear bond + new addr; blue blink
```

</details>

Entering provisioning does not wipe stored config.

---

## Provisioning

The device gets WiFi credentials from the **Espressif ESP BLE Provisioning** app using **SoftAP and/or BLE** transport (same protocol). There is no custom provisioning webpage for WiFi credentials. Protocol is Espressif **protocomm** (sec1 + WiFi config protobuf) over **HTTP POST** to the device’s SoftAP and/or **GATT** writes on the BLE provisioning service. Protocol and module integration:
[`modules/esp-provisioning/references/component.md`](../modules/esp-provisioning/references/component.md).
Lab notes: [`modules/esp-provisioning/references/journal.md`](../modules/esp-provisioning/references/journal.md).

### Using the app (SoftAP or BLE)

1. Hold **button 1 for ~3 s** — the device starts provisioning: WiFi AP **`PROV_DualKey`** and BLE **`PROV_DualKey`** (use either transport in the app).
2. On your phone (**SoftAP** path): connect to the **`PROV_DualKey`** WiFi network.
3. Open the **ESP BLE Provisioning** app, tap **Provision Device**, choose **SoftAP** or **BLE** transport.
4. Enter PoP (proof-of-possession) **`abcd1234`** when prompted.
5. Select your home WiFi network and enter its password — the app sends credentials to the device.
6. Device saves credentials and reboots; LED turns green once it connects.

Or scan the QR code in the app's scanner instead of searching manually:

```
{"ver":"v1","name":"PROV_DualKey","pop":"abcd1234","transport":"softap"}
```

Use `"transport":"ble"` for the BLE path with the same `name` and `pop`.

- **Phone app**: [Android (Play Store)](https://play.google.com/store/apps/details?id=com.espressif.provble) · [iOS (App Store)](https://apps.apple.com/us/app/esp-ble-provisioning/id1473590141)
- **Protocol**: Espressif protocomm. See [ESP-IDF provisioning](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/wifi_provisioning.html), [Android provisioning repo](https://github.com/espressif/esp-idf-provisioning-android).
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

Two momentary push buttons and two **WS2812** pixels (one logical LED per key). On the **device**, the strip is **synaptic feedback** so you can *see* the **bistable** state without looking at Home Assistant: **brightness** encodes toggle on/off (dimmer when that key’s logical LED is **off**, brighter when **on**). **Colour (hue)** encodes **connection status** — Wi‑Fi health on one pixel, Bluetooth/HID on the other (green / yellow / red; see [Connectivity status](#connectivity-status-device-local-normal-operation)). Each physical press **toggles** that key’s bistable state. MQTT carries only **`PRESS`** and retained **`ON`**/**`OFF`** for automations and dashboards; it does not carry hue. The firmware **does not** subscribe to MQTT — **Home Assistant does not control LEDs** over MQTT.

### MQTT roles (Home Assistant–friendly)

| Role | Payload / topic | In Home Assistant |
|------|-------------------|-------------------|
| **Button press** | **`PRESS`** on `dualkey/button/{0,1}/action` (one message per press, not retained) | **Trigger** — e.g. [MQTT trigger](https://www.home-assistant.io/docs/automation/trigger/#mqtt-trigger) in an automation. If you only need to kick off an action, **press is enough**. |
| **LED logical state** | **`ON`** / **`OFF`** on `dualkey/led/{0,1}/state` (**retained**) | **Binary sensor** — [MQTT Binary Sensor](https://www.home-assistant.io/integrations/binary_sensor.mqtt/) with default `payload_on` / `payload_off`. Shows stable on/off for dashboards or automations on **state change**. Not a controllable light: there is no `command_topic`. |

- **Press** is not the same as the HA **`button`** platform where HA sends commands *to* a device — here the device **publishes** events for you to trigger on.
- **LED** topics mirror **logical toggle** (**ON**/**`OFF`**), not **hue** — hue is connection status on the hardware only.

### Behavior (per button/LED pair)

| Event        | MQTT                    | LED   |
|-------------|--------------------------|-------|
| First press | Publish **PRESS** + state **ON**  | ON    |
| Second press| Publish **PRESS** + state **OFF** | OFF   |

- Each button is a **toggle** for its LED; every toggle publishes **PRESS** and the new **ON**/**OFF** state.
- Use **PRESS** when you only need a momentary **trigger**; use **LED state** when you need a visible or logical **bistable** on/off.

### RGB LEDs and color (WS2812)

**Two visual layers (same pixels):** (1) **Brightness** — synaptic feedback for the **bistable** toggle (per key). (2) **Hue** — **connection status** for that pixel’s link (Wi‑Fi vs Bluetooth), not the MQTT on/off. The **logical** toggle is published on MQTT as **`ON`**/**`OFF`** only — **no** RGB/HSV topics in v1. Home Assistant does not drive strip colour or brightness over MQTT.

#### Connectivity status (device-local, normal operation)

Firmware maps **hue** from live link state; **brightness** still follows logical on/off (dim vs bright) on top of that hue.

**Pixel 0 (button 1 / Wi‑Fi side)**

| Condition | Hue (typical) |
|-----------|----------------|
| IPv4 address on STA (DHCP) | **Green** |
| 802.11 associated but no IPv4 yet | **Yellow** |
| Not associated | **Red** |

**Pixel 1 (button 2 / BT side)**

| Condition | Hue (typical) |
|-----------|----------------|
| BLE HID encrypted link to a central | **Green** |
| SMP bond in NVS but not connected | **Yellow** |
| No bond | **Red** |

NVS bond or Wi‑Fi credentials alone do **not** show green without the corresponding live link.

Each pixel’s **brightness** is the **synaptic** cue for that key’s **bistable** state (dim when logical OFF, brighter when ON); **hue** is connectivity only.

While **WiFi provisioning** or **Bluetooth pairing** is active, both pixels **blink blue**. **main** maps button gestures to policy; **buttons** only emit press/long-hold events.

Example topics:

```text
# Trigger: one PRESS per physical press
Topic:   dualkey/button/1/action
Payload: PRESS

# Bistable state (retained): ON/OFF for binary sensor
Topic:   dualkey/led/1/state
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

- **Stack**: **Zephyr RTOS**; application code under [`../src/`](../src/). Wi‑Fi (STA + SoftAP for provisioning), **Bluetooth LE** (provisioning GATT + HID), **MQTT** client (Zephyr networking), **HTTP** server for the MQTT config page, **settings** or NVS-like storage for credentials and MQTT options.
- **Provisioning**: Espressif **protocomm** over **SoftAP + HTTP** and **BLE GATT** concurrently (user flow and reboot policy in [Operating modes](#operating-modes) and [Provisioning](#provisioning) above). SSID/BLE name **`PROV_DualKey`** (`CONFIG_ESP_PROV_SOFTAP_SSID`). **Module** (protocol, API, Kconfig, SoftAP sequence): [`../modules/esp-provisioning/references/component.md`](../modules/esp-provisioning/references/component.md). **DualKey app**: [`../src/dualkey_esp_prov_session.c`](../src/dualkey_esp_prov_session.c) wraps **`esp_prov_run()`** (credential save + deferred STA); [`../src/application/app_coordinator.c`](../src/application/app_coordinator.c) quiesces MQTT/HID and runs provisioning on a workqueue; cancel via buttons/coordinator (**`esp_prov_cancel()`** / **`esp_prov_cancel_isr()`**), debounced in **`buttons.c`** (see module journal *Cancel API*).
- **MQTT**: Zephyr MQTT client; config from NVS (set via config page). Reconnect to broker when WiFi is restored after disconnect. When WiFi or the broker is unavailable, key press and LED state MQTT messages are **dropped** (not queued) until connected.
- **Logging (serial / integrator)** — Severity follows **audience**: **ERR** = hard failures (consumer escalation); **WRN** = field attention (e.g. starting provisioning, saved Wi‑Fi profile but not on AP, factory reset); **INF** = integrator timeline (provisioning transport/session milestones via module **`esp_prov_session`**, post‑join IPv4 summary); **DBG** = developer detail (HTTP per-request, packet traces, key/LED trace when enabled). **Per-subsystem compile levels** (`CONFIG_DUALKEY_LOG_LEVEL_*`):

  | Subsystem | Kconfig | Typical sources |
  |-----------|---------|-----------------|
  | Provisioning | `CONFIG_ESP_PROV_LOG_LEVEL` | `modules/esp-provisioning/src/*`, `dualkey_esp_prov_session.c` |
  | Pairing | `DUALKEY_LOG_LEVEL_PAIRING` | `hog_conn.c` |
  | MQTT + config HTTP | `DUALKEY_LOG_LEVEL_MQTT` | `dualkey_mqtt.c`, `mqtt_http.c`, `mqtt_settings.c` |
  | BLE HID | `DUALKEY_LOG_LEVEL_BLE_HID` | `hog_gatt.c`, `hog_adv.c`, `dualkey_hid.c` |
  | App controller | `DUALKEY_LOG_LEVEL_APP_CONTROLLER` | `main.c`, `app_coordinator.c`, `dualkey_wifi_sta.c` |
  | Platform | `DUALKEY_LOG_LEVEL_PLATFORM` | `buttons.c`, `led_app.c`, `app_wdt.c` |

  **`CONFIG_LOG_MAX_LEVEL`** must be ≥ the highest level in use. **`DUALKEY_APP_LOG_LEVEL`** only toggles optional *content* (e.g. key-press / lifecycle strings), not those numeric levels.
- **Environment**: See [env_setup.md](env_setup.md) for west, Zephyr SDK, and build/flash.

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
| Home Assistant MQTT Binary Sensor | [docs](https://www.home-assistant.io/integrations/binary_sensor.mqtt/) |
| Home Assistant automation — MQTT trigger | [docs](https://www.home-assistant.io/docs/automation/trigger/#mqtt-trigger) |
| Zephyr Getting Started | [docs](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) |
| Zephyr boards (Espressif) | [docs](https://docs.zephyrproject.org/latest/boards/index.html#vendor-espressif) |
| esp-provisioning module manual | [`../modules/esp-provisioning/references/component.md`](../modules/esp-provisioning/references/component.md) |

---

## Open decisions

| # | Decision | Status |
|---|----------|--------|
| 1 | **MQTT topic and payload format** | **Resolved.** Press: **`PRESS`** on `dualkey/button/{n}/action` (automation **trigger**). LED: **`ON`**/**`OFF`** retained on `dualkey/led/{n}/state` (**binary sensor**). No MQTT control of LEDs from HA. |
