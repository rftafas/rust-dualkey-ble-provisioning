//! WiFi credentials in NVS (SSID and passphrase).
//!
//! Used after BLE provisioning. Namespace and keys are 15 characters or less (NVS limit).
//! Same NVS partition can be used later for MQTT config (e.g. config_page) with a different namespace.

use alloc::string::String;
use esp_nvs::error::Error as NvsError;
use esp_nvs::{Key, Nvs};

/// NVS namespace for WiFi credentials (max 15 chars).
const NAMESPACE_WIFI: &str = "wifi";
/// Key for SSID (max 15 chars).
const KEY_SSID: &str = "ssid";
/// Key for passphrase (max 15 chars).
const KEY_PASS: &str = "pass";

fn namespace_key() -> Key {
    Key::from_str(NAMESPACE_WIFI)
}

fn ssid_key() -> Key {
    Key::from_str(KEY_SSID)
}

fn pass_key() -> Key {
    Key::from_str(KEY_PASS)
}

/// Saves WiFi credentials to NVS.
///
/// Call from BLE protocomm handler on apply_config.
/// Truncates ssid/passphrase if longer than NVS single-page string limit (~4000 bytes);
/// in practice SSID and passphrase are short.
pub fn save_wifi_credentials<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
    ssid: &str,
    passphrase: &str,
) -> Result<(), NvsError> {
    let ns = namespace_key();
    nvs.set(&ns, &ssid_key(), ssid)?;
    nvs.set(&ns, &pass_key(), passphrase)?;
    Ok(())
}

/// Loads WiFi credentials from NVS.
///
/// Returns `Ok(None)` if no credentials are stored, a key is missing, or the SSID is empty.
pub fn load_wifi_credentials<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
) -> Result<Option<(String, String)>, NvsError> {
    let ns = namespace_key();
    let ssid: String = match nvs.get(&ns, &ssid_key()) {
        Ok(s) => s,
        Err(NvsError::KeyNotFound) | Err(NvsError::NamespaceNotFound) => return Ok(None),
        Err(e) => return Err(e),
    };
    if ssid.is_empty() {
        return Ok(None);
    }
    let pass: String = match nvs.get(&ns, &pass_key()) {
        Ok(p) => p,
        Err(NvsError::KeyNotFound) | Err(NvsError::NamespaceNotFound) => return Ok(None),
        Err(e) => return Err(e),
    };
    Ok(Some((ssid, pass)))
}

/// Clears WiFi credentials in NVS (factory reset).
pub fn forget_wifi_credentials<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
) -> Result<(), NvsError> {
    let ns = namespace_key();
    nvs.set(&ns, &ssid_key(), "")?;
    nvs.set(&ns, &pass_key(), "")?;
    Ok(())
}
