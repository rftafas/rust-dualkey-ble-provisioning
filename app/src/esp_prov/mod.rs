//! ESP provisioning support: protocomm (sec1 + wifi config/scan) shared by BLE and SoftAP transports.
//!
//! Transports return credentials (or `None`); they **never** reset the device — reboot and
//! post-provision bring-up (STA, BLE HID, etc.) are **application** policy.
//!
//! `esp_prov` owns:
//!   - `bt_hci_adapter` / `BtHci08Adapter` — BLE connector for HID and BT pairing tasks
//!   - `sec1` / `protocomm` — transport-agnostic protocol handlers (used by `wifi_ap_prov`)
//!   - `CachedAp` / `cache_scan_results` — WiFi scan cache for the /prov-scan endpoint
//!   - `CryptoRngWrap` — adapts esp-hal Rng to the rand_core 0.6 trait expected by sec1

mod bt_hci_adapter;
pub(crate) mod protocomm;
pub(crate) mod sec1;
pub mod gatt;
pub mod ble_prov;
pub mod wifi_ap;

pub use bt_hci_adapter::{BtHci08Adapter, BtHci08AdapterError};

/// Compile-time verbose logging for provisioning protocol.
/// Enable with `--features ble_prov_debug`.
pub const BLE_PROV_DEBUG: bool = cfg!(feature = "ble_prov_debug");

/// Wraps an RNG that implements `rand_core` 0.9 (e.g. `esp_hal::rng::Rng`) to implement
/// `RngCore + CryptoRng` (rand_core 0.6) for use with sec1 / x25519-dalek.
pub struct CryptoRngWrap<R>(pub R);

impl<R> rand_core::RngCore for CryptoRngWrap<R>
where
    R: rand_core09::RngCore,
{
    fn next_u32(&mut self) -> u32 {
        rand_core09::RngCore::next_u32(&mut self.0)
    }
    fn next_u64(&mut self) -> u64 {
        rand_core09::RngCore::next_u64(&mut self.0)
    }
    fn fill_bytes(&mut self, dest: &mut [u8]) {
        rand_core09::RngCore::fill_bytes(&mut self.0, dest)
    }
    fn try_fill_bytes(&mut self, dest: &mut [u8]) -> Result<(), rand_core::Error> {
        self.fill_bytes(dest);
        Ok(())
    }
}
impl<R: rand_core09::RngCore> rand_core::CryptoRng for CryptoRngWrap<R> {}

/// Default proof-of-possession (PoP) PIN for sec1.
pub const PROV_DEFAULT_PIN: &str = "abcd1234";

/// 128-bit BLE provisioning service UUID (little-endian) used by the Espressif provisioning app.
/// Decoded: `021a9004-0382-4aea-bff4-6b3f1c5adfb4`
pub const PROV_SERVICE_UUID_128: [u8; 16] = [
    0xb4, 0xdf, 0x5a, 0x1c, 0x3f, 0x6b, 0xf4, 0xbf,
    0xea, 0x4a, 0x82, 0x03, 0x04, 0x90, 0x1a, 0x02,
];

/// SessionData protobuf response for sec0 (no encryption).
pub const SESSION_RESPONSE_SEC0: [u8; 4] = [0x10, 0x00, 0x52, 0x00];

// ─── WiFi scan result cache ─────────────────────────────────────────────────

pub const MAX_CACHED_APS: usize = 16;

#[derive(Clone, Copy)]
pub struct CachedAp {
    pub ssid: [u8; 33],
    pub ssid_len: u8,
    pub channel: u8,
    pub rssi: i8,
    pub bssid: [u8; 6],
    pub auth: u8,
}

impl CachedAp {
    const EMPTY: Self = Self {
        ssid: [0u8; 33],
        ssid_len: 0,
        channel: 0,
        rssi: 0,
        bssid: [0u8; 6],
        auth: 0,
    };
}

static mut CACHED_APS: [CachedAp; MAX_CACHED_APS] = [CachedAp::EMPTY; MAX_CACHED_APS];
static mut CACHED_AP_COUNT: usize = 0;

pub fn cache_scan_results(results: &[esp_radio::wifi::AccessPointInfo]) {
    let count = results.len().min(MAX_CACHED_APS);
    for (i, ap) in results.iter().take(count).enumerate() {
        let ssid_bytes = ap.ssid.as_bytes();
        let ssid_len = ssid_bytes.len().min(32);
        let mut ssid = [0u8; 33];
        ssid[..ssid_len].copy_from_slice(&ssid_bytes[..ssid_len]);
        let auth = match ap.auth_method {
            Some(esp_radio::wifi::AuthMethod::None) | None => 0,
            Some(esp_radio::wifi::AuthMethod::Wep) => 1,
            Some(esp_radio::wifi::AuthMethod::Wpa) => 2,
            Some(esp_radio::wifi::AuthMethod::Wpa2Personal) => 3,
            Some(esp_radio::wifi::AuthMethod::WpaWpa2Personal) => 4,
            Some(esp_radio::wifi::AuthMethod::Wpa2Enterprise) => 5,
            Some(esp_radio::wifi::AuthMethod::Wpa3Personal) => 6,
            Some(esp_radio::wifi::AuthMethod::Wpa2Wpa3Personal) => 7,
            Some(_) => 0,
        };
        unsafe {
            CACHED_APS[i] = CachedAp {
                ssid,
                ssid_len: ssid_len as u8,
                channel: ap.channel,
                rssi: ap.signal_strength,
                bssid: ap.bssid,
                auth,
            };
        }
    }
    unsafe { CACHED_AP_COUNT = count; }
    log::info!("[ap_prov] cached {} WiFi scan results", count);
}

pub fn cached_scan_results() -> (&'static [CachedAp], usize) {
    unsafe { (&*(&raw const CACHED_APS), CACHED_AP_COUNT) }
}
