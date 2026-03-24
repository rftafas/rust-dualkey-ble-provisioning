//! WiFi SoftAP provisioning: Espressif protocomm over HTTP.
//!
//! Same protocol as BLE provisioning (`esp_prov`) but transported over HTTP POST
//! instead of GATT characteristics.  The Espressif "ESP BLE Provisioning" app
//! supports both transports; select **SoftAP** in the app (or scan the QR code
//! with `"transport":"softap"`).
//!
//! Endpoints (POST to each):
//!   /proto-ver    → JSON capability string (no encryption)
//!   /prov-session → sec1 handshake (establishes AES-256-CTR cipher)
//!   /prov-config  → WiFi SetConfig / ApplyConfig / GetStatus (encrypted)
//!   /prov-scan    → WiFi scan results (encrypted)
//!
//! `run()` returns `Some((ssid, pass))` on success or `None` on timeout/cancel.
//!
//! **Reset/reboot is not done here** — that is **application** policy. This module
//! only runs the transport. Note: the AP `WifiDevice` and static stack resources
//! are consumed for the rest of this process lifetime; the app typically reboots
//! or otherwise re-inits the radio if it needs SoftAP provisioning again.

use core::net::Ipv4Addr;
use core::sync::atomic::{AtomicBool, Ordering};

use embassy_executor::Spawner;
use embassy_futures::yield_now;
use embassy_net::tcp::TcpSocket;
use embassy_net::udp::{PacketMetadata, UdpSocket};
use embassy_net::{IpAddress, IpEndpoint, Runner, Stack, StackResources, StaticConfigV4};
use embassy_time::{Duration, Instant, Timer};
use embedded_io_async::Write as _;
use esp_hal::gpio::Input;
use esp_radio::wifi::{AccessPointConfig, ClientConfig, ModeConfig, ScanConfig, WifiController, WifiDevice};
use rgb::Grb;
use smart_leds_trait::SmartLedsWrite;
use static_cell::StaticCell;

use crate::esp_prov::{protocomm, sec1, SESSION_RESPONSE_SEC0, PROV_DEFAULT_PIN};

// TX power cap — same as STA path: 44 × 0.25 dBm = 11 dBm.
unsafe extern "C" {
    fn esp_wifi_set_max_tx_power(power: i8) -> i32;
}

/// IP address the device uses for the provisioning AP.
const AP_GW: Ipv4Addr = Ipv4Addr::new(192, 168, 4, 1);

/// SSID advertised by the provisioning AP.
pub const AP_SSID: &str = "PROV_DualKey";

/// Provisioning session timeout (ms).  After this the device reboots per spec.
const PROV_TIMEOUT_MS: u64 = 5 * 60 * 1000;

/// Debounce window after entering provisioning before the cancel button is polled.
const CANCEL_IGNORE_MS: u64 = 2_000;

/// proto-ver JSON sent to the provisioning app.
const PROTO_VER_JSON: &[u8] =
    b"{\"prov\":{\"ver\":\"v1.1\",\"sec_ver\":1,\"sec_patch_ver\":0,\"cap\":[\"wifi_scan\"]}}";

/// Guard: `run()` can only be called once per boot (AP device + stack resources are consumed).
static AP_PROV_USED: AtomicBool = AtomicBool::new(false);

/// Static embassy-net socket resources for the AP stack (consumed on first call to `run()`).
/// Needs 3 concurrent sockets: HTTP TCP + DHCP UDP + DNS UDP.
static AP_STACK_RES: StaticCell<StackResources<5>> = StaticCell::new();

// ─── HTTP activity log (USB-CDC drops during WiFi AP; dump after provisioning) ─
//
// log::info! calls during WiFi AP operation are silently dropped by the USB-CDC
// writer.  We accumulate key HTTP events into a static byte buffer and flush the
// whole thing at the END of provisioning (after WiFi stops, when USB-CDC has
// had time to reconnect and drain).

use core::sync::atomic::{AtomicUsize, Ordering as AO};

const PROV_LOG_CAP: usize = 1024;
static PROV_LOG_DATA: StaticCell<[u8; PROV_LOG_CAP]> = StaticCell::new();
static PROV_LOG_WR:  AtomicUsize = AtomicUsize::new(0);
static PROV_LOG_PTR: AtomicUsize = AtomicUsize::new(0);

