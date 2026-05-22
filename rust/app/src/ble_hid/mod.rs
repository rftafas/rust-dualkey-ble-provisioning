//! BLE HID: always advertises as an HID keyboard (HOGP 0x1812). Handles fresh pairing and bonded
//! reconnections in a single mode — no Battery-service detour required.

mod bond_storage;
mod runtime;

use core::sync::atomic::{AtomicBool, Ordering};

use rand_core::RngCore;

use embassy_sync::blocking_mutex::raw::CriticalSectionRawMutex;
use embassy_sync::blocking_mutex::Mutex;
use embassy_sync::channel::Channel;
use embassy_sync::signal::Signal;
use esp_nvs::error::Error as NvsError;
use esp_nvs::Nvs;
use trouble_host::BondInformation;

use esp_radio::ble::controller::BleConnector;

use crate::esp_prov::BtHci08Adapter;

/// Owns the single BLE HCI connector for the lifetime of the application.
/// Written once (by `init_connector`) before the HID task is spawned; after that
/// `make_adapter` borrows it exclusively for each stack session.
static mut BLE_HID_CONNECTOR: Option<BleConnector<'static>> = None;

/// Called once from `main` to hand the connector to this module.
pub fn init_connector(c: BleConnector<'static>) {
    unsafe { BLE_HID_CONNECTOR = Some(c); }
}

/// Create a fresh `BtHci08Adapter` from the stored connector.
///
/// # Safety
/// Must only be called when no previous adapter is alive (i.e. after `ble_hid_host_loop`
/// has returned and dropped its `ExternalController`).
fn make_adapter() -> BtHci08Adapter<'static> {
    unsafe {
        let ptr = &raw mut BLE_HID_CONNECTOR;
        BtHci08Adapter::new((&mut *ptr).as_mut().expect("BLE connector not initialised — call ble_hid::init_connector first"))
    }
}

pub use runtime::ble_hid_host_loop;

/// Expose a fresh adapter for BLE provisioning after the HID task has exited.
/// Must only be called after `HID_DONE` has fired.
pub fn make_ble_prov_adapter() -> BtHci08Adapter<'static> {
    make_adapter()
}

/// Button id (0 or 1) queued from main; consumed by [`ble_hid_runtime`].
pub static HID_KEY_CHANNEL: Channel<CriticalSectionRawMutex, u8, 8> = Channel::new();

/// Fired when WiFi provisioning starts so the HID task stops advertising immediately.
/// The device always reboots after provisioning, so this signal is never cleared.
pub static PROV_STOP: Signal<CriticalSectionRawMutex, ()> = Signal::new();

/// Fired by main when the user requests a fresh BLE pair (button 2 long hold).
/// Carries the new random address to advertise with — a different address from the
/// previous bond so Windows does not auto-reconnect using its stale LTK.
pub static REPAIRE_SIGNAL: Signal<CriticalSectionRawMutex, [u8; 6]> = Signal::new();

/// Fired by `run_hid_host_task` when it exits cleanly (provisioning path).
/// Main waits on this before creating a BLE adapter for BLE provisioning.
pub static HID_DONE: Signal<CriticalSectionRawMutex, ()> = Signal::new();

pub fn signal_repaire(new_addr: [u8; 6]) {
    REPAIRE_SIGNAL.signal(new_addr);
}
static PROVISIONING_ACTIVE: AtomicBool = AtomicBool::new(false);

static BT_BONDED_CACHE: AtomicBool = AtomicBool::new(false);
static BT_BOND_SAVE_PENDING: AtomicBool = AtomicBool::new(false);
static HID_LINK_UP: AtomicBool = AtomicBool::new(false);

/// Carries the latest `BondInformation` from a pairing/HID task to the main loop for NVS persistence.
static BOND_INFO_SLOT: Mutex<CriticalSectionRawMutex, Option<BondInformation>> = Mutex::new(None);

