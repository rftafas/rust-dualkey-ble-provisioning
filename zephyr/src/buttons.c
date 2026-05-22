/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "buttons.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/autoconf.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_PLATFORM
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#if IS_ENABLED(CONFIG_BUTTONS_IRQ_PROV_CANCEL)
#include "esp_prov/esp_prov.h"
#endif

LOG_MODULE_REGISTER(buttons);

static const struct gpio_dt_spec sw0 = GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios);
static const struct gpio_dt_spec sw1 = GPIO_DT_SPEC_GET(DT_ALIAS(sw1), gpios);

struct button_fsm {
	bool prev_k1;
	bool prev_k2;
	uint32_t both_ms;
	uint32_t single_ms;
	uint8_t single_key;
	bool both_fired;
	bool single_fired;
	/** Last k_uptime_get_32() when we emitted BUTTON_EV_PRESS_EDGE for each key (debounce). */
	uint32_t last_press_edge_ms[2];
};

#define SINGLE_NONE 0xFFU

static struct button_fsm s_fsm;

#if IS_ENABLED(CONFIG_BUTTONS_IRQ_PROV_CANCEL)
static atomic_t s_prov_active = ATOMIC_INIT(0);

#if IS_ENABLED(CONFIG_BUTTONS_DEBUG_GPIO_IRQ)
static atomic_t s_prov_irq_edge_count = ATOMIC_INIT(0);
static atomic_t s_prov_irq_last_pins = ATOMIC_INIT(0);
static uint32_t s_prov_irq_log_last_ms;

static struct gpio_callback s_prov_cancel_cb;
#if !IS_ENABLED(CONFIG_BUTTONS_IGNORE_KEY2)
static struct gpio_callback s_prov_cancel_cb_sw1;
#endif

static struct k_work s_prov_irq_log_work;

static void prov_irq_log_work_fn(struct k_work *work)
{
	ARG_UNUSED(work);

	gpio_port_pins_t p = (gpio_port_pins_t)atomic_get(&s_prov_irq_last_pins);
	char which[24] = "unknown";

	if ((p & BIT(sw0.pin)) != 0U) {
		if ((p & BIT(sw1.pin)) != 0U) {
			(void)snprintf(which, sizeof(which), "sw0+sw1");
		} else {
			(void)snprintf(which, sizeof(which), "sw0");
		}
	} else if ((p & BIT(sw1.pin)) != 0U) {
		(void)snprintf(which, sizeof(which), "sw1");
	}

	LOG_INF("GPIO IRQ %s edges=%u prov_active=%d", which,
		(unsigned int)atomic_get(&s_prov_irq_edge_count), (int)atomic_get(&s_prov_active));
	s_prov_irq_log_last_ms = k_uptime_get_32();
}

static void prov_cancel_gpio_cb(const struct device *port, struct gpio_callback *cb,
				gpio_port_pins_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);

	uint32_t now = k_uptime_get_32();

	(void)atomic_inc(&s_prov_irq_edge_count);
	atomic_set(&s_prov_irq_last_pins, (atomic_val_t)pins);
	if (s_prov_irq_log_last_ms == 0U || now - s_prov_irq_log_last_ms >= 200U) {
		(void)k_work_submit(&s_prov_irq_log_work);
	}

	if (atomic_get(&s_prov_active) == 0) {
		return;
	}
	/* Same gate as main-thread short press: noise / chatter on BOOT can fire dozens of
	 * edges during SoftAP bring-up -- each would call esp_prov_cancel_isr() without this.
	 */
	if (!esp_prov_user_cancel_may_run()) {
		return;
	}
	esp_prov_cancel_isr();
}
#else /* !CONFIG_BUTTONS_DEBUG_GPIO_IRQ */

static struct gpio_callback s_prov_cancel_cb;
#if !IS_ENABLED(CONFIG_BUTTONS_IGNORE_KEY2)
static struct gpio_callback s_prov_cancel_cb_sw1;
#endif

static void prov_cancel_gpio_cb(const struct device *port, struct gpio_callback *cb,
				gpio_port_pins_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	ARG_UNUSED(pins);

	if (atomic_get(&s_prov_active) == 0) {
		return;
	}
	if (!esp_prov_user_cancel_may_run()) {
		return;
	}
	esp_prov_cancel_isr();
}
#endif /* CONFIG_BUTTONS_DEBUG_GPIO_IRQ */

#endif /* CONFIG_BUTTONS_IRQ_PROV_CANCEL */

