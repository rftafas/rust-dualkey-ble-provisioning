//! BLE bond persistence in NVS: both the pairing flag and the cryptographic bond keys.
//!
//! Bond key layout (41 bytes, little-endian):
//!   [0..16]  LTK (u128 LE)
//!   [16..22] BdAddr (6 bytes)
//!   [22]     IRK present flag (0 or 1)
//!   [23..39] IRK (u128 LE; zeros when absent)
//!   [39]     is_bonded (0 or 1)
//!   [40]     security_level (0=NoEncryption, 1=Encrypted, 2=EncryptedAuthenticated)

use alloc::{string::String, vec::Vec};

use bt_hci::param::BdAddr;
use trouble_host::connection::SecurityLevel;
use trouble_host::{BondInformation, Identity, IdentityResolvingKey, LongTermKey};

use esp_nvs::error::Error as NvsError;
use esp_nvs::{Key, Nvs};

const NS_BLE: &str = "ble";
const KEY_BONDED: &str = "bonded";
const KEY_BOND_INFO: &str = "bond_info";
const KEY_LOCAL_ADDR: &str = "local_addr";
const BOND_BLOB_LEN: usize = 41;

fn ns_key() -> Key {
    Key::from_str(NS_BLE)
}

/// Returns true if NVS records a completed BLE bond (pairing).
pub fn load_bt_bonded<T: esp_nvs::platform::Platform>(nvs: &mut Nvs<T>) -> Result<bool, NvsError> {
    let ns = ns_key();
    let s: String = match nvs.get(&ns, &Key::from_str(KEY_BONDED)) {
        Ok(v) => v,
        Err(NvsError::KeyNotFound) | Err(NvsError::NamespaceNotFound) => return Ok(false),
        Err(e) => return Err(e),
    };
    Ok(s == "1" || s.eq_ignore_ascii_case("true"))
}

pub fn save_bt_bonded<T: esp_nvs::platform::Platform>(nvs: &mut Nvs<T>, bonded: bool) -> Result<(), NvsError> {
    let ns = ns_key();
    let v = if bonded { "1" } else { "0" };
    nvs.set(&ns, &Key::from_str(KEY_BONDED), v)?;
    Ok(())
}

/// Serialize and store a `BondInformation` blob to NVS.
pub fn save_bt_bond_info<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
    info: &BondInformation,
) -> Result<(), NvsError> {
    let mut buf = [0u8; BOND_BLOB_LEN];
    buf[0..16].copy_from_slice(&info.ltk.to_le_bytes());
    let addr_bytes = info.identity.bd_addr.into_inner();
    buf[16..22].copy_from_slice(&addr_bytes);
    if let Some(irk) = info.identity.irk {
        buf[22] = 1;
        buf[23..39].copy_from_slice(&irk.0.to_le_bytes());
    }
    buf[39] = info.is_bonded as u8;
    buf[40] = match info.security_level {
        SecurityLevel::NoEncryption => 0,
        SecurityLevel::Encrypted => 1,
        SecurityLevel::EncryptedAuthenticated => 2,
    };
    nvs.set(&ns_key(), &Key::from_str(KEY_BOND_INFO), buf.as_ref())?;
    Ok(())
}

/// Erase the bond key blob from NVS (factory reset / re-pair).
pub fn forget_bt_bond_info<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
) -> Result<(), NvsError> {
    // Store an empty slice; load_bt_bond_info returns None when len < BOND_BLOB_LEN.
    nvs.set(&ns_key(), &Key::from_str(KEY_BOND_INFO), [].as_ref())?;
    Ok(())
}

/// Persist the device's own static-random BLE address so the same address can be
/// reused after reboot.  Cleared on factory reset so a fresh address is generated.
pub fn save_ble_local_addr<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
    addr: &[u8; 6],
) -> Result<(), NvsError> {
    nvs.set(&ns_key(), &Key::from_str(KEY_LOCAL_ADDR), addr.as_ref())?;
    Ok(())
}

/// Load the stored local BLE address. Returns `None` when absent (factory-reset or first boot).
pub fn load_ble_local_addr<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
) -> Result<Option<[u8; 6]>, NvsError> {
    let blob: Vec<u8> = match nvs.get(&ns_key(), &Key::from_str(KEY_LOCAL_ADDR)) {
        Ok(v) => v,
        Err(NvsError::KeyNotFound) | Err(NvsError::NamespaceNotFound) => return Ok(None),
        Err(e) => return Err(e),
    };
    if blob.len() < 6 {
        return Ok(None);
    }
    let mut addr = [0u8; 6];
    addr.copy_from_slice(&blob[..6]);
    Ok(Some(addr))
}

/// Erase the stored local BLE address (called on factory reset / forget bond).
pub fn forget_ble_local_addr<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
) -> Result<(), NvsError> {
    nvs.set(&ns_key(), &Key::from_str(KEY_LOCAL_ADDR), [].as_ref())?;
    Ok(())
}

/// Load and deserialize a `BondInformation` blob from NVS.
/// Returns `None` when the key is absent or the blob is malformed.
pub fn load_bt_bond_info<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
) -> Result<Option<BondInformation>, NvsError> {
    let blob: Vec<u8> = match nvs.get(&ns_key(), &Key::from_str(KEY_BOND_INFO)) {
        Ok(v) => v,
        Err(NvsError::KeyNotFound) | Err(NvsError::NamespaceNotFound) => return Ok(None),
        Err(e) => return Err(e),
    };
    if blob.len() < BOND_BLOB_LEN {
        return Ok(None);
    }
    let ltk = LongTermKey::from_le_bytes(blob[0..16].try_into().unwrap());
    let mut addr = [0u8; 6];
    addr.copy_from_slice(&blob[16..22]);
    let bd_addr = BdAddr::new(addr);
    let irk = if blob[22] != 0 {
        let mut irk_bytes = [0u8; 16];
        irk_bytes.copy_from_slice(&blob[23..39]);
        Some(IdentityResolvingKey(u128::from_le_bytes(irk_bytes)))
    } else {
        None
    };
    let is_bonded = blob[39] != 0;
    let security_level = match blob[40] {
        1 => SecurityLevel::Encrypted,
        2 => SecurityLevel::EncryptedAuthenticated,
        _ => SecurityLevel::NoEncryption,
    };
    Ok(Some(BondInformation::new(
        Identity { bd_addr, irk },
        ltk,
        security_level,
        is_bonded,
    )))
}
