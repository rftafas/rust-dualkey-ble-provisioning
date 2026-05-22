/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * WS2812: LED strip renderer -- modals + combined status hue + per-key dim / HA color.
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

#define LED_PIXEL_FOR_KEY(k) (1U - (uint8_t)(k))

#define DIM_NUMER 64U

enum led_ctrl_mode {
	LED_CTRL_SOLID,
	LED_CTRL_BLINK,
};

static const struct device *strip = DEVICE_DT_GET(STRIP_NODE);

static struct led_rgb pixels[STRIP_PIXEL];

static bool s_led_logical_on[2];

static uint8_t s_status_r = 80U;
static uint8_t s_status_g = 0U;
static uint8_t s_status_b = 0U;

static uint8_t s_key_color[2][3];
static bool s_key_color_valid[2];

#if IS_ENABLED(CONFIG_DUALKEY_LED_COMMAND_TRACE)
static uint8_t s_trace_last_r, s_trace_last_g, s_trace_last_b;
static bool s_trace_status_init;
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
		uint8_t r = s_status_r;
		uint8_t g = s_status_g;
		uint8_t b = s_status_b;

		if (s_led_logical_on[k] && s_key_color_valid[k]) {
			r = s_key_color[k][0];
			g = s_key_color[k][1];
			b = s_key_color[k][2];
		}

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

void dualkey_led_set_status_hue(uint8_t r, uint8_t g, uint8_t b)
{
#if IS_ENABLED(CONFIG_DUALKEY_LED_COMMAND_TRACE)
	if (!s_trace_status_init || r != s_trace_last_r || g != s_trace_last_g || b != s_trace_last_b) {
		LED_CMD_TRACE("cmd: status_hue %u,%u,%u", (unsigned int)r, (unsigned int)g,
			      (unsigned int)b);
		s_trace_last_r = r;
		s_trace_last_g = g;
		s_trace_last_b = b;
		s_trace_status_init = true;
	}
#endif
	s_status_r = r;
	s_status_g = g;
	s_status_b = b;
#if IS_ENABLED(CONFIG_DUALKEY_LOG_LED_CONNECTIVITY_EACH_FRAME)
	LOG_INF("LED: status_hue %u,%u,%u", (unsigned int)r, (unsigned int)g, (unsigned int)b);
#endif
}

void dualkey_led_set_key_color(uint8_t key_idx, uint8_t r, uint8_t g, uint8_t b)
{
	if (key_idx > 1U) {
		return;
	}
	s_key_color[key_idx][0] = r;
	s_key_color[key_idx][1] = g;
	s_key_color[key_idx][2] = b;
	s_key_color_valid[key_idx] = true;
	render();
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

/** Legacy API: sets the same combined status hue on both pixels. */
void dualkey_led_set_connectivity_pixels(uint8_t wifi_r, uint8_t wifi_g, uint8_t wifi_b,
					 uint8_t bt_r, uint8_t bt_g, uint8_t bt_b)
{
	ARG_UNUSED(bt_r);
	ARG_UNUSED(bt_g);
	ARG_UNUSED(bt_b);
	dualkey_led_set_status_hue(wifi_r, wifi_g, wifi_b);
}
