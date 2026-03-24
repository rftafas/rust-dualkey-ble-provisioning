//! BLE HID keyboard runtime: advertises HOGP (0x1812) and handles both fresh pairing and bonded
//! reconnections. When no bond exists the host pairs fresh directly as a keyboard; no Battery-service
//! detour is required.
//!
//! While waiting for the paired host, advertising uses **slower intervals** and **quiet logs**; after a
//! disconnect there is a short **backoff** before advertising again so flapping links do not spam the air or UART.

use bt_hci::controller::ExternalController;
use embassy_futures::select::{select, select3, select4, Either, Either3, Either4};
use embassy_futures::yield_now;
use embassy_time::{Duration, Instant, Timer};
use rand_core::RngCore;
use trouble_host::advertise::{AdStructure, Advertisement, AdvertisementParameters};
use trouble_host::attribute::{
    AttPermissions, AttributeTable, CharacteristicProp, PermissionLevel, Service,
};
use trouble_host::gatt::{GattConnectionEvent, GattEvent};
use trouble_host::prelude::*;
use trouble_host::types::uuid::Uuid;

use trouble_host::BondInformation;

use crate::ble_hid;

/// Advertised name in both pairing and HID modes.
pub const BT_PAIR_DEVICE_NAME: &str = "DualKey";
use crate::esp_prov::BtHci08Adapter;

const ACL_SLOTS: usize = 6;
const CONNS: usize = 2;
const CHANNELS: usize = 4;
const ATT_MAX: usize = 40;
const CCCD_MAX: usize = 6;
const CONN_MAX: usize = 2;

/// Advertising while waiting for the bonded host: slower than default to ease Wi‑Fi coexistence
/// and avoid an “aggressive” feel when no central is nearby.
const HID_ADV_INTERVAL_MIN: Duration = Duration::from_millis(800);
const HID_ADV_INTERVAL_MAX: Duration = Duration::from_millis(1000);

/// Pause after a link drops before advertising again.
/// Keep this short so Windows can reconnect quickly after its HID inactivity disconnect.
const HID_RECONNECT_BACKOFF: Duration = Duration::from_millis(100);

/// If `advertise` / `accept` fails, back off before retry (keeps the runner alive).
const HID_ADV_ERROR_BACKOFF: Duration = Duration::from_secs(2);

/// If a central connects but SMP pairing never completes within this window, disconnect.
/// Applies only when no saved bond was loaded at boot (i.e. the host must pair fresh).
const HID_PAIRING_TIMEOUT: Duration = Duration::from_secs(30);

/// Fast advertising after a disconnect so the bonded host reconnects within ~1 second.
const HID_FAST_ADV_MIN: Duration = Duration::from_millis(20);
const HID_FAST_ADV_MAX: Duration = Duration::from_millis(30);
/// How long to stay in fast-adv mode before falling back to slow power-saving intervals.
const HID_FAST_ADV_WINDOW: Duration = Duration::from_secs(10);

fn hid_adv_params(fast: bool) -> AdvertisementParameters {
    let mut p = AdvertisementParameters::default();
    if fast {
        p.interval_min = HID_FAST_ADV_MIN;
        p.interval_max = HID_FAST_ADV_MAX;
    } else {
        p.interval_min = HID_ADV_INTERVAL_MIN;
        p.interval_max = HID_ADV_INTERVAL_MAX;
    }
    p
}

/// Boot keyboard report map (8-byte input: modifiers + reserved + 6 key slots).
const REPORT_MAP: &[u8] = &[
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25,
    0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x06,
    0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0,
];

/// USB HID key usage: "0" (button 0) / "1" (button 1) on US keyboard layout.
#[inline]
fn usage_for_button(button_id: u8) -> u8 {
    match button_id {
        0 => 0x27, // Keyboard 0 and )
        1 => 0x1E, // Keyboard 1 and !
        _ => 0x00,
    }
}

