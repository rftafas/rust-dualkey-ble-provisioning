/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Runs esp_prov_routine_run() on a dedicated thread; caller thread polls join and
 * session deadline so HTTP/DNS stuck states are handled without relying on the
 * server thread to detect itself.
 */

#include "prov_controller.h"
#include "esp_prov_internal.h"

#include <zephyr/autoconf.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(prov_ctrl, CONFIG_LOG_DEFAULT_LEVEL);

struct prov_routine_ctx {
	struct esp_wifi_credentials *out;
	int result;
};

static struct k_thread prov_routine_thread;
K_THREAD_STACK_DEFINE(prov_routine_stack, CONFIG_ESP_PROV_ROUTINE_STACK_SIZE);

static void prov_routine_thread_fn(void *p1, void *p2, void *p3)
{
	struct prov_routine_ctx *ctx = p1;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	ctx->result = esp_prov_routine_run(ctx->out);
}

int prov_controller_run_blocking(struct esp_wifi_credentials *out)
{
	struct prov_routine_ctx ctx = {
		.out = out,
		.result = ESP_PROV_ERR_INTERNAL,
	};
	int64_t deadline = k_uptime_get() +
			   (int64_t)CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC * 1000LL;
	bool wall_clock_expired = false;

	if (out == NULL) {
		return ESP_PROV_ERR_INTERNAL;
	}

#if defined(ESP_PROV_USER_MILESTONES)
	LOG_INF("Provisioning controller: routine thread starting (session limit %u s)",
		(unsigned int)CONFIG_ESP_PROV_SESSION_TIMEOUT_SEC);
#endif

	k_thread_create(&prov_routine_thread, prov_routine_stack,
			K_THREAD_STACK_SIZEOF(prov_routine_stack), prov_routine_thread_fn, &ctx, NULL,
			NULL, K_PRIO_PREEMPT(10), 0, K_NO_WAIT);
	k_thread_name_set(&prov_routine_thread, "prov-routine");

	for (;;) {
		if (k_thread_join(&prov_routine_thread, K_NO_WAIT) == 0) {
			break;
		}

		if (k_uptime_get() >= deadline) {
			LOG_WRN("Provisioning controller: wall-clock limit reached, requesting cancel");
			wall_clock_expired = true;
			esp_prov_cancel();
			if (k_thread_join(&prov_routine_thread, K_SECONDS(30)) != 0) {
				LOG_ERR("Provisioning controller: routine thread did not exit after cancel");
				return ESP_PROV_ERR_INTERNAL;
			}
			break;
		}

		k_sleep(K_MSEC(200));
	}

	if (wall_clock_expired) {
#if defined(ESP_PROV_USER_MILESTONES)
		LOG_INF("Provisioning controller: session ended after wall-clock limit");
#endif
		return ESP_PROV_ERR_TIMEOUT;
	}

#if defined(ESP_PROV_USER_MILESTONES)
	LOG_INF("Provisioning controller: routine exited (result=%d)", ctx.result);
#endif
	return ctx.result;
}
