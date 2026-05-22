/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Application diagnostics (Kconfig: DUALKEY_APP_LOG_LEVEL).
 */

#ifndef APP_DIAG_H
#define APP_DIAG_H

#include <zephyr/autoconf.h>
#include <zephyr/sys/util.h>

#if IS_ENABLED(CONFIG_DUALKEY_APP_LOG_DEBUG)
#define DUALKEY_APP_LIFECYCLE_LOG 1
#endif

#endif /* APP_DIAG_H */
