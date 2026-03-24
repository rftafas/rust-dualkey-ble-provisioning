//! MQTT publishing when WiFi is connected (and not in provisioning mode).
//! Per spec: HA MQTT Button payload PRESS; HA MQTT Light state ON/OFF.

pub mod config_http;
pub(crate) mod config_page;

use esp_nvs::Nvs;

use config_page::load_mqtt_config;

/// Publish a button press event (HA MQTT Button: payload PRESS).
/// Call when a physical button is pressed. Topic scheme TBD (e.g. dualkey/button/1/action).
pub fn publish_button_press(button_id: u8) {
    // TODO: Publish to MQTT when client is connected. Payload: b"PRESS".
    log::debug!("MQTT button {} PRESS (stub)", button_id);
}

/// Publish LED state (HA MQTT Light: payload ON or OFF).
pub fn publish_led_state(led_id: u8, on: bool) {
    let state = if on { "ON" } else { "OFF" };
    // TODO: Publish to MQTT state topic when client is connected.
    log::debug!("MQTT led {} state {} (stub)", led_id, state);
}

/// Returns true if MQTT broker settings exist in NVS.
#[allow(dead_code)]
pub fn has_mqtt_config<T: esp_nvs::platform::Platform>(nvs: &mut Nvs<T>) -> bool {
    load_mqtt_config(nvs).ok().flatten().is_some()
}

/// Run one tick: connect if disconnected and WiFi up, then process outgoing queue.
/// Call from main loop when in normal operation and WiFi is connected.
/// Reconnect to broker when connection is lost and WiFi is available.
/// TODO: Use no_std MQTT client (e.g. rust-mqtt or mqtt-async-embedded) over smoltcp.
pub fn mqtt_tick(_wifi_connected: bool) {
    // Stub: when wifi_connected and has_mqtt_config(), maintain connection and flush publishes.
}
