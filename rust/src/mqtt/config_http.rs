//! TCP port 80: MQTT config form (GET `/`, POST `/mqtt`).
//!
//! **WiFi: provisioning vs saved-creds boot** (`main.rs`):
//! - **BLE provisioning** turns WiFi on only for a **one-shot scan** (`start()` + blocking scan), then
//!   **`stop()`** before BLE advertises — the phone sends credentials; the device **reboots** and never
//!   runs `connect()` during that session. “WiFi works in provisioning” usually means **scan + coexist**
//!   while STA is ephemeral, not the same path as **STA associate + DHCP + HTTP** after reboot.
//! - **Boot with NVS credentials** runs this module: `start_async` → **associate to the saved AP** →
//!   `embassy_net` + DHCP. That exercises **`connect`** and L3; unrelated to whether BT is paired
//!   (`esp_radio::init` still owns the combo radio — “not paired” ≠ RF off).
//!
//! ## Windows `os error 22` after logs stop
//!
//! When the **target resets**, the USB serial link often **drops or re-enumerates** while espflash is
//! reading the port. The host then exits with e.g. **`os error 22`** (“device does not recognize the
//! command”) — that is **consistent with a chip reboot**, not only a flaky cable. **System-level**
//! watchdog or brownout resets are more likely than `software_reset` alone to make Windows treat the
//! USB device as **gone** (full re-enumeration). After reconnecting the monitor, the **first app line**
//! is `[main] reset_reason=…` in `main.rs`; cross-check with `CoreMwdt*` / `SysBrownOut` / etc.

use core::net::Ipv4Addr;
use core::sync::atomic::{AtomicBool, Ordering};

use embassy_executor::Spawner;
use embassy_net::tcp::TcpSocket;
use embassy_net::{Runner, Stack, StackResources};
use embassy_sync::blocking_mutex::raw::CriticalSectionRawMutex;
use embassy_sync::blocking_mutex::Mutex;
use embassy_sync::signal::Signal;
use embassy_time::{Duration, Timer};
use embedded_io_async::Write;
use esp_hal::time::Instant;
use esp_radio::wifi::{AuthMethod, ClientConfig, ModeConfig, WifiController, WifiDevice};
use static_cell::StaticCell;

// Cap WiFi TX power after start_async() to prevent brownout resets on USB-powered boards.
// ESP32-S3 peaks at ~300mA at 20dBm; 44 (11dBm) halves that while still reaching most APs.
// Unit: 0.25dBm. Valid range [8,84] → [2dBm,21dBm]. Must be called after esp_wifi_start().
unsafe extern "C" {
    fn esp_wifi_set_max_tx_power(power: i8) -> i32;
}

use super::config_page::{CONFIG_PAGE_HTML, CONFIG_SAVED_HTML, MqttConfig};

/// After STA associates, the IDF path can still reject the first `esp_wifi_internal_tx` with
/// `ESP_ERR_WIFI_STATE` (0x3006). A short pause before L3/DHCP reduces that race.
const WIFI_STA_SETTLE_BEFORE_L3_MS: u64 = 400;
/// Give `embassy_net`'s `Runner` at least one slice before we poll `Stack` (spawn ordering).
const NET_RUNNER_START_DELAY_MS: u64 = 150;
/// Max wait for 802.11 association after `connect()` (poll `is_connected` / `sta_state`).
const WIFI_CONNECT_TIMEOUT_SECS: u64 = 60;
/// Poll interval while waiting for `Stack::is_link_up` / `config_v4`.
const NET_WAIT_POLL_MS: u64 = 100;
/// Heartbeat log interval while waiting for L2 or DHCP (so stalls are visible on the UART).
const NET_WAIT_HEARTBEAT_MS: u64 = 2_000;
/// Pause before association so the last log line can finish on UART before RF ramps up.
const UART_DRAIN_BEFORE_WIFI_CONNECT_MS: u64 = 100;
/// Poll interval while waiting for `WifiController::is_connected`.
const WIFI_CONNECT_POLL_MS: u64 = 100;

/// Parsed MQTT form posted from HTTP; main takes it and writes NVS (`Nvs` stays on main thread).
pub static MQTT_CONFIG_SAVE: Mutex<CriticalSectionRawMutex, Option<MqttConfig>> =
    Mutex::new(None);

