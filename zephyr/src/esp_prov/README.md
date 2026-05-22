# Optional Kconfig fragments

DHCP option strings for SoftAP (DNS / captive portal) are **Zephyr** `CONFIG_NET_DHCPV4_SERVER_OPTION_*` symbols in **`prj.conf`**, not ad hoc fragments under **`conf/`** — keep them aligned with **`CONFIG_ESP_PROV_SOFTAP_IPV4_GATEWAY`**.

To merge extra options without editing `prj.conf` (e.g. tracing):

```text
west build -- -DEXTRA_CONF_FILE=trace-app.conf
```

(Later files override earlier ones where symbols conflict.)
