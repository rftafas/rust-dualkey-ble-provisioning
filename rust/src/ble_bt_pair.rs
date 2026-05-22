//! BLE pairing mode: minimal Battery service peripheral so a host can connect and run SMP bonding.
//!
//! After a bond is created, [`crate::ble_hid::signal_bt_pairing_bonded`] runs; the app persists NVS
//! on the main thread.

use core::sync::atomic::{AtomicBool, Ordering};

use bt_hci::controller::ExternalController;
use embassy_futures::select::{select, Either};
use embassy_futures::yield_now;
use embassy_time::{Duration, Timer};
use rand_core::RngCore;
use trouble_host::advertise::{AdStructure, Advertisement, AdvertisementParameters};
use trouble_host::attribute::{AttributeTable, CharacteristicProp, Service};
use trouble_host::gatt::{GattConnectionEvent, GattEvent};
use trouble_host::prelude::*;
use trouble_host::types::uuid::Uuid;

use crate::ble_hid;
use crate::esp_prov::BtHci08Adapter;

/// Advertised name during BT pairing (system Bluetooth UI).
pub const BT_PAIR_DEVICE_NAME: &str = "M5-DualKey";

static BT_PAIR_SESSION_SUCCESS: AtomicBool = AtomicBool::new(false);

/// Cleared read: true once after SMP bond completes in the pairing task.
pub fn take_bt_pair_session_success() -> bool {
    BT_PAIR_SESSION_SUCCESS.swap(false, Ordering::AcqRel)
}

const ACL_SLOTS: usize = 20;
const CONNS: usize = 2;
const CHANNELS: usize = 4;
const ATT_MAX: usize = 12;
const CCCD_MAX: usize = 4;
const CONN_MAX: usize = 2;

fn build_battery_server<'a>(
    level_buf: &'a mut [u8; 1],
) -> AttributeServer<'a, embassy_sync::blocking_mutex::raw::NoopRawMutex, DefaultPacketPool, ATT_MAX, CCCD_MAX, CONN_MAX>
{
    let mut table: AttributeTable<'a, embassy_sync::blocking_mutex::raw::NoopRawMutex, ATT_MAX> =
        AttributeTable::new();
    let mut svc = table.add_service(Service {
        uuid: Uuid::Uuid16(0x180fu16.to_le_bytes()),
    });
    let ch = svc.add_characteristic(
        Uuid::Uuid16(0x2A19u16.to_le_bytes()),
        [CharacteristicProp::Read],
        [100u8],
        &mut level_buf[..],
    );
    let _ = ch.build();
    let _ = svc.build();
    AttributeServer::new(table)
}

