#![no_std]
#![no_main]

extern crate alloc;

use alloc::boxed::Box;
use core::mem::MaybeUninit;

use embassy_executor::Spawner;
use embassy_time::{Duration, Timer};
use esp_backtrace as _;
esp_bootloader_esp_idf::esp_app_desc!();
use esp_hal::{
    gpio::{Input, InputConfig, Level, Output, OutputConfig, Pull},
    rmt::Rmt,
    system::{reset_reason, software_reset},
    time::Rate,
};
use esp_nvs::Nvs;
use esp_storage::FlashStorage;
use esp_hal_smartled::{smart_led_buffer, SmartLedsAdapter};
use heapless::Vec;
use rgb::Grb;
use smart_leds_trait::SmartLedsWrite;

use button_panel::{ButtonEvent, DualKeyButtons};
use led_strip::{LedCommand, LedStripController};

mod ble_hid;
mod esp_prov;
mod wifi_storage;
mod mqtt;
mod led_strip;
mod button_panel;
mod pins;

/// `esp_hal::init` disables TIMG (main) watchdogs; the proprietary WiFi/BT stack may enable them
/// again. A **system** watchdog expiry resets USB Serial/JTAG — Windows then reports the device
/// vanished (`os error 22` on espflash), unlike a bare `software_reset` that often keeps USB up.
fn clamp_timg_watchdogs_off() {
    let mut w0 = esp_hal::timer::timg::Wdt::<esp_hal::peripherals::TIMG0<'static>>::new();
    w0.disable();
    let mut w1 = esp_hal::timer::timg::Wdt::<esp_hal::peripherals::TIMG1<'static>>::new();
    w1.disable();
}

fn init_heap() {
    const HEAP_SIZE: usize = 96 * 1024; // WiFi/timer needs ~52KB; leave headroom for runtime
    static mut HEAP: MaybeUninit<[u8; HEAP_SIZE]> = MaybeUninit::uninit();

    unsafe {
        let ptr = core::ptr::addr_of_mut!(HEAP).cast::<u8>();
        esp_alloc::HEAP.add_region(esp_alloc::HeapRegion::new(
            ptr,
            HEAP_SIZE,
            esp_alloc::MemoryCapability::Internal.into(),
        ));
    }
}

/// Poll interval for button sampling (ms).
const BUTTON_POLL_MS: u32 = 100;

/// Default IDF-style NVS partition (adjust if your partition table differs).
const NVS_PARTITION_OFFSET: usize = 0x9000;
const NVS_PARTITION_SIZE: usize = 0x6000;

/// Per-LED status colours for normal operation.
///
/// - key1 / pixel 0: WiFi (red = no creds, yellow = offline, green = online)
/// - key2 / pixel 1: BT  (red = unpaired, yellow = paired/disconnected, green = paired+connected)
#[inline]
fn normal_led_colors(wifi_has_credentials: bool) -> (Grb<u8>, Grb<u8>) {
    (
        led_strip::wifi_led_color(wifi_has_credentials, mqtt::config_http::net_has_ipv4()),
        led_strip::bt_led_color(ble_hid::is_bt_bonded(), ble_hid::is_connected()),
    )
}

/// Single authority for LED state: called once per main-loop tick.
///
/// `LedStripController` is the only object that may call `apply`; no button handler
/// or event path writes to it directly.  All visual state is derived here from
/// application flags — button handlers only update those flags.
///
/// `special_mode` is true while BT re-pairing is in progress (both LEDs blink blue).
/// WiFi provisioning is handled inside `wifi_ap::run()` which owns `ws2812` while it
/// runs; when it returns the next tick restores normal colors automatically.
fn update_led(ctrl: &mut LedStripController, wifi_has_credentials: bool, special_mode: bool) {
    if special_mode {
        ctrl.apply(LedCommand::SetColor(led_strip::PAIRING_BLUE));
        ctrl.apply(LedCommand::Blink);
    } else {
        let (wc, bc) = normal_led_colors(wifi_has_credentials);
        ctrl.apply(LedCommand::SetColorPer(wc, bc));
        ctrl.apply(LedCommand::On);
    }
}

