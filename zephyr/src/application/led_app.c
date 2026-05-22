/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * WS2812: LED strip renderer -- modals + commanded per-pixel RGB + per-key dim.
 */

#include "led_app.h"

#include <string.h>

#include <zephyr/autoconf.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/kernel.h>
#include <zephyr/irq.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_PLATFORM
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(led_app);

/* Blue blink half-period for provisioning / BT pairing modals (was DUALKEY_LED_BLINK_MS). */
#define DUALKEY_LED_BLINK_MS 250

#if IS_ENABLED(CONFIG_DUALKEY_LED_COMMAND_TRACE)
#define LED_CMD_TRACE(...) LOG_DBG(__VA_ARGS__)
#else
#define LED_CMD_TRACE(...) ((void)0)
#endif

#define STRIP_NODE  DT_ALIAS(led_strip)
#define STRIP_PIXEL (DT_PROP(STRIP_NODE, chain_length))

#if !DT_NODE_HAS_STATUS(STRIP_NODE, okay)
#error "Devicetree alias led-strip required"
#endif

BUILD_ASSERT(STRIP_PIXEL == 2, "DualKey expects a 2-pixel WS2812 chain");

/* Physical strip order vs logical key0=WiFi, key1=BT (chain order swap). */
#define LED_PIXEL_FOR_KEY(k) (1U - (uint8_t)(k))

/* Dim multiplier when logical LED is OFF (~55/255 equivalent). */
#define DIM_NUMER 64U

enum led_ctrl_mode {
	LED_CTRL_SOLID,
	LED_CTRL_BLINK,
};

static const struct device *strip = DEVICE_DT_GET(STRIP_NODE);

static struct led_rgb pixels[STRIP_PIXEL];

static bool s_led_logical_on[2];

/* Per-pixel base RGB commanded by app_coordinator (connectivity); modals override render path. */
static uint8_t s_wifi_r = 80U;
static uint8_t s_wifi_g = 0U;
static uint8_t s_wifi_b = 0U;
static uint8_t s_bt_r = 80U;
static uint8_t s_bt_g = 0U;
static uint8_t s_bt_b = 0U;
#if IS_ENABLED(CONFIG_DUALKEY_LED_COMMAND_TRACE)
static uint8_t s_trace_last_wr, s_trace_last_wg, s_trace_last_wb;
static uint8_t s_trace_last_br, s_trace_last_bg, s_trace_last_bb;
static bool s_trace_conn_init;
#endif

static bool s_solid_lit = true;
static enum led_ctrl_mode s_mode = LED_CTRL_SOLID;

static bool s_prov_modal;
static bool s_bt_pair_modal;
static bool s_blue_phase;
static struct k_work_delayable s_blink_work;

static void blink_fn(struct k_work *work)
{
	ARG_UNUSED(work);

	s_blue_phase = !s_blue_phase;
	(void)k_work_reschedule(&s_blink_work, K_MSEC(DUALKEY_LED_BLINK_MS));
	/* Intentionally do not call render() here: blink_fn runs on the system workqueue, and
	 * render() irq_lock()s around SPI/WS2812 -- that contended with BLE host work on the
	 * same queue and correlated with connect/disconnect churn during SoftAP+BLE prov.
	 * dualkey_led_poll() (main loop) refreshes the strip often enough for the modal.
	 */
}

static void apply_rgb_scaled(struct led_rgb *px, uint8_t r, uint8_t g, uint8_t b, bool key_on)
{
	uint8_t mul = key_on ? 255U : (uint8_t)DIM_NUMER;

	px->r = (uint8_t)((unsigned int)r * mul / 255U);
	px->g = (uint8_t)((unsigned int)g * mul / 255U);
	px->b = (uint8_t)((unsigned int)b * mul / 255U);
}

static void modal_blue_rgb(bool lit, uint8_t *r, uint8_t *g, uint8_t *b)
{
	if (lit) {
		*r = 0U;
		*g = 40U;
		*b = 80U;
	} else {
		*r = 0U;
		*g = 10U;
		*b = 20U;
	}
}

static void frame_to_pixels(void)
{
	unsigned int k;

	if (s_mode == LED_CTRL_BLINK) {
		uint8_t br, bg, bb;

		modal_blue_rgb(s_blue_phase, &br, &bg, &bb);
		for (k = 0U; k < STRIP_PIXEL; k++) {
			apply_rgb_scaled(&pixels[k], br, bg, bb, true);
		}
		return;
	}

	if (!s_solid_lit) {
		memset(pixels, 0, sizeof(pixels));
		return;
	}

	for (k = 0U; k < 2U; k++) {
		struct led_rgb *px = &pixels[LED_PIXEL_FOR_KEY(k)];
		uint8_t r = (k == 0U) ? s_wifi_r : s_bt_r;
		uint8_t g = (k == 0U) ? s_wifi_g : s_bt_g;
		uint8_t b = (k == 0U) ? s_wifi_b : s_bt_b;

		apply_rgb_scaled(px, r, g, b, s_led_logical_on[k]);
	}
}