fn plog_init(buf: &'static mut [u8; PROV_LOG_CAP]) {
    PROV_LOG_PTR.store(buf.as_ptr() as usize, AO::Relaxed);
    PROV_LOG_WR.store(0, AO::Relaxed);
}

fn plog(msg: &str) {
    let ptr = PROV_LOG_PTR.load(AO::Relaxed);
    if ptr == 0 { return; }
    // SAFETY: ptr points to a static buffer initialised by plog_init(); single-executor.
    let buf = unsafe { core::slice::from_raw_parts_mut(ptr as *mut u8, PROV_LOG_CAP) };
    let wr = PROV_LOG_WR.load(AO::Relaxed);
    let bytes = msg.as_bytes();
    let avail = PROV_LOG_CAP.saturating_sub(wr + 1); // keep room for '\n'
    let n = bytes.len().min(avail);
    if n == 0 { return; }
    buf[wr..wr + n].copy_from_slice(&bytes[..n]);
    buf[wr + n] = b'\n';
    PROV_LOG_WR.store(wr + n + 1, AO::Relaxed);
}

fn plog_flush() {
    let ptr = PROV_LOG_PTR.load(AO::Relaxed);
    let wr  = PROV_LOG_WR.load(AO::Relaxed);
    if ptr == 0 || wr == 0 {
        log::info!("[ap_prov] HTTP exchange log: (no requests received)");
        return;
    }
    log::info!("[ap_prov] ── HTTP exchange log ({} bytes) ──", wr);
    let buf = unsafe { core::slice::from_raw_parts(ptr as *const u8, PROV_LOG_CAP) };
    // Print line-by-line so each entry is one log message.
    let content = &buf[..wr];
    let mut start = 0;
    for (i, &b) in content.iter().enumerate() {
        if b == b'\n' {
            if let Ok(s) = core::str::from_utf8(&content[start..i]) {
                log::info!("[http] {}", s);
            }
            start = i + 1;
        }
    }
    log::info!("[ap_prov] ── end of HTTP log ──");
}

// HTTP server socket and request buffers moved to statics so they are not part of the
// http_prov_server future's state machine.  Without this, the 6 KB of buffers nest inside
// run()'s state machine, which (combined with the blink_fut generic captures) overflows the
// async state machine size limits and causes a silent hang after the QR payload log.
static HTTP_SOCK_RX:  StaticCell<[u8; 2048]> = StaticCell::new();
static HTTP_SOCK_TX:  StaticCell<[u8; 2048]> = StaticCell::new();
static HTTP_REQ_BUF:  StaticCell<[u8; 2048]> = StaticCell::new();

// ─── Embassy tasks ───────────────────────────────────────────────────────────

#[embassy_executor::task]
async fn ap_net_task(mut runner: Runner<'static, WifiDevice<'static>>) {
    runner.run().await;
}

macro_rules! mk_static_ap {
    ($t:ty, $val:expr) => {{
        static CELL: static_cell::StaticCell<$t> = static_cell::StaticCell::new();
        CELL.uninit().write(($val))
    }};
}

