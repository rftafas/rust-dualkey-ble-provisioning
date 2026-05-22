//! M5 Dual Key pinout and GPIO types.
//! Pinout from M5DualKey-UserDemo / Chain DualKey docs:
//! - KEY_1 = GPIO 0, KEY_2 = GPIO 17
//! - WS2812 data = GPIO 21, WS2812_PWR = GPIO 40

pub const KEY1_GPIO: u8 = 0;
pub const KEY2_GPIO: u8 = 17;
pub const WS2812_DATA_GPIO: u8 = 21;
pub const WS2812_PWR_GPIO: u8 = 40;

/// Physical slide/DIP switches — active high (switch ON drives pin to VCC; pull-down holds 0 when OFF).
pub const SW1_GPIO: u8 = 8;
pub const SW2_GPIO: u8 = 7;