/// Runs until bonding succeeds (bond information present) or the outer task is dropped.
pub async fn ble_bt_pairing_loop<'a, R>(
    adapter: BtHci08Adapter<'a>,
    rng: &mut R,
) -> Result<(), trouble_host::BleHostError<crate::esp_prov::BtHci08AdapterError>>
where
    R: RngCore + rand_core::CryptoRng,
{
    let controller = ExternalController::<_, ACL_SLOTS>::new(adapter);
    let mut resources = HostResources::<DefaultPacketPool, CONNS, CHANNELS>::new();
    let stack = trouble_host::new(controller, &mut resources).set_random_generator_seed(rng);
    let host = stack.build();

    let mut bat_buf = [100u8];
    let server = build_battery_server(&mut bat_buf);

    let mut peripheral = host.peripheral;
    let mut runner = host.runner;

    log::info!(
        "[bt_pair] stack ready: Battery service 0x180F, Level char 0x2A19 (read-only)"
    );

    let name_bytes = BT_PAIR_DEVICE_NAME.as_bytes();
    let mut advertiser_data = [0u8; 31];
    let adv_len = AdStructure::encode_slice(
        &[
            AdStructure::Flags(
                trouble_host::advertise::LE_GENERAL_DISCOVERABLE
                    | trouble_host::advertise::BR_EDR_NOT_SUPPORTED,
            ),
            AdStructure::ServiceUuids16(&[[0x0f, 0x18]]),
            AdStructure::CompleteLocalName(name_bytes),
        ],
        &mut advertiser_data[..],
    )
    .map_err(|_| trouble_host::Error::InvalidValue)?;

    let mut scan_response_data = [0u8; 31];
    let scan_len = AdStructure::encode_slice(
        &[
            AdStructure::ServiceUuids16(&[[0x0f, 0x18]]),
            AdStructure::ShortenedLocalName(name_bytes),
        ],
        &mut scan_response_data[..],
    )
    .map_err(|_| trouble_host::Error::InvalidValue)?;

    log::info!(
        "[bt_pair] ADV payload: adv_len={} scan_rsp_len={} name='{}' uuid16=0x180F",
        adv_len,
        scan_len,
        BT_PAIR_DEVICE_NAME
    );

    let runner_loop = async {
        loop {
            if let Err(e) = runner.run().await {
                return Err(e);
            }
        }
    };

    let pair_loop = async {
        log::info!(
            "[bt_pair] enter pairing loop; look for '{}' in system Bluetooth settings",
            BT_PAIR_DEVICE_NAME
        );
        let mut adv_round: u32 = 0;
        loop {
            adv_round = adv_round.wrapping_add(1);
            // Default intervals (~160 ms) behave better with Wi‑Fi STA + coex than very fast (20–30 ms) adv.
            let adv_params = AdvertisementParameters::default();
            log::debug!(
                "[bt_pair] round {}: starting advertise (interval {}–{} ms)",
                adv_round,
                adv_params.interval_min.as_millis(),
                adv_params.interval_max.as_millis()
            );
            let advertiser = peripheral
                .advertise(
                    &adv_params,
                    Advertisement::ConnectableScannableUndirected {
                        adv_data: &advertiser_data[..adv_len],
                        scan_data: &scan_response_data[..scan_len],
                    },
                )
                .await?;

            log::info!(
                "[bt_pair] round {}: advertising on air; waiting for central to connect…",
                adv_round
            );
            let conn = advertiser.accept().await?;
            log::info!(
                "[bt_pair] round {}: link up (central connected)",
                adv_round
            );
            let gatt = conn
                .with_attribute_server(&server)
                .map_err(trouble_host::BleHostError::BleHost)?;
            if let Err(e) = gatt.raw().set_bondable(true) {
                log::warn!("[bt_pair] set_bondable failed: {:?}", e);
            }
            log::info!(
                "[bt_pair] GATT server attached; complete pairing on the host if prompted"
            );

            let mut bonded = false;
            let mut gatt_op_count: u32 = 0;
            loop {
                yield_now().await;
                match select(
                    gatt.next(),
                    Timer::after(Duration::from_millis(40)),
                )
                .await
                {
                    Either::Second(()) => continue,
                    Either::First(ev) => match ev {
                        GattConnectionEvent::Disconnected { reason } => {
                            log::info!(
                                "[bt_pair] disconnected ({:?}) after {} GATT ops this link",
                                reason,
                                gatt_op_count
                            );
                            break;
                        }
                        GattConnectionEvent::PairingComplete { bond, .. } => {
                            if let Some(info) = bond {
                                log::info!("[bt_pair] bond established");
                                ble_hid::signal_bond_info(info);
                                ble_hid::signal_bt_pairing_bonded();
                                BT_PAIR_SESSION_SUCCESS.store(true, Ordering::Release);
                                bonded = true;
                            } else {
                                log::info!(
                                    "[bt_pair] pairing complete without bond (try again or enable bonding on host)"
                                );
                            }
                        }
                        GattConnectionEvent::PairingFailed(err) => {
                            log::warn!("[bt_pair] pairing failed: {:?}", err);
                        }
                        GattConnectionEvent::PassKeyDisplay(k) => {
                            log::info!("[bt_pair] passkey display {:?}", k);
                        }
                        GattConnectionEvent::PassKeyConfirm(_k) => {
                            log::debug!("[bt_pair] passkey confirm prompt; auto-confirming");
                            if let Err(e) = gatt.pass_key_confirm() {
                                log::warn!("[bt_pair] pass_key_confirm failed: {:?}", e);
                            }
                        }
                        GattConnectionEvent::PassKeyInput => {
                            log::warn!(
                                "[bt_pair] passkey input required — use Just Works / confirm if available"
                            );
                        }
                        GattConnectionEvent::RequestConnectionParams(req) => {
                            log::debug!("[bt_pair] connection parameter update request");
                            if let Err(e) = req.accept(None, &stack).await {
                                log::warn!("[bt_pair] conn params accept failed: {:?}", e);
                            }
                        }
                        GattConnectionEvent::Gatt { event } => {
                            gatt_op_count = gatt_op_count.wrapping_add(1);
                            match event {
                                GattEvent::Read(ev) => {
                                    log::debug!(
                                        "[bt_pair] GATT #{} Read handle={} (Battery level)",
                                        gatt_op_count,
                                        ev.handle()
                                    );
                                    let _ = ev.accept();
                                }
                                GattEvent::Write(ev) => {
                                    let data = ev.data();
                                    let n = data.len().min(16);
                                    log::debug!(
                                        "[bt_pair] GATT #{} Write handle={} len={} prefix={:02x?}",
                                        gatt_op_count,
                                        ev.handle(),
                                        data.len(),
                                        &data[..n]
                                    );
                                    let _ = ev.accept();
                                }
                                GattEvent::Other(ev) => {
                                    log::trace!(
                                        "[bt_pair] GATT #{} Other (ATT/SMP stack path)",
                                        gatt_op_count
                                    );
                                    let _ = ev.accept();
                                }
                                GattEvent::NotAllowed(ev) => {
                                    log::warn!(
                                        "[bt_pair] GATT #{} NotAllowed (rejected by server policy)",
                                        gatt_op_count
                                    );
                                    let _ = ev.accept();
                                }
                            }
                        }
                        _ => {
                            log::trace!("[bt_pair] unhandled GattConnectionEvent variant");
                        }
                    },
                }
                if bonded {
                    // Do not return: finishing `pair_loop` would cancel `runner_loop` and drop the
                    // host runner mid-`run()`, which can panic/reset. Main calls `software_reset()`
                    // after `take_bt_pair_session_success()`; idle here until reboot.
                    log::info!("[bt_pair] bond OK — holding stack until main reboots…");
                    loop {
                        Timer::after(Duration::from_secs(60)).await;
                    }
                }
            }
        }
    };

    match select(runner_loop, pair_loop).await {
        Either::First(r) | Either::Second(r) => r,
    }
}
