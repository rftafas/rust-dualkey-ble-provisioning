# ESP32 SoftAP (APSTA) — app checklist and Zephyr driver patch

This project uses **Zephyr `CONFIG_ESP32_WIFI_AP_STA_MODE`** with two `espressif,esp32-wifi` instances (SAP + STA `net_if`). Upstream `drivers/wifi/esp32/src/esp_wifi_drv.c` had APSTA bugs that broke **SSID visibility**, **DHCP**, and **`apsta_mode`-style STA connect**; a **local patch** is required until an equivalent lands in Zephyr.

---

## 1. Application SoftAP implementation (verified correct)

Aligned with `samples/net/wifi/apsta_mode` and `esp_prov_run.c`.

| Step | This app | Notes |
|------|----------|--------|
| **Interface** | `s_ap = net_if_get_wifi_sap()` | Same as sample `ap_iface`. |
| **IPv4 + mask + gw** | `192.168.4.1` / `255.255.255.0`, gw = AP address | Same pattern as sample. |
| **DHCP pool** | `net_dhcpv4_server_start(s_ap, &base)` after `net_addr_pton(CONFIG_ESP_PROV_SOFTAP_DHCP_POOL_BASE, …)` | Sample uses `addr.s4_addr[3] += 10` → `.11`; pool base is Kconfig (**`ESP_PROV_SOFTAP_DHCP_POOL_BASE`**) + **`CONFIG_NET_DHCPV4_SERVER_ADDR_COUNT`**. |
| **Order** | **DHCP + L3 first**, then `NET_REQUEST_WIFI_AP_ENABLE` | **Critical:** same order as `enable_dhcpv4_server()` then `enable_ap_mode()` in the sample. |
| **Open AP** | `psk` → empty string, `psk_length = 0`, `WIFI_SECURITY_TYPE_NONE` | Not `NULL` PSK pointer. |
| **ICMP probe** | `CONFIG_NET_DHCPV4_SERVER_ICMP_PROBE_TIMEOUT=0` | ESP32 SoftAP often fails probe → no Offer (see journal). |
| **DNS option** | `CONFIG_NET_DHCPV4_SERVER_OPTION_DNS_ADDRESS="192.168.4.1"` | Android captive / routing. |
| **Do not prescan before AP** | No `NET_REQUEST_WIFI_SCAN` before AP enable | Driver `esp32_wifi_scan()` calls `esp_wifi_start()`; second start while AP is coming up caused **EXCCAUSE 28** (journal). On-demand scan after phone joins SoftAP is OK. |
| **Teardown** | `net_dhcpv4_server_stop` then `NET_REQUEST_WIFI_AP_DISABLE` | `wifi_ap_stop()` in `esp_prov_run.c`. |
| **Stacks** | `CONFIG_SYSTEM_WORKQUEUE_STACK_SIZE=4096` | AP_START / IPv6 / net_mgmt on sysworkq. |
| **PHY power** | `CONFIG_ESP32_PHY_MAX_TX_POWER=11` | USB DevKitC stability (see journal). |
| **Devicetree** | [`app.overlay`](../app.overlay): second `wifi_ap` node, `&wifi` okay, `&intc` cells | Matches scratch / sample pattern for S3. |
| **Kconfig** | [`prj.conf`](../prj.conf): `CONFIG_WIFI_ESP32`, `CONFIG_ESP32_WIFI_AP_STA_MODE`, `CONFIG_WIFI_NM`, 2 managed ifaces | Networking + Espressif Wi‑Fi block. |

**Provisioning-only note:** We do **not** call `NET_REQUEST_WIFI_CONNECT` **inside** `esp_prov_routine_run()` (while SoftAP is up), to avoid the sample’s risky “STA connect immediately after AP enable” ordering. After provisioning completes and SoftAP is torn down, **`esp_prov_session.c`** schedules **`NET_REQUEST_WIFI_CONNECT`** on the **system workqueue** after a short delay (~1.5 s) so AP disable / driver teardown can finish before STA join (immediate connect caused SoftAP regressions on ESP32 APSTA).

---

## 2. Maintaining the Zephyr driver change

**Patch files (for this Zephyr revision):**

- [`patches/esp32-wifi-drv-apsta.patch`](patches/esp32-wifi-drv-apsta.patch) — SAP vs STA runtime / TX / AP RX (SSID, DHCP, STA connect).
- [`patches/esp32-wifi-drv-scan-done-apsta.patch`](patches/esp32-wifi-drv-scan-done-apsta.patch) — **`scan_done_handler()`** must use the SoftAP device’s **`scan_cb`** when **`NET_REQUEST_WIFI_SCAN`** is issued on SAP (avoids **EXCCAUSE 20 / PC 0** during prescan).
- [`patches/zephyr-dhcpv4-captive-portal-uri.patch`](patches/zephyr-dhcpv4-captive-portal-uri.patch) — DHCP **option 114** (RFC 8910) so phones open **`http://…/generate_204`** on **:80** (matches Rust / ESP-IDF **`dhcpserver`** behaviour).

**Apply** (from your Zephyr clone root, e.g. `zephyrprojects/zephyr`):

```powershell
cd C:\Projetos\zephyrprojects\zephyr
git apply --check ..\esp-ble-provisioning\references\patches\esp32-wifi-drv-apsta.patch
git apply ..\esp-ble-provisioning\references\patches\esp32-wifi-drv-apsta.patch
git apply --check ..\esp-ble-provisioning\references\patches\esp32-wifi-drv-scan-done-apsta.patch
git apply ..\esp-ble-provisioning\references\patches\esp32-wifi-drv-scan-done-apsta.patch
```

If `west update` moved the file and the patch **rejects** or **fuzzes** badly, regenerate from a known-good tree:

```powershell
cd <zephyr>
git diff drivers/wifi/esp32/src/esp_wifi_drv.c > ..\esp-ble-provisioning\references\patches\esp32-wifi-drv-apsta.patch
```

**Long-term:** Open a Zephyr issue / PR with the same logical changes (SAP vs STA runtime state, `iface_is_sap` TX, AP RX on `AP_START`), then drop the local patch when your `west.yml` revision includes the fix.

---

## 3. Code pointer

SoftAP bring-up and constraints are documented in the block comment in [`src/esp_prov/esp_prov_run.c`](../src/esp_prov/esp_prov_run.c) above `net_if_get_wifi_sap()`.