fn build_hid_server<'a>(
    report_store: &'a mut [u8; 8],
    proto_mode: &'a mut [u8; 1],
    hid_cp: &'a mut [u8; 1],
) -> (
    AttributeServer<'a, embassy_sync::blocking_mutex::raw::NoopRawMutex, DefaultPacketPool, ATT_MAX, CCCD_MAX, CONN_MAX>,
    Characteristic<[u8; 8]>,
) {
    let mut table: AttributeTable<'a, embassy_sync::blocking_mutex::raw::NoopRawMutex, ATT_MAX> =
        AttributeTable::new();

    // Battery Service (0x180F) — must be present every session because Android caches the
    // service list from the initial bond (done via ble_bt_pair which only had Battery).
    // Without it, Android may not complete GATT setup and ignore HID reports.
    let mut bat = table.add_service(Service {
        uuid: Uuid::Uuid16(0x180Fu16.to_le_bytes()),
    });
    let _ = bat
        .add_characteristic_small(
            Uuid::Uuid16(0x2A19u16.to_le_bytes()),
            [CharacteristicProp::Read],
            [100u8], // 100 %
        )
        .build();
    let _ = bat.build();

    // HID Service (0x1812)
    let mut hid = table.add_service(Service {
        uuid: Uuid::Uuid16(0x1812u16.to_le_bytes()),
    });

    // HID Information: bcdHID 1.11, country 0, flags remote-wake + normally-connectable
    let _ = hid
        .add_characteristic_small(
            Uuid::Uuid16(0x2A4Au16.to_le_bytes()),
            [CharacteristicProp::Read],
            [0x11u8, 0x01, 0x00, 0x03],
        )
        .build();

    // Report Map
    let _ = hid
        .add_characteristic_ro(Uuid::Uuid16(0x2A4Bu16.to_le_bytes()), REPORT_MAP)
        .build();

    // Protocol Mode (1 = Report, the default; host may write 0 for Boot)
    let _ = hid
        .add_characteristic(
            Uuid::Uuid16(0x2A4Eu16.to_le_bytes()),
            [
                CharacteristicProp::Read,
                CharacteristicProp::WriteWithoutResponse,
            ],
            [1u8],
            &mut proto_mode[..],
        )
        .build();

    // Input Report + Report Reference descriptor (Report ID 0, type Input)
    let mut report_ch = hid.add_characteristic(
        Uuid::Uuid16(0x2A4Du16.to_le_bytes()),
        [CharacteristicProp::Read, CharacteristicProp::Notify],
        [0u8; 8],
        &mut report_store[..],
    );
    let _ = report_ch.add_descriptor_small(
        Uuid::Uuid16(0x2908u16.to_le_bytes()),
        AttPermissions {
            read: PermissionLevel::Allowed,
            write: PermissionLevel::NotAllowed,
        },
        [0u8, 1u8], // Report ID 0 (none), type = Input
    );
    let input_report = report_ch.build();

    // HID Control Point (0x2A4C) — host writes 0x00 (Suspend) or 0x01 (Exit Suspend)
    let _ = hid
        .add_characteristic(
            Uuid::Uuid16(0x2A4Cu16.to_le_bytes()), // was wrongly 0x2A24 (Model Number String)
            [CharacteristicProp::WriteWithoutResponse],
            [0u8],
            &mut hid_cp[..],
        )
        .build();

    let _ = hid.build();
    (AttributeServer::new(table), input_report)
}