void buttons_provisioning_active_set(bool active)
{
#if IS_ENABLED(CONFIG_BUTTONS_IRQ_PROV_CANCEL)
	atomic_set(&s_prov_active, active ? 1 : 0);
#else
	ARG_UNUSED(active);
#endif
}

static void fsm_init(struct button_fsm *b)
{
	b->prev_k1 = false;
	b->prev_k2 = false;
	b->both_ms = 0U;
	b->single_ms = 0U;
	b->single_key = SINGLE_NONE;
	b->both_fired = false;
	b->single_fired = false;
	b->last_press_edge_ms[0] = 0U;
	b->last_press_edge_ms[1] = 0U;
}

static void fsm_sync(struct button_fsm *b, bool k1_pressed, bool k2_pressed)
{
	b->prev_k1 = k1_pressed;
	b->prev_k2 = k2_pressed;
}

static void fsm_poll(struct button_fsm *b, bool k1_pressed, bool k2_pressed, uint32_t poll_ms,
		     bool gestures, button_event_t *ev_out, size_t ev_cap, size_t *ev_count)
{
	*ev_count = 0U;

	if (!gestures) {
		b->prev_k1 = k1_pressed;
		b->prev_k2 = k2_pressed;
		b->both_ms = 0U;
		b->single_ms = 0U;
		b->single_key = SINGLE_NONE;
		b->both_fired = false;
		b->single_fired = false;
		b->last_press_edge_ms[0] = 0U;
		b->last_press_edge_ms[1] = 0U;
		return;
	}

	if (CONFIG_BUTTONS_DEBOUNCE_MS > 0) {
		uint32_t now = k_uptime_get_32();

		if (k1_pressed && !b->prev_k1 && *ev_count < ev_cap) {
			if (b->last_press_edge_ms[0] == 0U ||
			    (now - b->last_press_edge_ms[0]) >= (uint32_t)CONFIG_BUTTONS_DEBOUNCE_MS) {
				ev_out[(*ev_count)++] = BUTTON_EV_PRESS_EDGE_0;
				b->last_press_edge_ms[0] = now;
			}
		}
		if (k2_pressed && !b->prev_k2 && *ev_count < ev_cap) {
			if (b->last_press_edge_ms[1] == 0U ||
			    (now - b->last_press_edge_ms[1]) >= (uint32_t)CONFIG_BUTTONS_DEBOUNCE_MS) {
				ev_out[(*ev_count)++] = BUTTON_EV_PRESS_EDGE_1;
				b->last_press_edge_ms[1] = now;
			}
		}
	} else {
		if (k1_pressed && !b->prev_k1 && *ev_count < ev_cap) {
			ev_out[(*ev_count)++] = BUTTON_EV_PRESS_EDGE_0;
		}
		if (k2_pressed && !b->prev_k2 && *ev_count < ev_cap) {
			ev_out[(*ev_count)++] = BUTTON_EV_PRESS_EDGE_1;
		}
	}
	b->prev_k1 = k1_pressed;
	b->prev_k2 = k2_pressed;

	const bool both = k1_pressed && k2_pressed;
	const bool xor = k1_pressed ^ k2_pressed;

	if (both) {
		b->both_ms = (b->both_ms > UINT32_MAX - poll_ms) ? UINT32_MAX : b->both_ms + poll_ms;
		b->single_ms = 0U;
		b->single_key = SINGLE_NONE;
		b->single_fired = false;
		if (!b->both_fired && b->both_ms >= BUTTONS_LONG_HOLD_MS) {
			b->both_fired = true;
			if (*ev_count < ev_cap) {
				ev_out[(*ev_count)++] = BUTTON_EV_BOTH_LONG;
			}
		}
	} else if (xor) {
		const uint8_t key = k1_pressed ? 0U : 1U;

		if (b->single_key != key) {
			b->single_key = key;
			b->single_ms = poll_ms;
			b->single_fired = false;
		} else {
			b->single_ms =
				(b->single_ms > UINT32_MAX - poll_ms) ? UINT32_MAX : b->single_ms + poll_ms;
		}
		b->both_ms = 0U;
		b->both_fired = false;
		if (!b->single_fired && b->single_ms >= BUTTONS_LONG_HOLD_MS) {
			b->single_fired = true;
			if (*ev_count < ev_cap) {
				ev_out[(*ev_count)++] =
					(key == 0U) ? BUTTON_EV_SINGLE_LONG_0 : BUTTON_EV_SINGLE_LONG_1;
			}
		}
	} else {
		b->both_ms = 0U;
		b->single_ms = 0U;
		b->single_key = SINGLE_NONE;
		b->both_fired = false;
		b->single_fired = false;
	}
}

