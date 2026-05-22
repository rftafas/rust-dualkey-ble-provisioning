/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Espressif MWDT via Zephyr watchdog driver (board: watchdog0 = &wdt0).
 * Feed from a cooperative thread at K_PRIO_COOP(0) so it runs before lower-priority
 * coop work (e.g. BT host) when the scheduler is still making progress. If every
 * thread is stuck, no feed -> hardware reset.
 */

#include "app_wdt.h"

#include <zephyr/autoconf.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_PLATFORM
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(app_wdt);

#if IS_ENABLED(CONFIG_APP_HW_WATCHDOG)

static const struct device *s_wdt;
static int s_wdt_ch = -1;

static K_THREAD_STACK_DEFINE(s_feed_stack, 1024);
static struct k_thread s_feed_thr;

static void wdt_feed_fn(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	while (true) {
		(void)wdt_feed(s_wdt, s_wdt_ch);
		k_sleep(K_MSEC(CONFIG_APP_HW_WATCHDOG_FEED_INTERVAL_MS));
	}
}

void app_hw_watchdog_init(void)
{
	int err;

	s_wdt = DEVICE_DT_GET(DT_ALIAS(watchdog0));
	if (!device_is_ready(s_wdt)) {
		LOG_ERR("watchdog0 not ready");
		return;
	}

	struct wdt_timeout_cfg tcfg = {
		.callback = NULL,
		.flags = WDT_FLAG_RESET_SOC,
		.window = {
			.min = 0U,
			.max = (uint32_t)CONFIG_APP_HW_WATCHDOG_TIMEOUT_MS,
		},
	};

	s_wdt_ch = wdt_install_timeout(s_wdt, &tcfg);
	if (s_wdt_ch < 0) {
		LOG_ERR("wdt_install_timeout failed: %d", s_wdt_ch);
		return;
	}

	err = wdt_setup(s_wdt, WDT_OPT_PAUSE_HALTED_BY_DBG);
	if (err != 0) {
		LOG_ERR("wdt_setup failed: %d", err);
		return;
	}

	k_thread_create(&s_feed_thr, s_feed_stack, K_THREAD_STACK_SIZEOF(s_feed_stack),
			wdt_feed_fn, NULL, NULL, NULL, K_PRIO_COOP(0), 0, K_NO_WAIT);
	k_thread_name_set(&s_feed_thr, "mwdt-feed");

	LOG_INF("MWDT: timeout ~%u ms, feed every %u ms (reset if scheduler dead)",
		(unsigned int)CONFIG_APP_HW_WATCHDOG_TIMEOUT_MS,
		(unsigned int)CONFIG_APP_HW_WATCHDOG_FEED_INTERVAL_MS);
}

#else /* !CONFIG_APP_HW_WATCHDOG */

void app_hw_watchdog_init(void)
{
}

#endif /* CONFIG_APP_HW_WATCHDOG */