async fn wifi_connect_and_serve_mqtt_config(
    spawner: &Spawner,
    wifi_controller: &mut esp_radio::wifi::WifiController<'_>,
    wifi_sta_dev: &mut Option<esp_radio::wifi::WifiDevice<'static>>,
    ssid: &str,
    pass: &str,
) {
    log::info!("[net] boot path: saved WiFi creds → STA + DHCP + HTTP :80 (MQTT config)");
    if mqtt::config_http::wifi_sta_connect_only(wifi_controller, ssid, pass)
        .await
        .is_err()
    {
        log::warn!("[net] aborted before L3 (see [wifi] logs above)");
        return;
    }
    if let Some(sta) = wifi_sta_dev.take() {
        log::info!("[net] starting L3: embassy_net + DHCP (STA device handed to runner)");
        match mqtt::config_http::start_dhcp_http_server(spawner, sta).await {
            Ok(_) => log::info!("[net] MQTT broker form is up (URL was logged as http://…/)"),
            Err(()) => log::warn!("[net] DHCP or HTTP server failed (see [net] logs above)"),
        }
    } else {
        log::warn!("MQTT config HTTP: STA device already taken; reboot to serve the config page.");
    }
}

#[esp_rtos::main]
async fn main(spawner: Spawner) -> ! {
    let peripherals = esp_hal::init(esp_hal::Config::default());

    // First thing after ROM/bootloader: explains *this* boot. Target reset often glitches USB CDC;
    // the PC then sees espflash "os error 22" — that usually means the chip rebooted, not a random COM bug.
    let last_reset = reset_reason();
    match last_reset {
        Some(r) => esp_println::println!("[main] reset_reason={:?}", r),
        None => esp_println::println!("[main] reset_reason=unknown"),
    }

    init_heap();

    let storage = FlashStorage::new(peripherals.FLASH);
    let mut nvs = match Nvs::new(NVS_PARTITION_OFFSET, NVS_PARTITION_SIZE, storage) {
        Ok(n) => n,
        Err(e) => {
            esp_println::println!("[main] NVS init failed: {:?}", e);
            panic!("NVS init");
        }
    };

    esp_println::logger::init_logger_from_env();
    esp_println::println!("[main] logger ok");

    match last_reset {
        Some(r) => log::warn!(
            "[main] SoC reset_reason: {:?} — CoreMwdt*/CpuMwdt*/SysRtcWdt/SysSuperWdt: WDT (USB Serial/JTAG may re-enumerate); SysBrownOut: supply dip under Wi‑Fi TX; CoreSw/CpuSw: software_reset/panic; ChipPowerOn: cold attach",
            r
        ),
        None => log::warn!("[main] SoC reset_reason: unknown"),
    }

    ble_hid::init_bt_bond_from_nvs(&mut nvs);
    let boot_bond_info = ble_hid::load_bond_info_from_nvs(&mut nvs);

    // Buttons: input with pull-up (active low).
    let key1 = Input::new(peripherals.GPIO0, InputConfig::default().with_pull(Pull::Up));
    let key2 = Input::new(peripherals.GPIO17, InputConfig::default().with_pull(Pull::Up));

    // Slide/DIP switches: active high (ON = VCC on pin); pull-down holds pin at 0 when OFF.
    let sw1 = Input::new(peripherals.GPIO8, InputConfig::default().with_pull(Pull::Down));
    let sw2 = Input::new(peripherals.GPIO7, InputConfig::default().with_pull(Pull::Down));
    let mut switches = button_panel::SlideSwitches::new(|| [sw1.is_high(), sw2.is_high()]);

    // LED power enable: high = LEDs on.
    let mut led_pwr = Output::new(peripherals.GPIO40, Level::High, OutputConfig::default());

    // WS2812 data on GPIO 21: 2 LEDs, toggle on/off per button state.
    let rmt = Rmt::new(peripherals.RMT, Rate::from_mhz(80)).expect("RMT init");
    let mut ws2812_buffer = smart_led_buffer!(2);
    let mut ws2812 = SmartLedsAdapter::new(rmt.channel0, peripherals.GPIO21, &mut ws2812_buffer);

    // esp-radio (WiFi/BLE) requires the esp-rtos scheduler to be started first.
    let timg0 = esp_hal::timer::timg::TimerGroup::new(peripherals.TIMG0);
    esp_rtos::start(timg0.timer0);
    esp_println::println!("[main] starting radio...");
    // Leak radio so we get &'static for BLE connector (required by spawned ble_prov_loop).
    let radio: &'static _ = Box::leak(Box::new(esp_radio::init().unwrap()));
    clamp_timg_watchdogs_off();
    esp_println::println!("[main] radio ok (TIMG WDT clamped off after esp_radio init)");
    let mut bt = Some(peripherals.BT);
    let (mut wifi_controller, wifi_if) =
        esp_radio::wifi::new(radio, peripherals.WIFI, esp_radio::wifi::Config::default()).unwrap();
    // Keep sta and ap devices separate so the AP device survives the STA connection.
    let esp_radio::wifi::Interfaces { sta: wifi_sta_raw, ap: wifi_ap_raw, .. } = wifi_if;
    let mut wifi_sta_dev: Option<esp_radio::wifi::WifiDevice<'static>> = Some(wifi_sta_raw);
    let mut wifi_ap_dev:  Option<esp_radio::wifi::WifiDevice<'static>> = Some(wifi_ap_raw);
    esp_println::println!("[main] wifi ok");

    let mut boot_wifi_ssid: Option<alloc::string::String> = None;
    let wifi_has_credentials = match wifi_storage::load_wifi_credentials(&mut nvs) {
        Ok(Some((ssid, pass))) => {
            wifi_connect_and_serve_mqtt_config(
                &spawner,
                &mut wifi_controller,
                &mut wifi_sta_dev,
                ssid.as_str(),
                pass.as_str(),
            )
            .await;
            boot_wifi_ssid = Some(ssid);
            true
        }
        Ok(None) => false,
        Err(e) => { log::warn!("WiFi credentials NVS read failed: {:?}", e); false }
    };

    let mut led_state = [false, false];
    let mut prev_led_state = [false, false];
    let (wc, bc) = normal_led_colors(wifi_has_credentials);
    let mut led_ctrl = LedStripController::new(wc, bc);
    let mut buttons = DualKeyButtons::new();
    buttons.sync(|| (key1.is_low(), key2.is_low()));
    let mut btn_events: Vec<ButtonEvent, 8> = Vec::new();

    match spawner.spawn(led_strip::blink_phase_task()) {
        Ok(()) => log::info!("LED strip: blink phase task started"),
        Err(e) => log::warn!(
            "LED strip: blink phase spawn failed ({:?}); Blink mode may not animate",
            e
        ),
    }

    log::info!(
        "M5 Dual Key: buttons gpio {} {}, LED pwr gpio {} (WS2812 data gpio {} TBD)",
        pins::KEY1_GPIO,
        pins::KEY2_GPIO,
        pins::WS2812_PWR_GPIO,
        pins::WS2812_DATA_GPIO
    );
    log::info!("If keys do nothing: set power switch to run (not power-off); keys are active-low (press=low).");
    let sw_state = switches.state();
    log::info!(
        "Switch 1 (gpio {}): {}, Switch 2 (gpio {}): {}",
        pins::SW1_GPIO, if sw_state[0] { 1 } else { 0 },
        pins::SW2_GPIO, if sw_state[1] { 1 } else { 0 },
    );
    // Start BLE HID before the status summary so get_or_create_local_ble_addr runs first.
    if let Some(bt_periph) = bt.take() {
        match esp_radio::ble::controller::BleConnector::new(
            radio,
            bt_periph,
            esp_radio::ble::Config::default(),
        ) {
            Ok(c) => {
                ble_hid::init_connector(c);
                let rng = esp_hal::rng::Rng::new();
                let mut rng = esp_prov::CryptoRngWrap(rng);
                let local_ble_addr = ble_hid::get_or_create_local_ble_addr(&mut nvs, &mut rng);
                let bond_label = if boot_bond_info.is_some() { "bonded" } else { "fresh pair" };
                match spawner.spawn(ble_hid_host_task(rng, boot_bond_info, local_ble_addr)) {
                    Ok(()) => log::info!("[ble_hid] host task spawned ({})", bond_label),
                    Err(e) => log::error!("[ble_hid] spawn failed: {:?}", e),
                }
            }
            Err(e) => log::warn!("[ble_hid] BLE connector init failed: {:?}", e),
        }
    }

    // ── Boot status summary ───────────────────────────────────────────────────
    match boot_wifi_ssid {
        Some(ref s) => log::info!("[status] WiFi:  credentials saved for '{}' — connecting…", s.as_str()),
        None        => log::info!("[status] WiFi:  no credentials — hold button 1 to provision"),
    }
    if ble_hid::is_bt_bonded() {
        log::info!("[status] BT HID: bonded — DualKey will reconnect to paired host");
    } else {
        log::info!("[status] BT HID: not bonded — hold button 2 to pair");
    }

    let mut prev_led_strip_status = led_ctrl.status();
    // True while the user has requested a fresh BLE pair and pairing has not yet completed.
    // Keeps both LEDs blinking blue until the bond is established.
    let mut in_ble_repaire_mode = false;
    esp_println::println!("[main] entering loop");

    loop {
        {
            buttons.poll(|| (key1.is_low(), key2.is_low()), BUTTON_POLL_MS, true, &mut btn_events);
            for ev in btn_events.iter() {
                match *ev {
                    ButtonEvent::PressEdge(i) => {
                        let i = i as usize;
                        led_state[i] = !led_state[i];
                        log::info!("Button {} pressed", i + 1);
                        mqtt::publish_button_press(i as u8);
                        // Always queue — if disconnected the device is fast-advertising and
                        // Windows will reconnect within ~1 s, then drain the queued key.
                        ble_hid::send_hid_key(i as u8);
                    }
                    ButtonEvent::BothLongHold => {
                        // Factory reset: clear WiFi credentials + BLE bond, then reboot.
                        log::warn!("Factory reset: clearing WiFi credentials and BLE bond from NVS, rebooting...");
                        if let Err(e) = wifi_storage::forget_wifi_credentials(&mut nvs) {
                            log::warn!("Factory reset: WiFi clear failed: {:?}", e);
                        }
                        if let Err(e) = ble_hid::forget_bt_bond_nvs(&mut nvs) {
                            log::warn!("Factory reset: BLE bond clear failed: {:?}", e);
                        }
                        Timer::after(Duration::from_millis(200)).await;
                        software_reset();
                    }
                    ButtonEvent::SingleLongHold(0) => {
                        // Button 1: WiFi provisioning — both SoftAP and BLE GATT run concurrently.
                        // Kill BLE HID first so the radio is free for BLE provisioning.
                        log::info!("Entering provisioning mode (button 1) — stopping BLE HID…");
                        ble_hid::signal_provisioning_start();

                        // Wait for the HID task to exit and release the BLE radio (≤1 s).
                        use embassy_futures::select::{select, Either};
                        match select(
                            ble_hid::HID_DONE.wait(),
                            Timer::after(Duration::from_secs(1)),
                        ).await {
                            Either::First(_) => log::info!("[prov] BLE HID exited — radio free"),
                            Either::Second(_) => log::warn!("[prov] BLE HID exit timeout — proceeding"),
                        }

                        if let Some(ap_dev) = wifi_ap_dev.take() {
                            let ble_prov_adapter = ble_hid::make_ble_prov_adapter();
                            let mut rng_ble  = esp_prov::CryptoRngWrap(esp_hal::rng::Rng::new());
                            let mut rng_wifi = esp_prov::CryptoRngWrap(esp_hal::rng::Rng::new());

                            // Both transports race; first to deliver credentials wins.
                            let creds = match select(
                                esp_prov::ble_prov::run(ble_prov_adapter, &mut rng_ble),
                                esp_prov::wifi_ap::run(
                                    &mut wifi_controller,
                                    ap_dev,
                                    &spawner,
                                    &mut rng_wifi,
                                    &key1,
                                    &mut ws2812,
                                ),
                            ).await {
                                Either::First(c)  => { log::info!("[prov] BLE transport won");    c }
                                Either::Second(c) => { log::info!("[prov] SoftAP transport won"); c }
                            };

                            if let Some((ssid, pass)) = creds {
                                log::info!("[prov] credentials received — saving to NVS");
                                if let Err(e) = wifi_storage::save_wifi_credentials(&mut nvs, ssid.as_str(), pass.as_str()) {
                                    log::warn!("[prov] NVS save failed: {:?}", e);
                                }
                            } else {
                                log::info!("[prov] provisioning ended without credentials");
                            }
                            ble_hid::drain_bt_bond_save(&mut nvs);
                            ble_hid::drain_bond_info_save(&mut nvs);
                            // `embassy_futures::select` already dropped the losing future; BLE/AP
                            // stacks are torn down before we get here — see `[ble_prov] ix:` logs.
                            //
                            // `esp_prov` does not reset; only this app decides what happens next.
                            // For now: no reboot — let the provisioning app confirm success first.
                            log::info!("[prov] provisioning done — NOT rebooting (debug); power-cycle to apply credentials");
                        } else {
                            log::warn!("[prov] AP interface already used this session; factory reset to re-provision");
                        }
                    }
                    ButtonEvent::SingleLongHold(_key) => {
                        // Button 2 alone: re-pair BT. Clear the bond and signal the HID task
                        // to restart its stack with a new address — no reboot required.
                        // Setting in_ble_repaire_mode = true is enough; update_led() will pick
                        // it up on the next tick and start blinking blue.
                        log::info!("BT re-pair: clearing bond — remove 'DualKey' from Windows Bluetooth and pair fresh");
                        ble_hid::drain_bt_bond_save(&mut nvs);
                        ble_hid::drain_bond_info_save(&mut nvs);
                        if let Err(e) = ble_hid::forget_bt_bond_nvs(&mut nvs) {
                            log::warn!("BT re-pair: NVS clear failed: {:?}", e);
                        }
                        let mut rng2 = esp_prov::CryptoRngWrap(esp_hal::rng::Rng::new());
                        let new_addr = ble_hid::get_or_create_local_ble_addr(&mut nvs, &mut rng2);
                        ble_hid::signal_repaire(new_addr);
                        in_ble_repaire_mode = true;
                    }
                }
            }

            {
                // Safety: `lock_mut` is not re-entered from this closure.
                unsafe {
                    mqtt::config_http::MQTT_CONFIG_SAVE.lock_mut(|slot| {
                        if let Some(cfg) = slot.take() {
                            if let Err(e) = mqtt::config_page::save_mqtt_config(&mut nvs, &cfg) {
                                log::warn!("MQTT config NVS save failed: {:?}", e);
                            }
                        }
                    });
                }
                ble_hid::drain_bt_bond_save(&mut nvs);
                ble_hid::drain_bond_info_save(&mut nvs);
                for i in 0..2 {
                    if led_state[i] != prev_led_state[i] {
                        mqtt::publish_led_state(i as u8, led_state[i]);
                        prev_led_state[i] = led_state[i];
                    }
                }
                if in_ble_repaire_mode && ble_hid::is_bt_bonded() {
                    in_ble_repaire_mode = false;
                }
                update_led(&mut led_ctrl, wifi_has_credentials, in_ble_repaire_mode);
                mqtt::mqtt_tick(false);
            }
            Timer::after(Duration::from_millis(BUTTON_POLL_MS as u64)).await;
        }

        // Switch 0→1 transition log (static hardware switches, not frequent).
        for (i, rose) in switches.poll(|| [sw1.is_high(), sw2.is_high()]).iter().enumerate() {
            if *rose {
                log::info!("Switch {} changed: 0 → 1 (gpio {})", i + 1, if i == 0 { pins::SW1_GPIO } else { pins::SW2_GPIO });
            }
        }

        let st = led_ctrl.status();
        if st != prev_led_strip_status {
            log::info!("LED strip status: {:?}", st);
            prev_led_strip_status = st;
        }
        led_pwr.set_high();
        let _ = ws2812.write(led_ctrl.frame(&led_state).iter().copied());
    }
}

/// Spawned task: BLE HID keyboard (HOGP). Handles both bonded reconnect and fresh pairing,
/// and restarts the stack in-place when the user requests a fresh pair via `signal_repaire`.
#[embassy_executor::task]
async fn ble_hid_host_task(
    mut rng: esp_prov::CryptoRngWrap<esp_hal::rng::Rng>,
    bond_info: Option<trouble_host::BondInformation>,
    local_addr: [u8; 6],
) {
    ble_hid::run_hid_host_task(&mut rng, bond_info, local_addr).await;
}