pub fn set_hid_link(up: bool) {
    HID_LINK_UP.store(up, Ordering::Release);
}

/// Called before WiFi provisioning starts.  Stops BLE HID advertising so the
/// HID task cannot accept connections while the radio is in AP mode.
pub fn signal_provisioning_start() {
    PROVISIONING_ACTIVE.store(true, Ordering::Release);
    PROV_STOP.signal(());
}

pub fn is_provisioning_active() -> bool {
    PROVISIONING_ACTIVE.load(Ordering::Acquire)
}

/// Load bond flag from NVS into the runtime cache (call once at boot).
pub fn init_bt_bond_from_nvs<T: esp_nvs::platform::Platform>(nvs: &mut Nvs<T>) {
        match bond_storage::load_bt_bonded(nvs) {
        Ok(b) => BT_BONDED_CACHE.store(b, Ordering::Relaxed),
        Err(e) => {
            log::warn!("BLE bond NVS read failed: {:?}", e);
            BT_BONDED_CACHE.store(false, Ordering::Relaxed);
        }
    }
}

/// True after the user completed BLE pairing (bond stored in NVS).
pub fn is_bt_bonded() -> bool {
    BT_BONDED_CACHE.load(Ordering::Relaxed)
}


/// Drop the "bonded" flag and crypto key blob so the next boot does **not** take `BT` for HID.
/// Use when the host removed pairing but NVS still says bonded, or during factory reset.
pub fn forget_bt_bond_nvs<T: esp_nvs::platform::Platform>(nvs: &mut Nvs<T>) -> Result<(), NvsError> {
    BT_BOND_SAVE_PENDING.store(false, Ordering::Release);
    BT_BONDED_CACHE.store(false, Ordering::Release);
    bond_storage::save_bt_bonded(nvs, false)?;
    if let Err(e) = bond_storage::forget_bt_bond_info(nvs) {
        log::warn!("[ble_hid] bond key NVS clear failed: {:?}", e);
    }
    if let Err(e) = bond_storage::forget_ble_local_addr(nvs) {
        log::warn!("[ble_hid] local addr NVS clear failed: {:?}", e);
    }
    log::info!(
        "BLE bond cleared in NVS — rebooting into fresh-pair HID mode; delete stale device on the host if it still lists '{}'",
        runtime::BT_PAIR_DEVICE_NAME
    );
    Ok(())
}

/// If pairing completed, persist bond flag to NVS (call from main loop).
pub fn drain_bt_bond_save<T: esp_nvs::platform::Platform>(nvs: &mut Nvs<T>) {
    if !BT_BOND_SAVE_PENDING.swap(false, Ordering::AcqRel) {
        return;
    }
    if let Err(e) = bond_storage::save_bt_bonded(nvs, true) {
        log::warn!("BLE bond NVS save failed: {:?}", e);
    } else {
        log::info!("BLE bond saved to NVS");
    }
}

/// Called from a pairing or HID task when SMP produces bond key material to persist.
pub fn signal_bond_info(info: BondInformation) {
    // Safety: not re-entered; this slot is written at most once per pairing event.
    unsafe { BOND_INFO_SLOT.lock_mut(|slot| *slot = Some(info)) };
    // Having bond key material means we are bonded — update the flag cache immediately
    // so is_bt_bonded() reflects the new state, and schedule the NVS save.
    BT_BONDED_CACHE.store(true, Ordering::Release);
    BT_BOND_SAVE_PENDING.store(true, Ordering::Release);
}

/// If a `BondInformation` was signalled, persist it to NVS and clear the slot (call from main loop).
pub fn drain_bond_info_save<T: esp_nvs::platform::Platform>(nvs: &mut Nvs<T>) {
    // Safety: not re-entered; called only from the single-threaded main loop.
    let info = unsafe { BOND_INFO_SLOT.lock_mut(|slot| slot.take()) };
    if let Some(ref info) = info {
        if let Err(e) = bond_storage::save_bt_bond_info(nvs, info) {
            log::warn!("[ble_hid] bond key NVS save failed: {:?}", e);
        } else {
            log::info!("[ble_hid] bond keys saved to NVS");
        }
    }
}