/// Minimal DNS server: responds to every A-record query with `AP_GW`.
/// This prevents Android/iOS from detecting "no internet" and re-routing HTTP
/// traffic through mobile data (which would bypass our TCP server on port 80).
#[embassy_executor::task]
async fn ap_dns_task(stack: Stack<'static>) {
    let rx_meta = mk_static_ap!([PacketMetadata; 4], [PacketMetadata::EMPTY; 4]);
    let rx_buf  = mk_static_ap!([u8; 512],            [0u8; 512]);
    let tx_meta = mk_static_ap!([PacketMetadata; 4], [PacketMetadata::EMPTY; 4]);
    let tx_buf  = mk_static_ap!([u8; 512],            [0u8; 512]);

    let mut udp = UdpSocket::new(stack, rx_meta, rx_buf, tx_meta, tx_buf);
    if udp.bind(53).is_err() {
        log::warn!("[dns] bind :53 failed");
        return;
    }
    log::info!("[dns] DNS server on :53 (redirect all → {})", AP_GW);

    let gw_octets = AP_GW.octets();
    let mut rx = [0u8; 512];
    let mut tx = [0u8; 512];

    loop {
        let (len, meta) = match udp.recv_from(&mut rx).await {
            Ok(v) => v,
            Err(e) => { log::warn!("[dns] recv error: {:?}", e); continue; }
        };
        if len < 12 { continue; }

        // Walk the question section to find its end.
        let mut pos = 12usize;
        while pos < len {
            let llen = rx[pos] as usize;
            if llen == 0 { pos += 1; break; }
            if llen & 0xC0 == 0xC0 { pos += 2; break; } // compressed pointer
            pos += llen + 1;
        }
        if pos + 4 > len { continue; } // truncated
        let qtype = u16::from_be_bytes([rx[pos], rx[pos + 1]]);
        pos += 4; // skip QTYPE + QCLASS
        let q_end = pos;

        // Build response.
        let mut w = 0usize;
        tx[w..w+2].copy_from_slice(&rx[0..2]);         w += 2; // txid
        tx[w..w+2].copy_from_slice(&[0x81, 0x80]);     w += 2; // QR=1 RA=1
        tx[w..w+2].copy_from_slice(&[0x00, 0x01]);     w += 2; // QDCOUNT=1
        let add_answer = qtype == 1; // A record only
        tx[w..w+2].copy_from_slice(if add_answer { &[0x00, 0x01] } else { &[0x00, 0x00] }); w += 2;
        tx[w..w+4].copy_from_slice(&[0x00, 0x00, 0x00, 0x00]); w += 4; // NS+AR = 0
        // Question section verbatim.
        let qlen = q_end - 12;
        if w + qlen + 16 > tx.len() { continue; }
        tx[w..w+qlen].copy_from_slice(&rx[12..q_end]); w += qlen;
        // Answer (A record → AP_GW).
        if add_answer {
            tx[w..w+2].copy_from_slice(&[0xC0, 0x0C]); w += 2; // name ptr → offset 12
            tx[w..w+2].copy_from_slice(&[0x00, 0x01]); w += 2; // type A
            tx[w..w+2].copy_from_slice(&[0x00, 0x01]); w += 2; // class IN
            tx[w..w+4].copy_from_slice(&[0x00, 0x00, 0x00, 0x00]); w += 4; // TTL 0
            tx[w..w+2].copy_from_slice(&[0x00, 0x04]); w += 2; // RDLEN 4
            tx[w..w+4].copy_from_slice(&gw_octets);    w += 4; // RDATA = AP_GW
        }
        let dest = IpEndpoint::new(meta.endpoint.addr, 53);
        match udp.send_to(&tx[..w], dest).await {
            Ok(()) => log::info!("[dns] query (type {}) → {}", qtype, AP_GW),
            Err(e) => log::warn!("[dns] send error: {:?}", e),
        }
    }
}

#[embassy_executor::task]
async fn ap_dhcp_task(stack: Stack<'static>) {
    let rx_meta = mk_static_ap!([PacketMetadata; 4], [PacketMetadata::EMPTY; 4]);
    let rx_buf  = mk_static_ap!([u8; 1500], [0u8; 1500]);
    let tx_meta = mk_static_ap!([PacketMetadata; 4], [PacketMetadata::EMPTY; 4]);
    let tx_buf  = mk_static_ap!([u8; 1500], [0u8; 1500]);

    let mut udp = UdpSocket::new(stack, rx_meta, rx_buf, tx_meta, tx_buf);
    udp.bind(67).unwrap();
    log::info!("[ap_prov] DHCP server on :67 (leases 192.168.4.50-200)");

    let mut gw_buf = [AP_GW];
    let dns_buf    = [AP_GW]; // tell clients to use us as DNS → captive portal flow works
    let mut server_opts = edge_dhcp::server::ServerOptions::new(AP_GW, Some(&mut gw_buf));
    server_opts.dns         = &dns_buf;
    server_opts.captive_url = Some("http://192.168.4.1/generate_204"); // RFC 8910
    let mut server = edge_dhcp::server::Server::<_, 16>::new(
        || Instant::now().as_secs(),
        AP_GW,
    );
    let mut rx = [0u8; 576];
    let mut tx = [0u8; 576];
    let mut lease_count: u32 = 0;

    loop {
        let (len, meta) = match udp.recv_from(&mut rx).await {
            Ok(v) => v,
            Err(e) => { log::warn!("[dhcp] recv error: {:?}", e); continue; }
        };
        log::info!("[dhcp] pkt {} B from {:?}", len, meta.endpoint);
        let request = match edge_dhcp::Packet::decode(&rx[..len]) {
            Ok(r) => r,
            Err(e) => { log::warn!("[dhcp] decode error: {:?}", e); continue; }
        };
        log::info!("[dhcp] client mac {:02x?}", &request.chaddr[..6]);
        let mut opt_buf = edge_dhcp::Options::buf();
        if let Some(reply) = server.handle_request(&mut opt_buf, &server_opts, &request) {
            let tx_len = reply.encode(&mut tx).map(|b| b.len()).unwrap_or(0);
            if tx_len > 0 {
                let dest = IpEndpoint::new(IpAddress::v4(255, 255, 255, 255), 68);
                match udp.send_to(&tx[..tx_len], dest).await {
                    Ok(()) => {
                        lease_count += 1;
                        log::info!("[dhcp] sent reply {} B (lease #{})", tx_len, lease_count);
                    }
                    Err(e) => log::warn!("[dhcp] send error: {:?}", e),
                }
            }
        }
    }
}

