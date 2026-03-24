//! BLE GATT provisioning transport.
//!
//! Runs concurrently with `wifi_ap::run()` during provisioning mode.  The ESP BLE
//! Provisioning app can connect over BLE instead of (or in parallel with) SoftAP; whichever
//! transport delivers credentials first wins.
//!
//! Characteristic protocol (matches ESP-IDF `protocomm_ble` with `ble_notify = 1`):
//!   - Phone enables notifications on each endpoint, writes a request, then receives the
//!     response via ATT notify (same idea as HID input reports in TrouBLE).

use bt_hci::controller::ExternalController;
use heapless::Vec as HVec;
use embassy_futures::select::{select, Either};
use embassy_time::{Duration, Instant, Timer};
use rand_core::RngCore;
use trouble_host::advertise::{
    AdStructure, Advertisement, AdvertisementParameters, BR_EDR_NOT_SUPPORTED,
    LE_GENERAL_DISCOVERABLE,
};
use trouble_host::att::AttErrorCode;
use trouble_host::gatt::{GattConnectionEvent, GattEvent};
use trouble_host::prelude::*;
use super::{gatt as prov_gatt, protocomm, sec1, BtHci08Adapter,
            PROV_DEFAULT_PIN, PROV_SERVICE_UUID_128, SESSION_RESPONSE_SEC0};

const ACL_SLOTS: usize = 6;
const CONNS: usize = 2;
const CHANNELS: usize = 4;

/// Hex prefix for serial correlation with the ESP app (no alloc).
fn ix_hex(data: &[u8]) -> heapless::String<256> {
    const MAX: usize = 48;
    use core::fmt::Write;
    let mut s = heapless::String::new();
    let n = data.len().min(MAX);
    for b in &data[..n] {
        let _ = write!(&mut s, "{:02x}", b);
    }
    if data.len() > MAX {
        let _ = write!(&mut s, "+{}B", data.len() - MAX);
    }
    s
}

fn ix_handle_name(h: u16, session_h: u16, config_h: u16, scan_h: u16, ver_h: u16) -> &'static str {
    if h == session_h {
        "session"
    } else if h == config_h {
        "config"
    } else if h == scan_h {
        "scan"
    } else if h == ver_h {
        "proto-ver"
    } else {
        "other(cccd?)"
    }
}

fn ix_log_notify(tag: &str, payload: &[u8], res: &Result<(), trouble_host::Error>) {
    match res {
        Ok(()) => log::info!(
            "[ble_prov] ix: NOTIFY ok {} len={} {}",
            tag,
            payload.len(),
            ix_hex(payload)
        ),
        Err(e) => log::warn!(
            "[ble_prov] ix: NOTIFY FAIL {} len={} {:?} {}",
            tag,
            payload.len(),
            e,
            ix_hex(payload)
        ),
    }
}