/// 1 TCP listener + 1 active connection + 1 spare for DHCP overlap.
const NET_SOCKET_COUNT: usize = 3;
static STACK_RES: StaticCell<StackResources<NET_SOCKET_COUNT>> = StaticCell::new();

/// Set when [`wait_dhcp_v4`] has completed in [`start_dhcp_http_server`] (STA has a v4 config at that time).
///
/// `Stack` is not `Sync`, so we cannot stash it for live `config_v4()` polls from the main loop; this flag tracks
/// “DHCP succeeded at least once” for LED / UX. (If the link drops later, the flag is not cleared yet.)
static NET_IPV4_READY: AtomicBool = AtomicBool::new(false);

/// Signalled by `wifi_ap_prov` before it reconfigures the WiFi hardware.  `net_task` exits on receipt
/// so the STA embassy-net runner no longer holds the driver while the controller switches to AP mode.
static NET_TASK_STOP: Signal<CriticalSectionRawMutex, ()> = Signal::new();

/// Request the STA `net_task` to exit.  Call this and yield to the executor before switching WiFi mode.
pub fn stop_net_task() {
    NET_TASK_STOP.signal(());
}

/// True after DHCP has successfully configured IPv4 on the STA stack during boot bring-up.
pub fn net_has_ipv4() -> bool {
    NET_IPV4_READY.load(Ordering::Acquire)
}

async fn wait_stack_link_up(stack: &Stack<'static>) {
    use embassy_time::Instant;

    log::info!("[net] wait L2: polling stack.is_link_up() every {}ms", NET_WAIT_POLL_MS);
    let t0 = Instant::now();
    let mut polls: u32 = 0;
    let mut last_hb = t0;
    loop {
        if stack.is_link_up() {
            log::info!(
                "[net] wait L2: link UP after {}ms (polls={})",
                t0.elapsed().as_millis(),
                polls
            );
            return;
        }
        polls += 1;
        Timer::after(Duration::from_millis(NET_WAIT_POLL_MS)).await;
        let now = Instant::now();
        if now.saturating_duration_since(last_hb).as_millis() >= NET_WAIT_HEARTBEAT_MS {
            last_hb = now;
            log::warn!(
                "[net] wait L2: still DOWN — elapsed={}ms polls={} (driver not reporting carrier?)",
                t0.elapsed().as_millis(),
                polls
            );
        }
    }
}

async fn wait_dhcp_v4(stack: &Stack<'static>) -> embassy_net::StaticConfigV4 {
    use embassy_time::Instant;

    log::info!("[net] wait DHCPv4: polling stack.config_v4() every {}ms", NET_WAIT_POLL_MS);
    let t0 = Instant::now();
    let mut polls: u32 = 0;
    let mut last_hb = t0;
    loop {
        if let Some(c) = stack.config_v4() {
            log::info!(
                "[net] wait DHCPv4: lease after {}ms (polls={})",
                t0.elapsed().as_millis(),
                polls
            );
            return c;
        }
        polls += 1;
        Timer::after(Duration::from_millis(NET_WAIT_POLL_MS)).await;
        let now = Instant::now();
        if now.saturating_duration_since(last_hb).as_millis() >= NET_WAIT_HEARTBEAT_MS {
            last_hb = now;
            log::warn!(
                "[net] wait DHCPv4: still no address — elapsed={}ms polls={} link_up={}",
                t0.elapsed().as_millis(),
                polls,
                stack.is_link_up()
            );
        }
    }
}

fn parse_urlencoded(body: &[u8]) -> MqttConfig {
    let mut cfg = MqttConfig::default();
    let Ok(s) = core::str::from_utf8(body) else {
        return cfg;
    };
    for pair in s.split('&') {
        let mut it = pair.splitn(2, '=');
        let Some(k) = it.next() else { continue };
        let v_raw = it.next().unwrap_or("");
        let v = v_raw.replace('+', " ");
        match k {
            "host" => {
                let _ = cfg.host.push_str(v.as_str());
            }
            "port" => {
                if let Ok(p) = v.parse::<u16>() {
                    cfg.port = p;
                }
            }
            "user" => {
                let _ = cfg.user.push_str(v.as_str());
            }
            "password" => {
                let _ = cfg.password.push_str(v.as_str());
            }
            "client_id" => {
                let _ = cfg.client_id.push_str(v.as_str());
            }
            "tls" => {
                cfg.use_tls = v == "1" || v.eq_ignore_ascii_case("on");
            }
            _ => {}
        }
    }
    cfg
}