/* DT uses GPIO_ACTIVE_LOW; after configure, gpio_pin_get_dt() is 1 == pressed (logical active). */
static bool pin_pressed(const struct gpio_dt_spec *spec)
{
	int v = gpio_pin_get_dt(spec);

	return v > 0;
}

static void read_keys(bool *k1_pressed, bool *k2_pressed)
{
	*k1_pressed = pin_pressed(&sw0);
	*k2_pressed = pin_pressed(&sw1);

#if IS_ENABLED(CONFIG_BUTTONS_IGNORE_KEY2)
	*k2_pressed = false;
#endif
}

int buttons_init(void)
{
	if (!gpio_is_ready_dt(&sw0) || !gpio_is_ready_dt(&sw1)) {
		LOG_ERR("GPIO keys not ready");
		return -ENODEV;
	}
	if (gpio_pin_configure_dt(&sw0, GPIO_INPUT) != 0 ||
	    gpio_pin_configure_dt(&sw1, GPIO_INPUT) != 0) {
		LOG_ERR("GPIO configure failed");
		return -EIO;
	}

	fsm_init(&s_fsm);

	LOG_DBG("sw0(logical 1=pressed)=%d sw1=%d", gpio_pin_get_dt(&sw0), gpio_pin_get_dt(&sw1));

#if IS_ENABLED(CONFIG_BUTTONS_IRQ_PROV_CANCEL)
	{
		int err;

#if IS_ENABLED(CONFIG_BUTTONS_DEBUG_GPIO_IRQ)
		k_work_init(&s_prov_irq_log_work, prov_irq_log_work_fn);
#endif

#if IS_ENABLED(CONFIG_BUTTONS_IGNORE_KEY2)
		gpio_init_callback(&s_prov_cancel_cb, prov_cancel_gpio_cb, BIT(sw0.pin));
		err = gpio_add_callback(sw0.port, &s_prov_cancel_cb);
		if (err != 0) {
			LOG_ERR("gpio_add_callback sw0: %d", err);
			return err;
		}
#else
		if (sw0.port == sw1.port) {
			gpio_init_callback(&s_prov_cancel_cb, prov_cancel_gpio_cb,
					   BIT(sw0.pin) | BIT(sw1.pin));
			err = gpio_add_callback(sw0.port, &s_prov_cancel_cb);
		} else {
			gpio_init_callback(&s_prov_cancel_cb, prov_cancel_gpio_cb, BIT(sw0.pin));
			gpio_init_callback(&s_prov_cancel_cb_sw1, prov_cancel_gpio_cb, BIT(sw1.pin));
			err = gpio_add_callback(sw0.port, &s_prov_cancel_cb);
			if (err == 0) {
				err = gpio_add_callback(sw1.port, &s_prov_cancel_cb_sw1);
			}
		}
		if (err != 0) {
			LOG_ERR("gpio_add_callback: %d", err);
			return err;
		}
#endif
		/* Physical falling edge: pull-up + active-low (DT) -> press drives the pin low.
		 * Prefer this over GPIO_INT_EDGE_TO_ACTIVE: logical "active" edge on ESP32 gpio
		 * + ACTIVE_LOW has been unreliable for firing the ISR on some builds.
		 */
		if (gpio_pin_interrupt_configure_dt(&sw0, GPIO_INT_EDGE_FALLING) != 0) {
			LOG_ERR("gpio irq sw0");
			return -EIO;
		}
#if !IS_ENABLED(CONFIG_BUTTONS_IGNORE_KEY2)
		if (gpio_pin_interrupt_configure_dt(&sw1, GPIO_INT_EDGE_FALLING) != 0) {
			LOG_ERR("gpio irq sw1");
			return -EIO;
		}
#endif
		LOG_INF("buttons: IRQ prov-cancel on GPIO falling edge (BOOT=key1); esp_prov_cancel_isr");
	}
#endif

	return 0;
}

void buttons_resync(void)
{
	bool k1, k2;

	read_keys(&k1, &k2);
	fsm_sync(&s_fsm, k1, k2);
}

void buttons_poll(uint32_t poll_interval_ms, bool gestures_enabled, button_event_t *events_out,
		  size_t events_cap, size_t *n_events_out)
{
	bool k1, k2;

	read_keys(&k1, &k2);
	fsm_poll(&s_fsm, k1, k2, poll_interval_ms, gestures_enabled, events_out, events_cap,
		 n_events_out);
}