/// Load `BondInformation` from NVS (call once before starting the HID stack).
pub fn load_bond_info_from_nvs<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
) -> Option<BondInformation> {
        match bond_storage::load_bt_bond_info(nvs) {
        Ok(info) => info,
        Err(e) => {
            log::warn!("[ble_hid] bond key NVS load failed: {:?}", e);
            None
        }
    }
}

/// Returns the device's own static-random BLE address, loading it from NVS if stored or
/// generating and saving a fresh one.  Call once at boot before spawning the HID task.
///
/// A new address is generated when none is stored in NVS (first boot or after factory reset).
/// Since Windows tracks devices by address, an unknown address forces fresh pairing rather than
/// looping on `0x05 Authentication Failure` with a stale bond.
pub fn get_or_create_local_ble_addr<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
    rng: &mut impl RngCore,
) -> [u8; 6] {
    if let Ok(Some(addr)) = bond_storage::load_ble_local_addr(nvs) {
        return addr;
    }
    let mut bytes = [0u8; 6];
    rng.fill_bytes(&mut bytes);
    // BLE static random address: two MSBs of byte 5 (the most-significant byte) must be 0b11.
    bytes[5] = (bytes[5] & 0x3F) | 0xC0;
    if let Err(e) = bond_storage::save_ble_local_addr(nvs, &bytes) {
        log::warn!("[ble_hid] failed to persist local BLE address: {:?}", e);
    }
    log::info!(
        "[ble_hid] generated fresh BLE address {:02x}:{:02x}:{:02x}:{:02x}:{:02x}:{:02x}",
        bytes[5], bytes[4], bytes[3], bytes[2], bytes[1], bytes[0]
    );
    bytes
}

/// Send **0** (button_id 0) or **1** (button_id 1) as a keyboard key over BLE HID when a link is up.
pub fn send_hid_key(button_id: u8) {
    if button_id > 1 {
        return;
    }
    if HID_KEY_CHANNEL.try_send(button_id).is_err() {
        log::trace!("[ble_hid] key queue full (drop)");
    }
}

/// True when a central is connected to the HID GATT server.
pub fn is_connected() -> bool {
    HID_LINK_UP.load(Ordering::Acquire)
}

/// Entry for the spawned HID host task.
///
/// Wraps `ble_hid_host_loop` in an outer restart loop: when the user requests a fresh
/// BLE pair (`signal_repaire`), the loop exits cleanly, the old stack is dropped, a new
/// adapter is created from the static connector, and the stack restarts with no bond and
/// the new address.  No system reboot is required.
pub async fn run_hid_host_task(
    rng: &mut crate::esp_prov::CryptoRngWrap<esp_hal::rng::Rng>,
    bond_info: Option<BondInformation>,
    local_addr: [u8; 6],
) {
    let mut bond = bond_info;
    let mut addr = local_addr;
    loop {
        let adapter = make_adapter();
        match ble_hid_host_loop(adapter, rng, bond.take(), addr).await {
            Ok(Some(new_addr)) => {
                // Re-pair requested: restart the stack with a fresh address and no bond.
                addr = new_addr;
                log::info!("[ble_hid] stack restarting for fresh pairing (new address set)");
                embassy_time::Timer::after(embassy_time::Duration::from_millis(100)).await;
            }
            Ok(None) => {
                log::info!("[ble_hid] host loop exited — BLE radio now free for provisioning");
                HID_DONE.signal(());
                break;
            }
            Err(e) => {
                log::warn!("[ble_hid] host loop ended with error: {:?}", e);
                break;
            }
        }
    }
}