fn http_body(req: &[u8]) -> &[u8] {
    const SEP: &[u8] = b"\r\n\r\n";
    if let Some(i) = req.windows(SEP.len()).position(|w| w == SEP) {
        &req[i + SEP.len()..]
    } else {
        &[]
    }
}

fn is_post_mqtt(req: &[u8]) -> bool {
    req.starts_with(b"POST /mqtt") || req.starts_with(b"POST /mqtt?")
}

/// Browsers use `GET /`, `GET /?…`, `GET / HTTP/1.1`, etc.
fn is_get_root(req: &[u8]) -> bool {
    const PREFIX: &[u8] = b"GET /";
    if req.len() < PREFIX.len() {
        return false;
    }
    if !req[..PREFIX.len()].eq_ignore_ascii_case(PREFIX) {
        return false;
    }
    match req.get(PREFIX.len()).copied() {
        None | Some(b' ') | Some(b'?') | Some(b'#') => true,
        _ => false,
    }
}

fn is_get_favicon(req: &[u8]) -> bool {
    req.starts_with(b"GET /favicon.ico")
}

#[embassy_executor::task]
pub async fn net_task(mut runner: Runner<'static, WifiDevice<'static>>) {
    log::info!("[net] net_task: started (embassy_net WiFi driver runner)");
    use embassy_futures::select::{select, Either};
    match select(runner.run(), NET_TASK_STOP.wait()).await {
        Either::First(_) => {}
        Either::Second(_) => log::info!("[net] net_task: stopped (AP provisioning requested)"),
    }
}

/// Same as IDF `esp_wifi_connect` completion, but **without** `connect_async`'s event future — we poll
/// `is_connected` / `sta_state` with heartbeats so logs show *where* association stalls (and to match
/// the “short STA burst then stop” style of the provisioning scan path, which never used `connect_async`).
async fn connect_sta_poll_until_associated(controller: &mut WifiController<'_>) -> Result<(), ()> {
    use embassy_time::Instant;
    use esp_radio::wifi::sta_state;

    if let Err(e) = controller.connect() {
        log::error!("[wifi] connect() rejected by driver: {:?}", e);
        return Err(());
    }

    let t0 = Instant::now();
    let deadline = Duration::from_secs(WIFI_CONNECT_TIMEOUT_SECS);
    let mut last_hb = t0;

    loop {
        match controller.is_connected() {
            Ok(true) => {
                log::info!(
                    "[wifi] connect poll: associated after {}ms (sta_state={:?})",
                    t0.elapsed().as_millis(),
                    sta_state()
                );
                return Ok(());
            }
            Err(e) => {
                log::error!(
                    "[wifi] connect poll: disconnected / auth failed ({:?}) sta_state={:?}",
                    e,
                    sta_state()
                );
                return Err(());
            }
            Ok(false) => {}
        }

        if t0.elapsed() > deadline {
            log::error!(
                "[wifi] connect poll: TIMEOUT after {}s (last sta_state={:?})",
                WIFI_CONNECT_TIMEOUT_SECS,
                sta_state()
            );
            return Err(());
        }

        Timer::after(Duration::from_millis(WIFI_CONNECT_POLL_MS)).await;

        let now = Instant::now();
        if now.saturating_duration_since(last_hb).as_millis() >= NET_WAIT_HEARTBEAT_MS {
            last_hb = now;
            log::info!(
                "[wifi] connect poll: still trying… {}ms sta_state={:?}",
                t0.elapsed().as_millis(),
                sta_state()
            );
        }
    }
}