static void render(void)
{
	if (s_prov_modal || s_bt_pair_modal) {
		s_mode = LED_CTRL_BLINK;
	} else {
		s_mode = LED_CTRL_SOLID;
		s_solid_lit = true;
	}

	frame_to_pixels();

	if (!device_is_ready(strip)) {
		return;
	}
	{
		unsigned int ik = irq_lock();

		(void)led_strip_update_rgb(strip, pixels, STRIP_PIXEL);
		irq_unlock(ik);
	}
}

void dualkey_led_init(void)
{
	LED_CMD_TRACE("cmd: init");
	k_work_init_delayable(&s_blink_work, blink_fn);

	memset(pixels, 0, sizeof(pixels));
	if (device_is_ready(strip)) {
		unsigned int ik = irq_lock();

		(void)led_strip_update_rgb(strip, pixels, STRIP_PIXEL);
		irq_unlock(ik);
	}
}

void dualkey_led_set_provisioning(bool active)
{
	LED_CMD_TRACE("cmd: provisioning active=%d", (int)active);
	s_prov_modal = active;
	if (active) {
		s_blue_phase = true;
		(void)k_work_reschedule(&s_blink_work, K_MSEC(DUALKEY_LED_BLINK_MS));
	} else if (s_bt_pair_modal) {
		(void)k_work_reschedule(&s_blink_work, K_MSEC(DUALKEY_LED_BLINK_MS));
	} else {
		(void)k_work_cancel_delayable(&s_blink_work);
	}
	render();
}

void dualkey_led_set_connectivity_pixels(uint8_t wifi_r, uint8_t wifi_g, uint8_t wifi_b,
					 uint8_t bt_r, uint8_t bt_g, uint8_t bt_b)
{
#if IS_ENABLED(CONFIG_DUALKEY_LED_COMMAND_TRACE)
	if (!s_trace_conn_init || wifi_r != s_trace_last_wr || wifi_g != s_trace_last_wg ||
	    wifi_b != s_trace_last_wb || bt_r != s_trace_last_br || bt_g != s_trace_last_bg ||
	    bt_b != s_trace_last_bb) {
		LED_CMD_TRACE("cmd: connectivity_pixels wifi=%u,%u,%u bt=%u,%u,%u", (unsigned int)wifi_r,
			      (unsigned int)wifi_g, (unsigned int)wifi_b, (unsigned int)bt_r,
			      (unsigned int)bt_g, (unsigned int)bt_b);
		s_trace_last_wr = wifi_r;
		s_trace_last_wg = wifi_g;
		s_trace_last_wb = wifi_b;
		s_trace_last_br = bt_r;
		s_trace_last_bg = bt_g;
		s_trace_last_bb = bt_b;
		s_trace_conn_init = true;
	}
#endif
	s_wifi_r = wifi_r;
	s_wifi_g = wifi_g;
	s_wifi_b = wifi_b;
	s_bt_r = bt_r;
	s_bt_g = bt_g;
	s_bt_b = bt_b;
#if IS_ENABLED(CONFIG_DUALKEY_LOG_LED_CONNECTIVITY_EACH_FRAME)
	LOG_INF("LED: connectivity_pixels wifi=%u,%u,%u bt=%u,%u,%u", (unsigned int)wifi_r,
		(unsigned int)wifi_g, (unsigned int)wifi_b, (unsigned int)bt_r, (unsigned int)bt_g,
		(unsigned int)bt_b);
#endif
	/* Caller (main loop) invokes dualkey_led_poll() immediately after. */
}

void dualkey_led_set_bt_pairing(bool active)
{
	LED_CMD_TRACE("cmd: bt_pairing active=%d", (int)active);
	s_bt_pair_modal = active;
	if (active) {
		s_blue_phase = true;
		(void)k_work_reschedule(&s_blink_work, K_MSEC(DUALKEY_LED_BLINK_MS));
	} else if (s_prov_modal) {
		(void)k_work_reschedule(&s_blink_work, K_MSEC(DUALKEY_LED_BLINK_MS));
	} else {
		(void)k_work_cancel_delayable(&s_blink_work);
	}
	render();
}

void dualkey_led_set_key_logical(uint8_t key_idx, bool on)
{
	if (key_idx > 1U) {
		return;
	}
	LED_CMD_TRACE("cmd: key_logical key=%u on=%d", (unsigned int)key_idx, (int)on);
	s_led_logical_on[key_idx] = on;
	render();
}

void dualkey_led_poll(void)
{
	render();
}

bool dualkey_led_logical_get(uint8_t key_idx)
{
	if (key_idx > 1U) {
		return false;
	}
	return s_led_logical_on[key_idx];
}
