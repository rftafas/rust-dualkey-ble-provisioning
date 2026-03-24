//! Two active-low keys: press edges and long-hold gestures. The app consumes [`ButtonEvent`] and decides policy.
//!
//! ## Architecture rule
//! [`DualKeyButtons`] is the **single authority** for button state.  `main` passes a
//! `read: impl Fn() -> (bool, bool)` closure to [`DualKeyButtons::poll`] and
//! [`DualKeyButtons::sync`]; GPIO reads happen exclusively inside those calls.
//! No raw `key.is_low()` calls should appear outside this module boundary.

use heapless::Vec;

/// Long-hold threshold: button 1 alone = WiFi provisioning, button 2 alone = BT pairing, both = factory reset.
pub const LONG_HOLD_MS: u32 = 3_000;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ButtonEvent {
    /// Falling edge on key (0 = key1, 1 = key2) — use for toggle / MQTT PRESS.
    PressEdge(u8),
    /// Both held ≥ [`LONG_HOLD_MS`]; emitted once per gesture until both released.
    BothLongHold,
    /// One key held ≥ [`LONG_HOLD_MS`] without the other; emitted once per gesture.
    SingleLongHold(u8),
}

/// Two active-high slide/DIP switches with 0→1 edge detection.
///
/// `main` passes a `read: impl Fn() -> [bool; 2]` closure; GPIO reads happen only inside
/// [`SlideSwitches::new`] and [`SlideSwitches::poll`].
pub struct SlideSwitches {
    prev: [bool; 2],
}

impl SlideSwitches {
    /// Snapshot initial pin state so the first `poll` call does not produce false rising edges.
    pub fn new(read: impl Fn() -> [bool; 2]) -> Self {
        Self { prev: read() }
    }

    /// Sample switches via `read`, advance state, and return a `[bool; 2]` where `true` means
    /// a 0→1 rising edge occurred on that switch this tick.
    pub fn poll(&mut self, read: impl Fn() -> [bool; 2]) -> [bool; 2] {
        let now = read();
        let mut rose = [false; 2];
        for i in 0..2 {
            if !self.prev[i] && now[i] {
                rose[i] = true;
            }
            self.prev[i] = now[i];
        }
        rose
    }

    /// Current (last-sampled) state of both switches.
    pub fn state(&self) -> [bool; 2] {
        self.prev
    }
}

pub struct DualKeyButtons {
    prev_k1: bool,
    prev_k2: bool,
    both_ms: u32,
    single_ms: u32,
    single_key: Option<u8>,
    both_fired: bool,
    single_fired: bool,
}

impl DualKeyButtons {
    pub fn new() -> Self {
        Self {
            prev_k1: false,
            prev_k2: false,
            both_ms: 0,
            single_ms: 0,
            single_key: None,
            both_fired: false,
            single_fired: false,
        }
    }

    /// Call after GPIO init so the first poll does not generate false press edges.
    pub fn sync(&mut self, read: impl Fn() -> (bool, bool)) {
        let (k1_low, k2_low) = read();
        self.prev_k1 = k1_low;
        self.prev_k2 = k2_low;
    }

    /// Sample the keys via `read`, advance the state machine, and append any new events to `out`.
    /// When `gestures` is false (e.g. provisioning / BT pairing), only sync edges and clear hold state.
    pub fn poll(
        &mut self,
        read: impl Fn() -> (bool, bool),
        poll_ms: u32,
        gestures: bool,
        out: &mut Vec<ButtonEvent, 8>,
    ) {
        let (k1_low, k2_low) = read();
        out.clear();

        if !gestures {
            self.prev_k1 = k1_low;
            self.prev_k2 = k2_low;
            self.both_ms = 0;
            self.single_ms = 0;
            self.single_key = None;
            self.both_fired = false;
            self.single_fired = false;
            return;
        }

        if k1_low && !self.prev_k1 {
            let _ = out.push(ButtonEvent::PressEdge(0));
        }
        if k2_low && !self.prev_k2 {
            let _ = out.push(ButtonEvent::PressEdge(1));
        }
        self.prev_k1 = k1_low;
        self.prev_k2 = k2_low;

        let both = k1_low && k2_low;
        let xor = k1_low ^ k2_low;

        if both {
            self.both_ms = self.both_ms.saturating_add(poll_ms);
            self.single_ms = 0;
            self.single_key = None;
            self.single_fired = false;
            if !self.both_fired && self.both_ms >= LONG_HOLD_MS {
                self.both_fired = true;
                let _ = out.push(ButtonEvent::BothLongHold);
            }
        } else if xor {
            let key = if k1_low { 0u8 } else { 1u8 };
            if self.single_key != Some(key) {
                self.single_key = Some(key);
                self.single_ms = poll_ms;
                self.single_fired = false;
            } else {
                self.single_ms = self.single_ms.saturating_add(poll_ms);
            }
            self.both_ms = 0;
            self.both_fired = false;
            if !self.single_fired && self.single_ms >= LONG_HOLD_MS {
                self.single_fired = true;
                let _ = out.push(ButtonEvent::SingleLongHold(key));
            }
        } else {
            self.both_ms = 0;
            self.single_ms = 0;
            self.single_key = None;
            self.both_fired = false;
            self.single_fired = false;
        }
    }
}