/// Drives the TrouBLE runner and HID sessions until the task is dropped or a
/// restart is requested.
///
/// Returns `Ok(Some(new_addr))` when the user fires `REPAIRE_SIGNAL` — the caller
/// should drop this stack, create a fresh adapter, and call again with no bond.
/// Returns `Ok(None)` on clean exit (provisioning suspend), `Err` on fatal errors.
pub async fn ble_hid_host_loop<'a, R>(
    adapter: BtHci08Adapter<'a>,
    rng: &mut R,
    boot_bond: Option<BondInformation>,
    local_addr: [u8; 6],
) -> Result<Option<[u8; 6]>, trouble_host::BleHostError<crate::esp_prov::BtHci08AdapterError>>
where
    R: RngCore + rand_core::CryptoRng,
{
    let controller = ExternalController::<_, ACL_SLOTS>::new(adapter);
    let mut resources = HostResources::<DefaultPacketPool, CONNS, CHANNELS>::new();
    let stack = trouble_host::new(controller, &mut resources)
        .set_random_address(trouble_host::Address::random(local_addr))
        .set_random_generator_seed(rng);
    let host = stack.build();

    let had_boot_bond = boot_bond.is_some();
    if let Some(info) = boot_bond {
        match stack.add_bond_information(info) {
            Ok(()) => log::info!("[ble_hid] restored bond from NVS — host can reconnect without re-pairing"),
            Err(e) => log::warn!("[ble_hid] bond restore failed: {:?}", e),
        }
    } else {
        log::info!("[ble_hid] no saved bond — host must pair fresh ({}s timeout per connection attempt)", HID_PAIRING_TIMEOUT.as_secs());
    }

    let mut report_buf = [0u8; 8];
    let mut proto_mode = [1u8];
    let mut hid_cp = [0u8];
    let (server, input_report) = build_hid_server(&mut report_buf, &mut proto_mode, &mut hid_cp);

    let mut peripheral = host.peripheral;
    let mut runner = host.runner;

    log::info!(
        "[ble_hid] stack ready: HID 0x1812, boot keyboard report map (8-byte), name '{}'",
        BT_PAIR_DEVICE_NAME
    );

    let name_bytes = BT_PAIR_DEVICE_NAME.as_bytes();
    let appearance = [0xC1u8, 0x03]; // 0x03C1 = Keyboard
    let mut advertiser_data = [0u8; 31];
    let adv_len = AdStructure::encode_slice(
        &[
            AdStructure::Flags(
                trouble_host::advertise::LE_GENERAL_DISCOVERABLE
                    | trouble_host::advertise::BR_EDR_NOT_SUPPORTED,
            ),
            AdStructure::Unknown {
                ty: 0x19,
                data: &appearance,
            },
            AdStructure::ServiceUuids16(&[[0x12, 0x18]]),
            AdStructure::CompleteLocalName(name_bytes),
        ],
        &mut advertiser_data[..],
    )
    .map_err(|_| trouble_host::Error::InvalidValue)?;

    let mut scan_response_data = [0u8; 31];
    let scan_len = AdStructure::encode_slice(
        &[
            AdStructure::ServiceUuids16(&[[0x12, 0x18]]),
            AdStructure::ShortenedLocalName(name_bytes),
        ],
        &mut scan_response_data[..],
    )
    .map_err(|_| trouble_host::Error::InvalidValue)?;

    let runner_loop = async {
        loop {
            let e = runner.run().await;
            log::warn!("[ble_hid] runner.run() returned: {:?}", e);
            if let Err(e) = e {
                return Err(e);
            }
        }
        #[allow(unreachable_code)]
        Ok::<Option<[u8; 6]>, _>(None)
    };

    let hid_loop = async {
        let mut round: u32 = 0;
        // After a disconnect, use fast advertising for HID_FAST_ADV_WINDOW so the host
        // reconnects within ~1 second (Windows HID suspend → wake flow).
        let mut fast_adv_until: Option<Instant> = None;

        loop {
            ble_hid::set_hid_link(false);

            // Check for a re-pair request between sessions (between advertising rounds).
            if ble_hid::REPAIRE_SIGNAL.signaled() {
                let new_addr = ble_hid::REPAIRE_SIGNAL.wait().await;
                log::info!("[ble_hid] re-pair signal received between sessions — restarting stack");
                return Ok(Some(new_addr));
            }

            // Provisioning is active — exit cleanly so the BLE radio is free for BLE prov.
            if ble_hid::is_provisioning_active() {
                log::info!("[ble_hid] provisioning active — HID shutting down to free BLE radio");
                return Ok(None);
            }

            round = round.wrapping_add(1);
            let fast = fast_adv_until.map(|t| Instant::now() < t).unwrap_or(false);
            let adv_params = hid_adv_params(fast);
            if round == 1 {
                log::info!(
                    "[ble_hid] advertising HID — paired host can connect (name '{}'); slow adv while waiting",
                    BT_PAIR_DEVICE_NAME
                );
            } else {
                log::info!("[ble_hid] re-advertising HID (round {}, fast={})", round, fast);
            }
            let adv_fut = peripheral.advertise(
                &adv_params,
                Advertisement::ConnectableScannableUndirected {
                    adv_data: &advertiser_data[..adv_len],
                    scan_data: &scan_response_data[..scan_len],
                },
            );
            let advertiser = match select3(adv_fut, ble_hid::PROV_STOP.wait(), ble_hid::REPAIRE_SIGNAL.wait()).await {
                Either3::First(Ok(a)) => a,
                Either3::First(Err(e)) => {
                    log::warn!("[ble_hid] advertise failed: {:?} — retry", e);
                    Timer::after(HID_ADV_ERROR_BACKOFF).await;
                    continue;
                }
                Either3::Second(_) => {
                    log::info!("[ble_hid] provisioning signal during advertise — shutting down");
                    return Ok(None);
                }
                Either3::Third(new_addr) => {
                    log::info!("[ble_hid] re-pair signal during advertise — restarting stack");
                    return Ok(Some(new_addr));
                }
            };

            let conn = match select3(advertiser.accept(), ble_hid::PROV_STOP.wait(), ble_hid::REPAIRE_SIGNAL.wait()).await {
                Either3::First(Ok(c)) => c,
                Either3::First(Err(e)) => {
                    log::warn!("[ble_hid] accept failed: {:?} — retry", e);
                    Timer::after(HID_ADV_ERROR_BACKOFF).await;
                    continue;
                }
                Either3::Second(_) => {
                    log::info!("[ble_hid] provisioning signal during accept — shutting down");
                    return Ok(None);
                }
                Either3::Third(new_addr) => {
                    log::info!("[ble_hid] re-pair signal during accept — restarting stack");
                    return Ok(Some(new_addr));
                }
            };
            let conn_at = Instant::now();
            log::info!("[ble_hid] central connected");
            let gatt = match conn.with_attribute_server(&server) {
                Ok(g) => g,
                Err(e) => {
                    log::warn!("[ble_hid] GATT attach failed: {:?} — retry", e);
                    Timer::after(HID_ADV_ERROR_BACKOFF).await;
                    continue;
                }
            };
            if let Err(e) = gatt.raw().set_bondable(true) {
                log::warn!("[ble_hid] set_bondable: {:?}", e);
            }

            // Windows uses bond-persistent CCCD: on reconnect it assumes the peripheral
            // still has the CCCD subscription from the previous session and does NOT
            // re-write it.  trouble-host resets the per-peer CCCD table to all-zeros on
            // every new connection, so notify() would silently return Ok(()) without
            // transmitting anything.  Pre-enable notifications here so the first ATT
            // notification after reconnect actually goes on the air.
            if had_boot_bond {
                if let Some(cccd_handle) = input_report.cccd_handle {
                    if let Some(current) = server.get_cccd_table(gatt.raw()) {
                        let mut entries = *current.inner();
                        for (h, cccd) in entries.iter_mut() {
                            if *h == cccd_handle {
                                cccd.set_notify(true);
                                break;
                            }
                        }
                        server.set_cccd_table(gatt.raw(), CccdTable::new(entries));
                        log::info!("[ble_hid] CCCD pre-enabled for bonded reconnect (handle {})", cccd_handle);
                    } else {
                        log::warn!("[ble_hid] no CCCD table for peer — notifications may not reach Windows");
                    }
                }

            }

            ble_hid::set_hid_link(true);
            log::info!("[ble_hid] link UP — had_boot_bond={} pairing_done={}",
                had_boot_bond, had_boot_bond);

            // Pairing is "done" immediately when a bond was loaded at boot (host resumes encrypted
            // session without a new SMP exchange). When no bond exists the host must pair fresh;
            // if that does not complete within HID_PAIRING_TIMEOUT we disconnect and re-advertise.
            let mut pairing_done = had_boot_bond;
            let connected_at = Instant::now();

            loop {
                yield_now().await;

                // Resolve to () after the pairing deadline, or never if already paired.
                let pairing_watchdog = async {
                    if pairing_done {
                        core::future::pending::<()>().await
                    } else {
                        let elapsed = connected_at.elapsed();
                        let remaining = HID_PAIRING_TIMEOUT.checked_sub(elapsed)
                            .unwrap_or(Duration::from_millis(1));
                        Timer::after(remaining).await
                    }
                };

                let inner = select4(gatt.next(), ble_hid::HID_KEY_CHANNEL.receive(), pairing_watchdog, ble_hid::PROV_STOP.wait());
                match select(inner, ble_hid::REPAIRE_SIGNAL.wait()).await {
                    Either::Second(new_addr) => {
                        ble_hid::set_hid_link(false);
                        log::info!("[ble_hid] re-pair signal received while connected — dropping connection and restarting stack");
                        return Ok(Some(new_addr));
                    }
                    Either::First(Either4::First(ev)) => match ev {
                        GattConnectionEvent::Disconnected { reason } => {
                            ble_hid::set_hid_link(false);
                            let queued = ble_hid::HID_KEY_CHANNEL.len();
                            log::info!("[ble_hid] disconnected after {}ms — reason 0x{:02x} — {} keys queued",
                                conn_at.elapsed().as_millis(), reason.into_inner(), queued);
                            // Use fast advertising so the host reconnects quickly.
                            fast_adv_until = Some(Instant::now() + HID_FAST_ADV_WINDOW);
                            break;
                        }
                        GattConnectionEvent::PhyUpdated { .. } => {}
                        GattConnectionEvent::ConnectionParamsUpdated { .. } => {}
                        GattConnectionEvent::DataLengthUpdated { .. } => {}
                        GattConnectionEvent::RequestConnectionParams(req) => {
                            if let Err(e) = req.accept(None, &stack).await {
                                log::warn!("[ble_hid] conn params accept: {:?}", e);
                            }
                        }
                        GattConnectionEvent::Gatt { event } => match event {
                            GattEvent::Read(ev) => { let _ = ev.accept(); }
                            GattEvent::Write(ev) => {
                                log::info!("[ble_hid] GATT write handle={}", ev.handle());
                                let _ = ev.accept();
                            }
                            GattEvent::Other(ev) => { let _ = ev.accept(); }
                            GattEvent::NotAllowed(ev) => {
                                log::warn!("[ble_hid] GATT not-allowed handle={}", ev.handle());
                                let _ = ev.accept();
                            }
                        },
                        GattConnectionEvent::PassKeyDisplay(k) => {
                            log::info!("[ble_hid] SMP passkey display {:?}", k);
                        }
                        GattConnectionEvent::PassKeyConfirm(_k) => {
                            log::info!("[ble_hid] SMP passkey confirm");
                            if let Err(e) = gatt.pass_key_confirm() {
                                log::warn!("[ble_hid] pass_key_confirm: {:?}", e);
                            }
                        }
                        GattConnectionEvent::PassKeyInput => {
                            log::warn!("[ble_hid] SMP passkey input required on host");
                        }
                        GattConnectionEvent::PairingComplete { bond, .. } => {
                            if let Some(info) = bond {
                                log::info!("[ble_hid] bonded — saving to NVS");
                                ble_hid::signal_bond_info(info);
                                pairing_done = true;
                            }
                        }
                        GattConnectionEvent::PairingFailed(err) => {
                            log::warn!("[ble_hid] SMP PairingFailed: {:?}", err);
                        }
                    },
                    Either::First(Either4::Second(button_id)) => {
                        let u = usage_for_button(button_id);
                        if u == 0 { continue; }
                        let down = [0u8, 0u8, u, 0, 0, 0, 0, 0];
                        match input_report.notify(&gatt, &down).await {
                            Ok(()) => {
                                Timer::after(Duration::from_millis(35)).await;
                                let up = [0u8; 8];
                                if let Err(e) = input_report.notify(&gatt, &up).await {
                                    log::warn!("[ble_hid] key up failed: {:?}", e);
                                }
                            }
                            Err(e) => {
                                log::warn!("[ble_hid] key {} send failed: {:?}", button_id, e);
                            }
                        }
                    }
                    Either::First(Either4::Third(())) => {
                        log::warn!(
                            "[ble_hid] pairing timeout ({} s) — disconnecting and re-advertising",
                            HID_PAIRING_TIMEOUT.as_secs()
                        );
                        break;
                    }
                    Either::First(Either4::Fourth(())) => {
                        ble_hid::set_hid_link(false);
                        log::info!("[ble_hid] provisioning started — dropping BLE connection");
                        break;
                    }
                }
            }
            Timer::after(HID_RECONNECT_BACKOFF).await;
        }
    };

    match select(runner_loop, hid_loop).await {
        Either::First(r) | Either::Second(r) => r,
    }
    
}