// ─── Public entry point ──────────────────────────────────────────────────────

/// Bring up the provisioning AP and run the HTTP protocomm server until credentials
/// are received, `cancel_key` is pressed, or the 5-minute timeout fires.
///
/// Returns `Some((ssid, pass))` on success, or `None` on timeout/cancel.
/// Whether to reset, reconfigure Wi‑Fi, or restart BLE is entirely up to the caller.
pub async fn run<W>(
    controller: &mut WifiController<'_>,
    ap_device: WifiDevice<'static>,
    spawner: &Spawner,
    rng: &mut (impl rand_core::RngCore + rand_core::CryptoRng),
    cancel_key: &Input<'_>,
    ws2812: &mut W,
) -> Option<(heapless::String<32>, heapless::String<64>)>
where
    W: SmartLedsWrite<Color = Grb<u8>>,
{
    if AP_PROV_USED.swap(true, Ordering::SeqCst) {
        log::warn!("[ap_prov] already used this session; app must reset or full re-init to use AP prov again");
        return None;
    }

    // Initialise the HTTP activity log buffer (flushed after provisioning ends).
    plog_init(PROV_LOG_DATA.init([0u8; PROV_LOG_CAP]));

    // Stop the STA net_task runner *before* touching the controller so its runner
    // does not fire esp_wifi_internal_tx calls against the AP-mode driver (which
    // returns ESP_ERR_WIFI_IF = 12295 and corrupts the AP interface early state).
    crate::mqtt::config_http::stop_net_task();
    // Yield to the executor several times so net_task actually gets to process the
    // signal and exits its runner loop before we call controller.stop().
    for _ in 0..20 {
        yield_now().await;
    }
    Timer::after(Duration::from_millis(100)).await;

    // ── WiFi scan (cache for /prov-scan) ──────────────────────────────────
    scan_wifi_for_prov(controller);

    // ── Start AP ──────────────────────────────────────────────────────────
    let _ = controller.stop();
    let ap_cfg = AccessPointConfig::default().with_ssid(AP_SSID.into());
    if let Err(e) = controller.set_config(&ModeConfig::AccessPoint(ap_cfg)) {
        log::error!("[ap_prov] set_config AP: {:?}", e);
        return None;
    }
    if let Err(e) = controller.start_async().await {
        log::error!("[ap_prov] start AP: {:?}", e);
        return None;
    }
    let tx_rc = unsafe { esp_wifi_set_max_tx_power(44) };
    if tx_rc != 0 { log::warn!("[ap_prov] set_max_tx_power returned {}", tx_rc); }

    // ── embassy-net AP stack (static IP 192.168.4.1/24) ───────────────────
    let net_cfg = embassy_net::Config::ipv4_static(StaticConfigV4 {
        address: embassy_net::Ipv4Cidr::new(AP_GW, 24),
        gateway: Some(AP_GW),
        dns_servers: Default::default(),
    });
    let seed = Instant::now().as_micros() as u64 ^ 0xdead_beef_cafe_babe;
    let (stack, runner) = embassy_net::new(
        ap_device,
        net_cfg,
        AP_STACK_RES.init(StackResources::new()),
        seed,
    );
    spawner.spawn(ap_net_task(runner)).ok();
    spawner.spawn(ap_dhcp_task(stack)).ok();
    spawner.spawn(ap_dns_task(stack)).ok();

    // Wait for AP link
    while !stack.is_link_up() {
        Timer::after(Duration::from_millis(200)).await;
    }
    log::info!(
        "[ap_prov] AP '{}' is up at {}. Connect phone, open ESP BLE Provisioning app → SoftAP transport.",
        AP_SSID, AP_GW
    );
    log::info!("[ap_prov] QR payload: {{\"ver\":\"v1\",\"name\":\"{}\",\"pop\":\"{}\",\"transport\":\"softap\"}}",
        AP_SSID, PROV_DEFAULT_PIN);
    log::info!("[ap_prov] BLE QR:    {{\"ver\":\"v1\",\"name\":\"PROV_DualKey\",\"pop\":\"{}\",\"transport\":\"ble\"}}", PROV_DEFAULT_PIN);

    // ── Run HTTP prov server with cancel + timeout + LED blink ────────────
    let blue = crate::led_strip::PAIRING_BLUE;
    let black: Grb<u8> = crate::led_strip::BLACK;
    let _ = ws2812.write([blue, blue].iter().copied());

    let http_fut = http_prov_server(stack, rng);
    let timeout_fut = Timer::after(Duration::from_millis(PROV_TIMEOUT_MS));
    let cancel_fut = async {
        // Ignore the key for a debounce window (user just released the 10s hold).
        Timer::after(Duration::from_millis(CANCEL_IGNORE_MS)).await;
        let mut prev = false; // assume released after the ignore window
        loop {
            Timer::after(Duration::from_millis(50)).await;
            let now = cancel_key.is_low(); // active-low: true = pressed
            if !prev && now { return; }
            prev = now;
        }
    };
    let mut blink_lit = false;
    let blink_fut = async {
        loop {
            Timer::after(Duration::from_millis(crate::led_strip::BLINK_HALF_MS as u64)).await;
            blink_lit = !blink_lit;
            let c = if blink_lit { blue } else { black };
            let _ = ws2812.write([c, c].iter().copied());
        }
    };
    use embassy_futures::select::{select4, Either4};
    #[allow(unreachable_patterns)]
    let result = match select4(http_fut, timeout_fut, cancel_fut, blink_fut).await {
        Either4::First(creds) => { plog("OUTCOME: provisioning complete"); creds }
        Either4::Second(_)   => { log::info!("[ap_prov] 5-min timeout"); plog("OUTCOME: 5-min timeout"); None }
        Either4::Third(_)    => { log::info!("[ap_prov] cancelled by button 1"); plog("OUTCOME: cancelled"); None }
        Either4::Fourth(_)   => unreachable!(), // blink loop never terminates
    };
    // Flush the HTTP exchange log now — USB-CDC can drain once AP traffic has stopped.
    plog_flush();
    result
}