/// STA associate only — call while `Interfaces` still holds `sta`; on `Ok` peel `sta` and call [`start_dhcp_http_server`].
pub async fn wifi_sta_connect_only(
    controller: &mut WifiController<'_>,
    ssid: &str,
    pass: &str,
) -> Result<(), ()> {
    use alloc::string::String;

    log::info!("[wifi] 1/6: stop() before reconfigure");
    let _ = controller.stop();
    log::info!("[wifi] 2/6: set_config(STA) ssid_len={} pass_len={}", ssid.len(), pass.len());
    // Keep esp-radio default PHY (b/g/n): enabling 802.11ax here made `esp_wifi_set_protocol` return
    // ESP_ERR_INVALID_ARG (0x102) on this build/chip — see terminal log "esp_wifi_set_protocol … 258".
    let client_config = ClientConfig::default()
        .with_ssid(String::from(ssid))
        .with_password(String::from(pass));
    let client_config = if pass.is_empty() {
        client_config.with_auth_method(AuthMethod::None)
    } else {
        client_config.with_auth_method(AuthMethod::WpaWpa2Personal)
    };
    if let Err(e) = controller.set_config(&ModeConfig::Client(client_config)) {
        log::error!("[wifi] set_config failed: {:?}", e);
        return Err(());
    }
    log::info!("[wifi] 3/6: start_async() …");
    if let Err(e) = controller.start_async().await {
        log::error!("[wifi] start_async failed: {:?}", e);
        return Err(());
    }
    log::info!("[wifi] 3/6: start_async OK");

    // Reduce peak TX current to avoid brownout on USB-powered boards. Must be after start.
    // 44 = 11dBm in 0.25dBm units; adequate for typical AP distances, much lower peak current.
    let tx_rc = unsafe { esp_wifi_set_max_tx_power(44) };
    if tx_rc != 0 {
        log::warn!("[wifi] set_max_tx_power(44) returned {}", tx_rc);
    } else {
        log::info!("[wifi] TX power capped to 11dBm (44) to reduce brownout risk");
    }

    log::info!(
        "[wifi] 4/6a: connect()+poll next, timeout {}s (not connect_async — see module docs)",
        WIFI_CONNECT_TIMEOUT_SECS
    );
    log::info!("[wifi] 4/6b: ssid='{}'", ssid);
    Timer::after(Duration::from_millis(UART_DRAIN_BEFORE_WIFI_CONNECT_MS)).await;
    log::info!("[wifi] 4/6c: calling connect() then polling is_connected / sta_state");
    connect_sta_poll_until_associated(controller).await?;
    log::info!("[wifi] 4/6: association OK (802.11 connected per driver)");
    log::info!(
        "[wifi] 5/6: settling {}ms before L3/DHCP",
        WIFI_STA_SETTLE_BEFORE_L3_MS
    );
    Timer::after(Duration::from_millis(WIFI_STA_SETTLE_BEFORE_L3_MS)).await;
    log::info!("[wifi] 6/6: STA bring-up done → hand off to embassy_net");
    Ok(())
}

/// DHCP + HTTP on :80 after STA link is up. Consumes `sta`.
pub async fn start_dhcp_http_server(
    spawner: &Spawner,
    sta: WifiDevice<'static>,
) -> Result<Stack<'static>, ()> {
    let cfg = embassy_net::Config::dhcpv4(Default::default());
    let seed = 0x5eed_0000_0000_0000u64
        ^ (Instant::now().duration_since_epoch().as_micros() as u64);

    let resources: &'static mut StackResources<NET_SOCKET_COUNT> =
        STACK_RES.init(StackResources::new());
    let (stack, runner) = embassy_net::new(sta, cfg, resources, seed);

    log::info!("[net] embassy_net::new OK; spawning net_task …");
    if spawner.spawn(net_task(runner)).is_err() {
        log::error!("[net] net_task spawn failed");
        return Err(());
    }

    log::info!(
        "[net] post-spawn delay {}ms (let runner poll driver)",
        NET_RUNNER_START_DELAY_MS
    );
    Timer::after(Duration::from_millis(NET_RUNNER_START_DELAY_MS)).await;

    wait_stack_link_up(&stack).await;
    let v4 = wait_dhcp_v4(&stack).await;
    NET_IPV4_READY.store(true, Ordering::Release);

    let ip = v4.address.address();
    let prefix = v4.address.prefix_len();
    log::info!(
        "[net] IPv4 address: {}/{}  gateway: {:?}  dns_servers: {:?}",
        ip,
        prefix,
        v4.gateway,
        v4.dns_servers
    );
    log::info!("[net] MQTT config page: http://{}/", ip);
    let listen_ip = v4.address.address();

    log::info!("[net] spawning http_server_task bind {}:80 …", listen_ip);
    if spawner
        .spawn(http_server_task(stack.clone(), listen_ip))
        .is_err()
    {
        log::error!("[net] http_server_task spawn failed");
        return Err(());
    }
    log::info!("[net] http_server_task spawned");

    Ok(stack)
}

