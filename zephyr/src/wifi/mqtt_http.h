/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal HTTP UI on STA to edit MQTT broker settings.
 */

#ifndef MQTT_HTTP_H
#define MQTT_HTTP_H

/**
 * Start the MQTT-settings HTTP UI worker thread (port :CONFIG_DUALKEY_HTTP_PORT on STA).
 * Idempotent. Operation-mode subsystem: do not call while provisioning or BT re-pair is
 * active -- the coordinator owns the lifecycle.
 */
void mqtt_http_start(void);

/**
 * Stop the HTTP UI worker thread and join it. Returns once the thread has terminated; the
 * listen socket is closed by the worker on its next loop iteration (<=1 s from request).
 */
void mqtt_http_stop(void);

#endif /* MQTT_HTTP_H */