// ─── WiFi scan helper ────────────────────────────────────────────────────────

fn scan_wifi_for_prov(controller: &mut WifiController<'_>) {
    let _ = controller.stop();
    if let Err(e) = controller.set_config(&ModeConfig::Client(ClientConfig::default())) {
        log::warn!("[ap_prov] scan STA config: {:?}", e);
        return;
    }
    if let Err(e) = controller.start() {
        log::warn!("[ap_prov] scan STA start: {:?}", e);
        return;
    }
    match controller.scan_with_config(ScanConfig::default()) {
        Ok(results) => {
            log::info!("[ap_prov] WiFi scan: {} networks cached for /prov-scan", results.len());
            crate::esp_prov::cache_scan_results(&results);
        }
        Err(e) => log::warn!("[ap_prov] WiFi scan failed: {:?}", e),
    }
    let _ = controller.stop();
}

// ─── HTTP provisioning server ────────────────────────────────────────────────

/// Request kind after parsing the first line of an HTTP request.
#[derive(Clone, Copy, Debug)]
enum ReqKind {
    ProtoVer,
    Session,
    Config,
    Scan,
    /// Android /generate_204, iOS /hotspot-detect.html, Windows /ncsi.txt …
    /// Respond with 204 so the OS believes the AP has internet and keeps its
    /// routing table pointing 192.168.4.x traffic through DualKey (not mobile data).
    CaptiveCheck,
    Unknown,
}

