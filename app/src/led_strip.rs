//! Two-pixel WS2812 strip: commands (color, ON, OFF, Toggle, Blink) and autonomous blink timing.
//!
//! Last command wins. **Toggle** while blinking forces **OFF** (solid). Reported status: On, Off, Blinking.
//! The app calls [`LedStripController::frame`] each paint; blink phase is driven by [`blink_phase_task`].
//!
//! ## LED assignment
//! - Pixel 0 (button-1 / key1 side): **WiFi status** — red = no creds, yellow = creds but offline, green = online.
//! - Pixel 1 (button-2 / key2 side): **BT status**   — red = not paired, yellow = paired/disconnected, green = paired+connected.
//! - Provisioning / pairing mode: **both pixels blink blue** via [`LedCommand::Blink`] + [`PAIRING_BLUE`].
//!
//! ## Architecture rule
//! `LedStripController` is the **single authority** for LED state.  Only `update_led()` in
//! `main.rs` may call [`LedStripController::apply`]; button handlers and event paths must
//! only update application-state flags.  `ws2812` is an exception: `wifi_ap::run()` borrows
//! it directly while blocking `main`, but the next `update_led()` tick restores state on return.

use core::sync::atomic::{AtomicBool, Ordering};

use embassy_time::{Duration, Timer};
use rgb::Grb;

/// Half-period of blink (ms); full cycle = 2× this value.
pub const BLINK_HALF_MS: u32 = 400;

// ── Colour palette ────────────────────────────────────────────────────────────

/// Blue used for WiFi provisioning / BT pairing feedback.
pub const PAIRING_BLUE: Grb<u8> = Grb { g: 0, r: 0, b: 48 };
pub const RED:    Grb<u8> = Grb { g: 0,  r: 48, b: 0 };
pub const YELLOW: Grb<u8> = Grb { g: 32, r: 48, b: 0 };
pub const GREEN:  Grb<u8> = Grb { g: 50, r: 0,  b: 0 };
pub const BLACK:  Grb<u8> = Grb { g: 0,  r: 0,  b: 0 };

// ── Per-LED status colours ────────────────────────────────────────────────────

/// Colour for the WiFi LED (pixel 0 / button-1 side).
///
/// - `has_credentials && has_ipv4` → green (online)
/// - `has_credentials && !has_ipv4` → yellow (provisioned, connecting / offline)
/// - `!has_credentials` → red (never provisioned)
pub fn wifi_led_color(has_credentials: bool, has_ipv4: bool) -> Grb<u8> {
    if has_ipv4            { GREEN  }
    else if has_credentials { YELLOW }
    else                   { RED    }
}

/// Colour for the BT LED (pixel 1 / button-2 side).
///
/// - `bonded && connected` → green
/// - `bonded && !connected` → yellow
/// - `!bonded` → red
pub fn bt_led_color(bonded: bool, connected: bool) -> Grb<u8> {
    if connected   { GREEN  }
    else if bonded { YELLOW }
    else           { RED    }
}

// ── Blink phase task ──────────────────────────────────────────────────────────

static BLINK_PHASE: AtomicBool = AtomicBool::new(false);

#[embassy_executor::task]
pub async fn blink_phase_task() {
    loop {
        Timer::after(Duration::from_millis(BLINK_HALF_MS as u64)).await;
        BLINK_PHASE.fetch_xor(true, Ordering::Relaxed);
    }
}

#[inline]
pub fn blink_phase_lit() -> bool {
    BLINK_PHASE.load(Ordering::Relaxed)
}

// ── Controller ────────────────────────────────────────────────────────────────

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LedStripStatus {
    Off,
    On,
    Blinking,
}

/// Strip commands.
#[derive(Clone, Copy, Debug)]
#[allow(dead_code)]
pub enum LedCommand {
    /// Set a uniform colour for both LEDs (use before [`Blink`] for provisioning/pairing).
    SetColor(Grb<u8>),
    /// Set independent colours: `(key1/WiFi, key2/BT)`.
    SetColorPer(Grb<u8>, Grb<u8>),
    On,
    Off,
    Toggle,
    Blink,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum OutputMode {
    Solid,
    Blinking,
}

/// Drives both WS2812 pixels from one logical strip state.
///
/// `colors[0]` → key1 / WiFi pixel.  `colors[1]` → key2 / BT pixel.
pub struct LedStripController {
    colors: [Grb<u8>; 2],
    solid_lit: bool,
    mode: OutputMode,
}

impl LedStripController {
    pub fn new(color1: Grb<u8>, color2: Grb<u8>) -> Self {
        Self { colors: [color1, color2], solid_lit: true, mode: OutputMode::Solid }
    }

    pub fn status(&self) -> LedStripStatus {
        match self.mode {
            OutputMode::Blinking => LedStripStatus::Blinking,
            OutputMode::Solid if self.solid_lit => LedStripStatus::On,
            OutputMode::Solid => LedStripStatus::Off,
        }
    }

    /// Apply a command; later commands override earlier state (no queue).
    pub fn apply(&mut self, cmd: LedCommand) {
        match cmd {
            LedCommand::SetColor(c) => self.colors = [c, c],
            LedCommand::SetColorPer(c1, c2) => self.colors = [c1, c2],
            LedCommand::On => {
                self.mode = OutputMode::Solid;
                self.solid_lit = true;
            }
            LedCommand::Off => {
                self.mode = OutputMode::Solid;
                self.solid_lit = false;
            }
            LedCommand::Toggle => {
                if self.mode == OutputMode::Blinking {
                    self.mode = OutputMode::Solid;
                    self.solid_lit = false;
                } else {
                    self.solid_lit = !self.solid_lit;
                }
            }
            LedCommand::Blink => {
                self.mode = OutputMode::Blinking;
            }
        }
    }

    /// Two pixels: physical order LED2, LED1 → `[key2_pixel, key1_pixel]`.
    pub fn frame(&self, key_logical_on: &[bool; 2]) -> [Grb<u8>; 2] {
        match self.mode {
            OutputMode::Blinking => {
                // Blink mode: both pixels use colors[0] (set via SetColor in pairing/prov flow).
                let c = if blink_phase_lit() { self.colors[0] } else { BLACK };
                [c, c]
            }
            OutputMode::Solid => {
                if !self.solid_lit {
                    return [BLACK; 2];
                }
                // Physical order: [key2 pixel, key1 pixel].
                // colors[0] = key1/WiFi, colors[1] = key2/BT.
                [
                    scale_grb(self.colors[1], key_logical_on[1]),
                    scale_grb(self.colors[0], key_logical_on[0]),
                ]
            }
        }
    }
}

fn scale_grb(c: Grb<u8>, led_on: bool) -> Grb<u8> {
    let numer = if led_on { 255u16 } else { 55u16 };
    Grb {
        g: ((c.g as u16) * numer / 255) as u8,
        r: ((c.r as u16) * numer / 255) as u8,
        b: ((c.b as u16) * numer / 255) as u8,
    }
}