/// Connect STA, then run DHCP + HTTP (spawns `net_task` + `http_server_task`).
#[allow(dead_code)] // Convenience; `main` connects first then peels `sta` from [`Interfaces`].
pub async fn bringup_network_http(
    spawner: &Spawner,
    controller: &mut WifiController<'_>,
    sta: WifiDevice<'static>,
    ssid: &str,
    pass: &str,
) -> Result<Stack<'static>, ()> {
    wifi_sta_connect_only(controller, ssid, pass).await?;
    start_dhcp_http_server(spawner, sta).await
}

#[embassy_executor::task]
async fn http_server_task(stack: Stack<'static>, listen_ip: Ipv4Addr) {
    log::info!(
        "[net] HTTP server: listening on {}:80 (use this IP in the browser; AP client isolation blocks LAN→STA)",
        listen_ip
    );

    let mut sock_rx = [0u8; 2048];
    let mut sock_tx = [0u8; 2048];

    'conn: loop {
        let mut socket = TcpSocket::new(stack, &mut sock_rx, &mut sock_tx);
        socket.set_timeout(Some(Duration::from_secs(120)));
        // Bind the STA’s DHCP address — some smoltcp/embassy setups don’t accept inbound SYN on 0.0.0.0.
        if let Err(e) = socket.accept((listen_ip, 80)).await {
            log::warn!("[net] HTTP accept on {}:80: {:?}", listen_ip, e);
            Timer::after(Duration::from_millis(500)).await;
            continue;
        }

        if let Some(ep) = socket.remote_endpoint() {
            log::info!("[net] HTTP: accepted from {:?}", ep);
        }

        let mut req_buf = [0u8; 2048];
        let mut n = 0usize;
        loop {
            if n >= req_buf.len() {
                break;
            }
            let got = match socket.read(&mut req_buf[n..]).await {
                Ok(g) => g,
                Err(e) => {
                    log::warn!("[net] HTTP read: {:?}", e);
                    continue 'conn;
                }
            };
            if got == 0 {
                break;
            }
            n += got;
            if req_buf[..n].windows(4).any(|w| w == b"\r\n\r\n") {
                break;
            }
        }
        if n == 0 {
            continue;
        }
        let req = &req_buf[..n];

        if is_post_mqtt(req) {
            let body = http_body(req);
            let cfg = parse_urlencoded(body);
            // Safety: `lock_mut` is not re-entered from this closure.
            unsafe {
                MQTT_CONFIG_SAVE.lock_mut(|slot| {
                    *slot = Some(cfg);
                });
            }
            let _ = socket
                .write_all(
                    b"HTTP/1.0 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n",
                )
                .await;
            let _ = socket.write_all(CONFIG_SAVED_HTML.as_bytes()).await;
        } else if is_get_root(req) {
            let _ = socket
                .write_all(
                    b"HTTP/1.0 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n",
                )
                .await;
            let _ = socket.write_all(CONFIG_PAGE_HTML.as_bytes()).await;
        } else if is_get_favicon(req) {
            let _ = socket
                .write_all(
                    b"HTTP/1.0 204 No Content\r\nConnection: close\r\n\r\n",
                )
                .await;
        } else {
            log::info!(
                "[net] HTTP: unhandled request first line ({} bytes total)",
                n
            );
            let _ = socket
                .write_all(
                    b"HTTP/1.0 404 Not Found\r\nContent-Type: text/plain\r\nConnection: close\r\n\r\nNot Found",
                )
                .await;
        }
        let _ = socket.flush().await;
        socket.close();
        Timer::after(Duration::from_millis(50)).await;
    }
}