async fn http_prov_server(
    stack: Stack<'static>,
    rng: &mut (impl rand_core::RngCore + rand_core::CryptoRng),
) -> Option<(heapless::String<32>, heapless::String<64>)> {
    log::info!("[ap_prov] http_prov_server: starting");
    let mut sec1_state = sec1::Sec1State::new();
    let mut post_cipher: Option<sec1::PostHandshakeCipher> = None;
    let mut pending_ssid: heapless::String<32> = heapless::String::new();
    let mut pending_pass: heapless::String<64> = heapless::String::new();
    let mut config_applied = false;

    let sock_rx  = HTTP_SOCK_RX.init([0u8; 2048]);
    let sock_tx  = HTTP_SOCK_TX.init([0u8; 2048]);
    let req_buf  = HTTP_REQ_BUF.init([0u8; 2048]);

    'conn: loop {
        let mut socket = TcpSocket::new(stack, sock_rx, sock_tx);
        socket.set_timeout(Some(Duration::from_secs(30)));
        log::info!("[ap_prov] waiting for TCP connection on port 80 (any IP)");
        if let Err(e) = socket.accept(80u16).await {
            log::warn!("[ap_prov] HTTP accept error: {:?}", e);
            Timer::after(Duration::from_millis(100)).await;
            continue;
        }
        log::info!("[ap_prov] client connected");
        plog("--- new connection ---");

        // Handle keep-alive: multiple requests per connection.
        loop {
            let (kind, body_start, body_len) =
                match read_request(&mut socket, req_buf.as_mut()).await {
                    Some(v) => v,
                    None => {
                        log::info!("[ap_prov] connection closed");
                        plog("connection closed");
                        continue 'conn;
                    }
                };
            log::info!("[ap_prov] {:?} body_len={}", kind, body_len);

            let result = handle_request(
                &mut socket,
                kind,
                &req_buf[body_start..body_start + body_len],
                &mut sec1_state,
                &mut post_cipher,
                &mut pending_ssid,
                &mut pending_pass,
                &mut config_applied,
                rng,
            ).await;

            if result {
                return Some((pending_ssid.clone(), pending_pass.clone()));
            }
        }
    }
}

/// Read one HTTP request into `buf`.  Returns `(kind, body_start, body_len)` or `None`.
async fn read_request(
    socket: &mut TcpSocket<'_>,
    buf: &mut [u8],
) -> Option<(ReqKind, usize, usize)> {
    // Read byte-by-byte until we see \r\n\r\n (end of headers).
    let mut n = 0usize;
    let header_end = loop {
        if n >= buf.len() {
            log::warn!("[ap_prov] HTTP request too large");
            return None;
        }
        match socket.read(&mut buf[n..n + 1]).await {
            Ok(0) | Err(_) => return None,
            Ok(_) => {}
        }
        n += 1;
        if n >= 4 && &buf[n - 4..n] == b"\r\n\r\n" {
            break n;
        }
    };

    // Log first line of the request live and to the plog backup buffer.
    let first_line_end = buf[..header_end].iter().position(|&b| b == b'\r').unwrap_or(header_end);
    if let Ok(line) = core::str::from_utf8(&buf[..first_line_end]) {
        log::info!("[ap_prov] >> {}", line);
        plog(line);
    }

    // Classify by first line (method + path).
    let kind = classify(&buf[..header_end]);

    // Parse Content-Length.
    let content_length: usize = buf[..header_end]
        .windows(16)
        .position(|w| w.eq_ignore_ascii_case(b"content-length: ") || w.eq_ignore_ascii_case(b"content-length:\t"))
        .and_then(|pos| {
            let rest = &buf[pos + 16..header_end];
            let end = rest.iter().position(|&b| b == b'\r' || b == b'\n').unwrap_or(rest.len());
            core::str::from_utf8(&rest[..end]).ok().and_then(|s| s.trim().parse().ok())
        })
        .unwrap_or(0);

    // Read body.
    let body_start = header_end;
    let body_end = body_start + content_length;
    if body_end > buf.len() {
        log::warn!("[ap_prov] HTTP body too large ({} bytes)", content_length);
        return None;
    }
    while n < body_end {
        match socket.read(&mut buf[n..body_end]).await {
            Ok(0) | Err(_) => return None,
            Ok(got) => n += got,
        }
    }

    if content_length > 0 {
        log_hex("body in", &buf[body_start..body_end]);
    }

    Some((kind, body_start, content_length))
}