/// Run the BLE GATT provisioning server.
///
/// Returns `Some((ssid, pass))` when the phone completes the protocol, or `None`
/// if the future is dropped (the other transport won or provisioning was cancelled).
/// Does **not** reset the chip — that is the **application**'s responsibility.
pub async fn run<R>(
    adapter: BtHci08Adapter<'static>,
    rng: &mut R,
) -> Option<(heapless::String<32>, heapless::String<64>)>
where
    R: RngCore + rand_core::CryptoRng,
{
    let controller = ExternalController::<_, ACL_SLOTS>::new(adapter);
    let mut resources = HostResources::<DefaultPacketPool, CONNS, CHANNELS>::new();

    // Use a random static address so the provisioning app sees a fresh device.
    let mut addr_bytes = [0u8; 6];
    rng.fill_bytes(&mut addr_bytes);
    addr_bytes[5] = (addr_bytes[5] & 0x3F) | 0xC0; // static-random: MSBs = 11

    let stack = trouble_host::new(controller, &mut resources)
        .set_random_address(trouble_host::Address::random(addr_bytes))
        .set_random_generator_seed(rng);
    let host = stack.build();
    let mut peripheral = host.peripheral;
    let mut runner = host.runner;

    // Build the provisioning GATT attribute table.
    let mut session_buf  = [0u8; 256];
    let mut config_buf   = [0u8; 256];
    let mut ctrl_buf     = [0u8; 32];
    let mut scan_buf     = [0u8; 512];
    let mut ver_buf      = [0u8; 128];
    let (server, session_char, config_char, scan_char, ver_char) = prov_gatt::build_prov_gatt_server(
        &mut session_buf, &mut config_buf, &mut ctrl_buf, &mut scan_buf, &mut ver_buf,
    );
    let session_h = session_char.handle;
    let config_h = config_char.handle;
    let scan_h = scan_char.handle;
    let ver_h = ver_char.handle;

    // Primary advertisement: Flags + 128-bit provisioning service UUID (21 bytes, fits in 31).
    // Name goes in the scan response to avoid overflowing the 31-byte adv limit.
    let name_bytes = b"PROV_DualKey";
    let mut adv_data = [0u8; 31];
    let adv_len = match AdStructure::encode_slice(
        &[
            AdStructure::Flags(LE_GENERAL_DISCOVERABLE | BR_EDR_NOT_SUPPORTED),
            AdStructure::Unknown {
                ty: 0x07, // Complete List of 128-bit Service UUIDs
                data: &PROV_SERVICE_UUID_128,
            },
        ],
        &mut adv_data,
    ) {
        Ok(n) => n,
        Err(e) => {
            log::error!("[ble_prov] adv encode failed: {:?}", e);
            return None;
        }
    };

    let mut scan_data = [0u8; 31];
    let scan_len = match AdStructure::encode_slice(
        &[AdStructure::CompleteLocalName(name_bytes)],
        &mut scan_data,
    ) {
        Ok(n) => n,
        Err(e) => {
            log::error!("[ble_prov] scan response encode failed: {:?}", e);
            return None;
        }
    };

    log::info!("[ble_prov] advertising as 'PROV_DualKey' with provisioning service UUID");
    log::info!("[ble_prov] QR: {{\"ver\":\"v1\",\"name\":\"PROV_DualKey\",\"pop\":\"{}\",\"transport\":\"ble\"}}", PROV_DEFAULT_PIN);

    let runner_loop = async {
        loop {
            let _ = runner.run().await;
        }
        #[allow(unreachable_code)]
        None::<(heapless::String<32>, heapless::String<64>)>
    };

    let prov_loop = async {
        const PROTO_VER_JSON: &[u8] = b"{\"prov\":{\"ver\":\"v1.1\",\"sec_ver\":1,\"sec_patch_ver\":0,\"cap\":[\"wifi_scan\"]}}";

        loop {
            let adv_params = AdvertisementParameters::default();
            let adv_fut = peripheral.advertise(
                &adv_params,
                Advertisement::ConnectableScannableUndirected {
                    adv_data: &adv_data[..adv_len],
                    scan_data: &scan_data[..scan_len],
                },
            );
            let advertiser = match select(adv_fut, crate::ble_hid::PROV_STOP.wait()).await {
                Either::First(Ok(a)) => a,
                Either::First(Err(e)) => {
                    log::warn!("[ble_prov] advertise failed: {:?}", e);
                    Timer::after(Duration::from_secs(1)).await;
                    continue;
                }
                Either::Second(_) => return None,
            };

            let conn = match select(advertiser.accept(), crate::ble_hid::PROV_STOP.wait()).await {
                Either::First(Ok(c)) => c,
                Either::First(Err(e)) => {
                    log::warn!("[ble_prov] accept failed: {:?}", e);
                    continue;
                }
                Either::Second(_) => return None,
            };
            log::info!("[ble_prov] phone connected");

            let gatt = match conn.with_attribute_server(&server) {
                Ok(g) => g,
                Err(e) => {
                    log::warn!("[ble_prov] GATT attach failed: {:?}", e);
                    continue;
                }
            };

            // Per-connection sec1/provisioning state.
            let mut sec1_state = sec1::Sec1State::new();
            let mut post_cipher: Option<sec1::PostHandshakeCipher> = None;
            let mut pending_ssid: heapless::String<32> = heapless::String::new();
            let mut pending_pass: heapless::String<64> = heapless::String::new();
            let mut config_applied = false;

            // Restore proto-ver JSON and notify (app may be subscribed from a prior session).
            {
                let mut v = HVec::<u8, 128>::new();
                let _ = v.extend_from_slice(PROTO_VER_JSON);
                let r = ver_char.notify(&gatt, &v).await;
                ix_log_notify("proto-ver@connect", v.as_slice(), &r);
            }

            'conn: loop {
                match gatt.next().await {
                    GattConnectionEvent::Disconnected { reason } => {
                        log::info!("[ble_prov] disconnected 0x{:02x} — re-advertising", reason.into_inner());
                        break 'conn;
                    }
                    GattConnectionEvent::Gatt { event } => match event {
                        GattEvent::Read(ev) => {
                            let h = ev.handle();
                            log::info!(
                                "[ble_prov] ix: READ h={} ({})",
                                h,
                                ix_handle_name(h, session_h, config_h, scan_h, ver_h)
                            );
                            let _ = ev.accept();
                        }
                        GattEvent::Write(ev) => {
                            let handle = ev.handle();
                            // Copy request bytes before consuming ev.
                            let mut req = [0u8; 256];
                            let req_len = {
                                let d = ev.data();
                                let n = d.len().min(req.len());
                                req[..n].copy_from_slice(&d[..n]);
                                n
                            };
                            log::info!(
                                "[ble_prov] ix: WRITE h={} ({}) len={} wire={}",
                                handle,
                                ix_handle_name(handle, session_h, config_h, scan_h, ver_h),
                                req_len,
                                ix_hex(&req[..req_len])
                            );
                            let _ = ev.accept();

                            if handle == session_h {
                                let mut resp_buf = [0u8; 256];
                                match sec1::handle_session(
                                    &req[..req_len], &mut sec1_state, rng,
                                    PROV_DEFAULT_PIN.as_bytes(), &mut resp_buf,
                                ) {
                                    sec1::SessionResponse::Sec1(resp) => {
                                        if let Some(c) = sec1_state.post_handshake_cipher() {
                                            post_cipher = Some(c);
                                            log::info!("[ble_prov] sec1 handshake complete");
                                        }
                                        let mut v = HVec::<u8, 256>::new();
                                        let _ = v.extend_from_slice(resp);
                                        let r = session_char.notify(&gatt, &v).await;
                                        ix_log_notify("session/sec1", v.as_slice(), &r);
                                    }
                                    sec1::SessionResponse::Sec0 => {
                                        let mut v = HVec::<u8, 256>::new();
                                        let _ = v.extend_from_slice(&SESSION_RESPONSE_SEC0);
                                        let r = session_char.notify(&gatt, &v).await;
                                        ix_log_notify("session/sec0", v.as_slice(), &r);
                                    }
                                }
                            } else if handle == config_h {
                                let mut plain = [0u8; 256];
                                let n = req_len.min(plain.len());
                                plain[..n].copy_from_slice(&req[..n]);
                                if let Some(ref mut c) = post_cipher { c.apply(&mut plain[..n]); }

                                let mut resp_buf = [0u8; 64];
                                let (result, mut resp_len) = protocomm::handle_prov_config_write(
                                    &plain[..n], &mut pending_ssid, &mut pending_pass, &mut resp_buf,
                                );

                                use protocomm::ProvConfigResult;
                                let done = match result {
                                    ProvConfigResult::ApplyConfig => {
                                        log::info!("[ble_prov] ApplyConfig: ssid='{}'", pending_ssid.as_str());
                                        config_applied = true;
                                        false
                                    }
                                    ProvConfigResult::GetStatus if config_applied => {
                                        log::info!("[ble_prov] GetStatus → responding Connected");
                                        resp_len = protocomm::encode_resp_get_status(&mut resp_buf, true);
                                        true
                                    }
                                    _ => false,
                                };

                                if let Some(ref mut c) = post_cipher { c.apply(&mut resp_buf[..resp_len]); }
                                let mut v = HVec::<u8, 256>::new();
                                let _ = v.extend_from_slice(&resp_buf[..resp_len]);
                                let r = config_char.notify(&gatt, &v).await;
                                ix_log_notify(
                                    if done { "config/get_status(done)" } else { "config" },
                                    v.as_slice(),
                                    &r,
                                );

                                if done {
                                    // Trace shows WRITE → NOTIFY → READ for every earlier config step; after
                                    // GetStatus we used to `return` immediately, so `select()` dropped the
                                    // runner before the phone's READ was served — the app then errors.
                                    log::info!(
                                        "[ble_prov] GetStatus notified — waiting for config READ (max 3s)…"
                                    );
                                    let deadline = Instant::now() + Duration::from_secs(3);
                                    'wait_read: loop {
                                        let now = Instant::now();
                                        if now >= deadline {
                                            log::warn!(
                                                "[ble_prov] post-GetStatus READ timeout — returning creds anyway"
                                            );
                                            break 'wait_read;
                                        }
                                        let slice = deadline
                                            .saturating_duration_since(now)
                                            .min(Duration::from_millis(500));
                                        match select(gatt.next(), Timer::after(slice)).await {
                                            Either::Second(_) => continue 'wait_read,
                                            Either::First(evt) => match evt {
                                                GattConnectionEvent::Disconnected { reason } => {
                                                    log::info!(
                                                        "[ble_prov] ix: disconnect after GetStatus 0x{:02x}",
                                                        reason.into_inner()
                                                    );
                                                    return Some((
                                                        pending_ssid.clone(),
                                                        pending_pass.clone(),
                                                    ));
                                                }
                                                GattConnectionEvent::Gatt { event } => match event {
                                                    GattEvent::Read(ev) => {
                                                        let h = ev.handle();
                                                        log::info!(
                                                            "[ble_prov] ix: READ h={} ({})",
                                                            h,
                                                            ix_handle_name(
                                                                h, session_h, config_h, scan_h,
                                                                ver_h,
                                                            )
                                                        );
                                                        let _ = ev.accept();
                                                        if h == config_h {
                                                            log::info!(
                                                                "[ble_prov] post-GetStatus READ on config — now waiting for phone to disconnect (max 10s)…"
                                                            );
                                                            // Phone has the final response.
                                                            // Keep the BLE link alive until the phone
                                                            // disconnects gracefully — returning early
                                                            // would drop the runner and the app shows error.
                                                            let dc_deadline = Instant::now() + Duration::from_secs(10);
                                                            loop {
                                                                let now = Instant::now();
                                                                if now >= dc_deadline {
                                                                    log::warn!("[ble_prov] phone did not disconnect in time — returning creds");
                                                                    break;
                                                                }
                                                                let t = dc_deadline.saturating_duration_since(now);
                                                                match select(gatt.next(), Timer::after(t)).await {
                                                                    Either::Second(_) => break,
                                                                    Either::First(GattConnectionEvent::Disconnected { reason }) => {
                                                                        log::info!(
                                                                            "[ble_prov] phone disconnected after GetStatus 0x{:02x} — success",
                                                                            reason.into_inner()
                                                                        );
                                                                        break;
                                                                    }
                                                                    Either::First(GattConnectionEvent::Gatt { event }) => {
                                                                        match event {
                                                                            GattEvent::Read(ev) => { let _ = ev.accept(); }
                                                                            GattEvent::Write(ev) => { let _ = ev.accept(); }
                                                                            GattEvent::Other(ev) => { let _ = ev.accept(); }
                                                                            GattEvent::NotAllowed(ev) => { let _ = ev.accept(); }
                                                                        }
                                                                    }
                                                                    Either::First(_) => {}
                                                                }
                                                            }
                                                            return Some((
                                                                pending_ssid.clone(),
                                                                pending_pass.clone(),
                                                            ));
                                                        }
                                                    }
                                                    GattEvent::Other(ev) => {
                                                        let _ = ev.accept();
                                                    }
                                                    GattEvent::NotAllowed(ev) => {
                                                        let _ = ev.accept();
                                                    }
                                                    GattEvent::Write(ev) => {
                                                        log::warn!(
                                                            "[ble_prov] WRITE during post-GetStatus wait h={}",
                                                            ev.handle()
                                                        );
                                                        let _ = ev.reject(AttErrorCode::REQUEST_NOT_SUPPORTED);
                                                        continue 'wait_read;
                                                    }
                                                },
                                                GattConnectionEvent::RequestConnectionParams(req) => {
                                                    if let Err(e) = req.accept(None, &stack).await {
                                                        log::warn!("[ble_prov] conn params: {:?}", e);
                                                    }
                                                }
                                                GattConnectionEvent::PassKeyConfirm(_) => {
                                                    if let Err(e) = gatt.pass_key_confirm() {
                                                        log::warn!("[ble_prov] passkey confirm: {:?}", e);
                                                    }
                                                }
                                                _ => {}
                                            },
                                        }
                                    }
                                    return Some((pending_ssid.clone(), pending_pass.clone()));
                                }
                            } else if handle == scan_h {
                                let mut plain = [0u8; 64];
                                let n = req_len.min(plain.len());
                                plain[..n].copy_from_slice(&req[..n]);
                                if let Some(ref mut c) = post_cipher { c.apply(&mut plain[..n]); }

                                let (aps, ap_count) = crate::esp_prov::cached_scan_results();
                                let mut scan_resp = [0u8; 512];
                                let (_r, sr_len) = protocomm::handle_prov_scan_write(
                                    &plain[..n], &mut scan_resp, aps, ap_count,
                                );
                                if let Some(ref mut c) = post_cipher { c.apply(&mut scan_resp[..sr_len]); }
                                let mut v = HVec::<u8, 512>::new();
                                let _ = v.extend_from_slice(&scan_resp[..sr_len]);
                                let r = scan_char.notify(&gatt, &v).await;
                                ix_log_notify("scan", v.as_slice(), &r);
                            } else if handle == ver_h {
                                let mut v = HVec::<u8, 128>::new();
                                let _ = v.extend_from_slice(PROTO_VER_JSON);
                                let r = ver_char.notify(&gatt, &v).await;
                                ix_log_notify("proto-ver", v.as_slice(), &r);
                            }
                        }
                        GattEvent::Other(ev) => {
                            log::info!("[ble_prov] ix: Gatt::Other — accepting");
                            let _ = ev.accept();
                        }
                        GattEvent::NotAllowed(ev) => {
                            log::warn!("[ble_prov] ix: Gatt::NotAllowed — accepting");
                            let _ = ev.accept();
                        }
                    },
                    GattConnectionEvent::RequestConnectionParams(req) => {
                        if let Err(e) = req.accept(None, &stack).await {
                            log::warn!("[ble_prov] conn params: {:?}", e);
                        }
                    }
                    GattConnectionEvent::PassKeyConfirm(_) => {
                        if let Err(e) = gatt.pass_key_confirm() {
                            log::warn!("[ble_prov] passkey confirm: {:?}", e);
                        }
                    }
                    _ => {}
                }
            }

            Timer::after(Duration::from_millis(100)).await;
        }
    };

    match select(runner_loop, prov_loop).await {
        Either::First(_) => None,
        Either::Second(r) => r,
    }
}
