/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * WS2812: LED strip controller (commands + frame) + connectivity hues.
 */

#include "led_app.h"
#include "bt_hid/dualkey_hid.h"

#include <string.h>

#include <zephyr/autoconf.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/kernel.h>
#include <zephyr/irq.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(led_app, CONFIG_LOG_DEFAULT_LEVEL);

#if IS_ENABLED(CONFIG_DUALKEY_LED_COMMAND_TRACE)
#define LED_CMD_TRACE(...) LOG_INF(__VA_ARGS__)
#else
#define LED_CMD_TRACE(...) ((void)0)
#endif

#define STRIP_NODE  DT_ALIAS(led_strip)
#define STRIP_PIXEL (DT_PROP(STRIP_NODE, chain_length))

#if !DT_NODE_HAS_STATUS(STRIP_NODE, okay)
#error "Devicetree alias led-strip required"
#endif

BUILD_ASSERT(STRIP_PIXEL == 2, "DualKey expects a 2-pixel WS2812 chain");

/* Physical strip order vs logical key0=key1/WiFi, key2/BT (chain order swap). */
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

/* Controller state (base hues + solid/blink mode). */
static struct led_rgb s_base[2];
static bool s_solid_lit = true;
static enum led_ctrl_mode s_mode = LED_CTRL_SOLID;

static bool s_prov_modal;
static bool s_bt_pair_modal;
static bool s_wifi_degraded_cmd;
static bool s_blue_phase;
static struct k_work_delayable s_blink_work;

static void blink_fn(struct k_work *work)
{
	ARG_UNUSED(work);

	s_blue_phase = !s_blue_phase;
	(void)k_work_reschedule(&s_blink_work, K_MSEC(CONFIG_DUALKEY_LED_BLINK_MS));
}

static bool sta_has_ipv4(void)
{
	struct net_if *sta = net_if_get_wifi_sta();

	if (sta == NULL) {
		return false;
	}
	return net_if_ipv4_get_global_addr(sta, NET_ADDR_PREFERRED) != NULL;
}

static bool sta_wifi_associated(void)
{
	struct net_if *sta = net_if_get_wifi_sta();
	struct wifi_iface_status st = {0};

	if (sta == NULL) {
		return false;
	}
	if (net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, sta, &st, sizeof(st)) != 0) {
		return false;
	}
	return (st.state >= WIFI_STATE_ASSOCIATED) && (st.state <= WIFI_STATE_COMPLETED);
}

/** Wi‑Fi pixel: green / yellow / red. */
static void wifi_status_rgb(uint8_t *r, uint8_t *g, uint8_t *b)
{
	if (sta_has_ipv4()) {
		s_wifi_degraded_cmd = false;
		*r = 0U;
		*g = 80U;
		*b = 0U;
	} else if (s_wifi_degraded_cmd || sta_wifi_associated()) {
		*r = 80U;
		*g = 80U;
		*b = 0U;
	} else {
		*r = 80U;
		*g = 0U;
		*b = 0U;
	}
}

/** BT pixel: green / yellow / red. */
static void bt_status_rgb(uint8_t *r, uint8_t *g, uint8_t *b)
{
	if (dualkey_hid_is_connected()) {
		*r = 0U;
		*g = 80U;
		*b = 0U;
	} else if (dualkey_hid_is_bonded()) {
		*r = 80U;
		*g = 80U;
		*b = 0U;
	} else {
		*r = 80U;
		*g = 0U;
		*b = 0U;
	}
}

static void apply_rgb_scaled(struct led_rgb *px, uint8_t r, uint8_t g, uint8_t b, bool key_on)
{
	uint8_t mul = key_on ? 255U : (uint8_t)DIM_NUMER;

	px->r = (uint8_t)((unsigned int)r * mul / 255U);
	px->g = (uint8_t)((unsigned int)g * mul / 255U);
	px->b = (uint8_t)((unsigned int)b * mul / 255U);
}

/* Modal pairing blue (both pixels same). */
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

static void led_ctrl_apply_set_color_per(uint8_t r0, uint8_t g0, uint8_t b0, uint8_t r1, uint8_t g1,
					 uint8_t b1)
{
	s_base[0].r = r0;
	s_base[0].g = g0;
	s_base[0].b = b0;
	s_base[1].r = r1;
	s_base[1].g = g1;
	s_base[1].b = b1;
}

static void led_ctrl_apply_on(void)
{
	s_mode = LED_CTRL_SOLID;
	s_solid_lit = true;
}

static void led_ctrl_apply_blink(void)
{
	s_mode = LED_CTRL_BLINK;
}

/** Build pixels[] from controller + per-key logical on. */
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
		uint8_t r = s_base[k].r;
		uint8_t g = s_base[k].g;
		uint8_t b = s_base[k].b;

		apply_rgb_scaled(px, r, g, b, s_led_logical_on[k]);
	}
}

static void render(void)
{
	uint8_t rw, gw, bw, rb, gb, bb;

	if (s_prov_modal || s_bt_pair_modal) {
		led_ctrl_apply_blink();
	} else {
		wifi_status_rgb(&rw, &gw, &bw);
		bt_status_rgb(&rb, &gb, &bb);
		led_ctrl_apply_set_color_per(rw, gw, bw, rb, gb, bb);
		led_ctrl_apply_on();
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
	memset(s_base, 0, sizeof(s_base));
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
		(void)k_work_reschedule(&s_blink_work, K_MSEC(CONFIG_DUALKEY_LED_BLINK_MS));
	} else if (s_bt_pair_modal) {
		(void)k_work_reschedule(&s_blink_work, K_MSEC(CONFIG_DUALKEY_LED_BLINK_MS));
	} else {
		(void)k_work_cancel_delayable(&s_blink_work);
	}
	render();
}

void dualkey_led_set_wifi_degraded(bool degraded)
{
	LED_CMD_TRACE("cmd: wifi_degraded degraded=%d", (int)degraded);
	s_wifi_degraded_cmd = degraded;
	render();
}

void dualkey_led_set_bt_pairing(bool active)
{
	LED_CMD_TRACE("cmd: bt_pairing active=%d", (int)active);
	s_bt_pair_modal = active;
	if (active) {
		s_blue_phase = true;
		(void)k_work_reschedule(&s_blink_work, K_MSEC(CONFIG_DUALKEY_LED_BLINK_MS));
	} else if (s_prov_modal) {
		(void)k_work_reschedule(&s_blink_work, K_MSEC(CONFIG_DUALKEY_LED_BLINK_MS));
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