/// Log up to 32 bytes of `data` as compact hex — useful for protocol debugging.
fn log_hex(label: &str, data: &[u8]) {
    let show = data.len().min(32);
    log::info!("[ap_prov] {} ({} B): {:02x?}{}", label, data.len(), &data[..show],
        if data.len() > 32 { "…" } else { "" });
}

fn classify(header_bytes: &[u8]) -> ReqKind {
    let h = header_bytes;
    if contains(h, b"/proto-ver")         { ReqKind::ProtoVer }
    else if contains(h, b"/prov-session") { ReqKind::Session }
    else if contains(h, b"/prov-config")  { ReqKind::Config }
    else if contains(h, b"/prov-scan")    { ReqKind::Scan }
    else if contains(h, b"/generate_204")
         || contains(h, b"/hotspot-detect")
         || contains(h, b"/ncsi.txt")
         || contains(h, b"/canonical")
         || contains(h, b"/redirect")     { ReqKind::CaptiveCheck }
    else { ReqKind::Unknown }
}

fn contains(haystack: &[u8], needle: &[u8]) -> bool {
    haystack.windows(needle.len()).any(|w| w == needle)
}

/// Handle one prov request.  Returns `true` when provisioning is complete.
async fn handle_request(
    socket: &mut TcpSocket<'_>,
    kind: ReqKind,
    body: &[u8],
    sec1_state: &mut sec1::Sec1State,
    post_cipher: &mut Option<sec1::PostHandshakeCipher>,
    pending_ssid: &mut heapless::String<32>,
    pending_pass: &mut heapless::String<64>,
    config_applied: &mut bool,
    rng: &mut (impl rand_core::RngCore + rand_core::CryptoRng),
) -> bool {
    match kind {
        ReqKind::ProtoVer => {
            send_ok(socket, PROTO_VER_JSON).await;
        }

        ReqKind::Session => {
            let mut session_resp_buf = [0u8; 256];
            let n = body.len().min(session_resp_buf.len());
            let mut work = [0u8; 256];
            work[..n].copy_from_slice(&body[..n]);
            log_hex("session raw", &work[..n]);

            match sec1::handle_session(&work[..n], sec1_state, rng, PROV_DEFAULT_PIN.as_bytes(), &mut session_resp_buf) {
                sec1::SessionResponse::Sec1(resp) => {
                    log_hex("session resp", resp);
                    // Always update the cipher when the handshake completes — handles reconnect.
                    if let Some(c) = sec1_state.post_handshake_cipher() {
                        *post_cipher = Some(c);
                        log::info!("[ap_prov] sec1 handshake complete — AES-256-CTR active");
                        plog("sec1 handshake DONE");
                    }
                    send_ok(socket, resp).await;
                }
                sec1::SessionResponse::Sec0 => {
                    log::warn!("[ap_prov] sec1 parse failed — sending Sec0 fallback (raw below)");
                    log_hex("session raw (FAILED)", &work[..n]);
                    send_ok(socket, &SESSION_RESPONSE_SEC0).await;
                }
            }
        }

        ReqKind::Config => {
            let mut plain = [0u8; 256];
            let n = body.len().min(plain.len());
            plain[..n].copy_from_slice(&body[..n]);
            let encrypted = post_cipher.is_some();
            if let Some(ref mut c) = post_cipher { c.apply(&mut plain[..n]); }
            log_hex(if encrypted { "config plain (decrypted)" } else { "config plain (no cipher)" }, &plain[..n]);

            let mut config_resp = [0u8; 64];
            let (result, mut cr_len) = protocomm::handle_prov_config_write(
                &plain[..n], pending_ssid, pending_pass, &mut config_resp,
            );

            use protocomm::ProvConfigResult;
            let done = match result {
                ProvConfigResult::ApplyConfig => {
                    log::info!("[ap_prov] ApplyConfig: ssid='{}' pass_len={}", pending_ssid.as_str(), pending_pass.len());
                    plog("ApplyConfig received");
                    *config_applied = true;
                    false
                }
                ProvConfigResult::GetStatus if *config_applied => {
                    log::info!("[ap_prov] GetStatus → responding Connected (provisioning done)");
                    cr_len = protocomm::encode_resp_get_status(&mut config_resp, true);
                    true
                }
                ProvConfigResult::GetStatus => {
                    log::warn!("[ap_prov] GetStatus received before ApplyConfig — credentials not ready");
                    false
                }
                _ => false,
            };

            if let Some(ref mut c) = post_cipher { c.apply(&mut config_resp[..cr_len]); }
            log_hex("config resp (encrypted)", &config_resp[..cr_len]);
            send_ok(socket, &config_resp[..cr_len]).await;
            if done { return true; }
        }

        ReqKind::Scan => {
            let mut plain = [0u8; 64];
            let n = body.len().min(plain.len());
            plain[..n].copy_from_slice(&body[..n]);
            let encrypted = post_cipher.is_some();
            if let Some(ref mut c) = post_cipher { c.apply(&mut plain[..n]); }
            log_hex(if encrypted { "scan plain (decrypted)" } else { "scan plain (no cipher)" }, &plain[..n]);

            let (aps, ap_count) = crate::esp_prov::cached_scan_results();
            let mut scan_resp = [0u8; 512];
            let (_r, sr_len) = protocomm::handle_prov_scan_write(&plain[..n], &mut scan_resp, aps, ap_count);
            log::info!("[ap_prov] scan resp plaintext len={}", sr_len);
            if let Some(ref mut c) = post_cipher { c.apply(&mut scan_resp[..sr_len]); }
            send_ok(socket, &scan_resp[..sr_len]).await;
        }

        ReqKind::CaptiveCheck => {
            // Satisfy Android / iOS connectivity probes so the OS keeps traffic
            // routed through DualKey rather than falling back to mobile data.
            log::info!("[ap_prov] << 204 (captive portal check)");
            plog("  204 captive check");
            let _ = socket.write_all(b"HTTP/1.0 204 No Content\r\nContent-Length: 0\r\n\r\n").await;
            let _ = socket.flush().await;
        }

        ReqKind::Unknown => {
            let _ = socket.write_all(b"HTTP/1.0 404 Not Found\r\nContent-Length: 0\r\n\r\n").await;
            let _ = socket.flush().await;
        }
    }
    false
}

