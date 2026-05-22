//! GATT server for BLE provisioning: Espressif provisioning service and characteristics.
//! See docs/rust/PROVISIONING_IMPL.md (GATT / protocomm).
//!
//! Each characteristic has a User Description descriptor (0x2901) with the endpoint name so the
//! ESP BLE Provisioning app can identify endpoints (see BLE_PROV_ESP_IDF_EXAMPLE.md).
//!
//! ESP-IDF `wifi_provisioning` sets `ble_notify = 1`: characteristics are Read+Write+Notify.
//! The phone enables notifications and expects an ATT notify after each write is processed
//! (same pattern as `trouble_host` HID input reports).

use embassy_sync::blocking_mutex::raw::NoopRawMutex;
use heapless::Vec as HVec;
use trouble_host::attribute::{AttributeTable, Characteristic, CharacteristicProp, PermissionLevel, Service};
use trouble_host::prelude::*;
use trouble_host::types::uuid::Uuid;

use super::{PROV_SERVICE_UUID_128, SESSION_RESPONSE_SEC0};

/// Characteristic User Description descriptor UUID (0x2901). App reads this to get endpoint name.
const USER_DESC_UUID: Uuid = Uuid::Uuid16(0x2901u16.to_le_bytes());

/// Default get_status response (wifi_state = 0). Same as protocomm::write_get_status_response.
const DEFAULT_GET_STATUS: [u8; 2] = [0x08, 0x00];

const RWN: [CharacteristicProp; 3] = [
    CharacteristicProp::Read,
    CharacteristicProp::Write,
    CharacteristicProp::Notify,
];

/// 128-bit characteristic UUID: service UUID with bytes 12–13 (LSB) set to the 16-bit UUID.
fn prov_char_uuid(u16_uuid: u16) -> [u8; 16] {
    let mut u = PROV_SERVICE_UUID_128;
    u[12] = (u16_uuid & 0xFF) as u8;
    u[13] = (u16_uuid >> 8) as u8;
    u
}

/// GATT table size for provisioning service (1 service + 5 characteristics × 3 attrs each ~= 20).
const ATT_MAX: usize = 32;
const CCCD_MAX: usize = 8;
const CONN_MAX: usize = 2;

/// Build the provisioning GATT attribute table and server.
///
/// Returns characteristic handles for write matching and for [`Characteristic::notify`] after
/// each response. Values use [`HVec`] so `notify()` sends the correct length (not a padded `[u8; N]` slice).
pub fn build_prov_gatt_server<'a>(
    session_buf: &'a mut [u8; 256],
    config_buf: &'a mut [u8; 256],
    ctrl_buf: &'a mut [u8; 32],
    scan_buf: &'a mut [u8; 512],
    proto_ver_buf: &'a mut [u8; 128],
) -> (
    AttributeServer<'a, NoopRawMutex, DefaultPacketPool, ATT_MAX, CCCD_MAX, CONN_MAX>,
    Characteristic<HVec<u8, 256>>,
    Characteristic<HVec<u8, 256>>,
    Characteristic<HVec<u8, 512>>,
    Characteristic<HVec<u8, 128>>,
) {
    let mut table: AttributeTable<'a, NoopRawMutex, ATT_MAX> = AttributeTable::new();

    let service_uuid = trouble_host::types::uuid::Uuid::Uuid128(PROV_SERVICE_UUID_128);
    let mut svc = table.add_service(Service { uuid: service_uuid });

    // prov-ctrl 0xFF4F – Wi‑Fi state control (read/write stub; notify for IDF parity)
    let ctrl_initial = HVec::<u8, 32>::new();
    let mut ctrl_builder = svc.add_characteristic(
        Uuid::Uuid128(prov_char_uuid(0xFF4F)),
        RWN,
        ctrl_initial,
        &mut ctrl_buf[..32],
    );
    ctrl_builder.add_descriptor_ro(USER_DESC_UUID, PermissionLevel::Allowed, "prov-ctrl");
    let _ctrl = ctrl_builder.build();

    // prov-scan 0xFF50 – Wi‑Fi scan (read/write); large buffer to hold encoded scan results.
    let scan_initial = HVec::<u8, 512>::new();
    let mut scan_builder = svc.add_characteristic(
        Uuid::Uuid128(prov_char_uuid(0xFF50)),
        RWN,
        scan_initial,
        &mut scan_buf[..],
    );
    scan_builder.add_descriptor_ro(USER_DESC_UUID, PermissionLevel::Allowed, "prov-scan");
    let scan_char = scan_builder.build();

    // prov-session 0xFF51 – security/session handshake.
    let mut session_initial = HVec::<u8, 256>::new();
    session_initial.extend_from_slice(&SESSION_RESPONSE_SEC0).unwrap();
    let mut session_builder = svc.add_characteristic(
        Uuid::Uuid128(prov_char_uuid(0xFF51)),
        RWN,
        session_initial,
        &mut session_buf[..],
    );
    session_builder.add_descriptor_ro(USER_DESC_UUID, PermissionLevel::Allowed, "prov-session");
    let session_char = session_builder.build();

    // prov-config 0xFF52 – Wi‑Fi config. Initial value = default get_status.
    let mut config_initial = HVec::<u8, 256>::new();
    config_initial.extend_from_slice(&DEFAULT_GET_STATUS).unwrap();
    let mut config_builder = svc.add_characteristic(
        Uuid::Uuid128(prov_char_uuid(0xFF52)),
        RWN,
        config_initial,
        &mut config_buf[..],
    );
    config_builder.add_descriptor_ro(USER_DESC_UUID, PermissionLevel::Allowed, "prov-config");
    let config_char = config_builder.build();

    // proto-ver 0xFF53 – protocol version.
    const PROTO_VER_JSON: &[u8] =
        b"{\"prov\":{\"ver\":\"v1.1\",\"sec_ver\":1,\"sec_patch_ver\":0,\"cap\":[\"wifi_scan\"]}}";
    let mut ver_initial = HVec::<u8, 128>::new();
    ver_initial.extend_from_slice(PROTO_VER_JSON).unwrap();
    let mut ver_builder = svc.add_characteristic(
        Uuid::Uuid128(prov_char_uuid(0xFF53)),
        RWN,
        ver_initial,
        proto_ver_buf,
    );
    ver_builder.add_descriptor_ro(USER_DESC_UUID, PermissionLevel::Allowed, "proto-ver");
    let ver_char = ver_builder.build();

    let _service_handle = svc.build();

    let server = AttributeServer::new(table);
    (server, session_char, config_char, scan_char, ver_char)
}