/// Send `HTTP/1.0 200 OK` with a binary body.
async fn send_ok(socket: &mut TcpSocket<'_>, body: &[u8]) {
    log::info!("[ap_prov] << 200 OK len={}", body.len());
    {
        let mut tmp = [0u8; 32];
        let msg = fmt_plog_resp(&mut tmp, body.len());
        plog(msg);
    }
    log_hex("resp body", body);
    let mut hdr = [0u8; 96];
    let hdr_len = build_ok_header(&mut hdr, body.len());
    let _ = socket.write_all(&hdr[..hdr_len]).await;
    let _ = socket.write_all(body).await;
    let _ = socket.flush().await;
}

fn build_ok_header(buf: &mut [u8; 96], body_len: usize) -> usize {
    let prefix = b"HTTP/1.0 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: ";
    let suffix = b"\r\n\r\n";
    let mut pos = 0;
    buf[pos..pos + prefix.len()].copy_from_slice(prefix);
    pos += prefix.len();
    let mut num_buf = [0u8; 10];
    let num = fmt_usize(body_len, &mut num_buf);
    buf[pos..pos + num.len()].copy_from_slice(num);
    pos += num.len();
    buf[pos..pos + suffix.len()].copy_from_slice(suffix);
    pos += suffix.len();
    pos
}

fn fmt_plog_resp<'a>(buf: &'a mut [u8; 32], body_len: usize) -> &'a str {
    // Build "  200 OK len=NNN" into buf.
    let prefix = b"  200 OK len=";
    buf[..prefix.len()].copy_from_slice(prefix);
    let mut num = [0u8; 10];
    let num_s = fmt_usize(body_len, &mut num);
    let total = prefix.len() + num_s.len();
    buf[prefix.len()..total].copy_from_slice(num_s);
    core::str::from_utf8(&buf[..total]).unwrap_or("  200 OK")
}

fn fmt_usize(n: usize, buf: &mut [u8; 10]) -> &[u8] {
    if n == 0 { buf[0] = b'0'; return &buf[..1]; }
    let mut pos = 10;
    let mut v = n;
    while v > 0 { pos -= 1; buf[pos] = b'0' + (v % 10) as u8; v /= 10; }
    &buf[pos..]
}
