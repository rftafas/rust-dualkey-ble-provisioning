/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "mqtt_http.h"

#include "mqtt_settings.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/autoconf.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_MQTT
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/socket.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(mqtt_http);

static K_THREAD_STACK_DEFINE(s_http_stack, CONFIG_DUALKEY_HTTP_STACK_SIZE);
static struct k_thread s_http_thread;
/** 0 = thread not running, 1 = thread running. CAS-guarded by start/stop. */
static atomic_t s_running;
/** Set by _stop() to ask the worker to exit; cleared by _start() before re-creating thread. */
static atomic_t s_stop_req;

static bool sta_has_ipv4(void)
{
	struct net_if *sta = net_if_get_wifi_sta();

	if (sta == NULL) {
		return false;
	}
	/* Same as dualkey_mqtt / dualkey_wifi_sta: tentative DHCP is still usable. */
	return net_if_ipv4_get_global_addr(sta, NET_ADDR_ANY_STATE) != NULL;
}

static void bind_listen_to_sta(int fd)
{
	struct net_if *sta = net_if_get_wifi_sta();
	struct net_ifreq ifr;
	char ifname[NET_IFNAMSIZ];
	int nlen;

	if (sta == NULL || fd < 0) {
		return;
	}

	memset(&ifr, 0, sizeof(ifr));
	nlen = net_if_get_name(sta, ifname, sizeof(ifname));
	if (nlen <= 0 || ifname[0] == '\0') {
		return;
	}

	strncpy(ifr.ifr_name, ifname, sizeof(ifr.ifr_name) - 1);

	if (zsock_setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, &ifr, sizeof(ifr)) != 0) {
		LOG_WRN("MQTT HTTP SO_BINDTODEVICE(%s) errno=%d", ifr.ifr_name, errno);
	}
}

static void html_escape(const char *in, char *out, size_t out_sz)
{
	size_t o = 0;

	if (out_sz == 0U) {
		return;
	}
	for (size_t i = 0; in[i] != '\0' && o + 1 < out_sz; i++) {
		char c = in[i];

		if (c == '<' || c == '>' || c == '&' || c == '"') {
			if (o + 5 >= out_sz) {
				break;
			}
			out[o++] = '&';
			out[o++] = '#';
			out[o++] = 'x';
			if (c == '<') {
				out[o++] = '3';
				out[o++] = 'c';
			} else if (c == '>') {
				out[o++] = '3';
				out[o++] = 'e';
			} else if (c == '&') {
				out[o++] = '2';
				out[o++] = '6';
			} else {
				out[o++] = '2';
				out[o++] = '2';
			}
			out[o++] = ';';
		} else {
			out[o++] = c;
		}
	}
	out[o] = '\0';
}

static int send_str(int cfd, const char *s)
{
	size_t left = strlen(s);

	while (left > 0U) {
		int n = zsock_send(cfd, s, left, 0);

		if (n < 0) {
			return n;
		}
		s += n;
		left -= (size_t)n;
	}
	return 0;
}

static int respond_form(int cfd, const struct dualkey_mqtt_config *cfg, bool saved_ok)
{
	char eh[DUALKEY_MQTT_HOST_MAX * 6];
	char eu[DUALKEY_MQTT_USER_MAX * 6];
	char ep[DUALKEY_MQTT_PASS_MAX * 6];
	char ec[DUALKEY_MQTT_CLIENT_ID_MAX * 6];
	char portbuf[8];

	html_escape(cfg->host, eh, sizeof(eh));
	html_escape(cfg->user, eu, sizeof(eu));
	html_escape(cfg->pass, ep, sizeof(ep));
	html_escape(cfg->client_id, ec, sizeof(ec));
	snprintk(portbuf, sizeof(portbuf), "%u", (unsigned int)cfg->port);

	if (send_str(cfd,
		     "HTTP/1.0 200 OK\r\n"
		     "Content-Type: text/html; charset=utf-8\r\n"
		     "Connection: close\r\n"
		     "\r\n"
		     "<!DOCTYPE html><html><head><meta charset=\"utf-8\"/><title>DualKey MQTT</title>"
		     "<style>body{font-family:sans-serif;max-width:32em;margin:2em auto;}"
		     "label{display:block;margin:.6em 0;}input{width:100%;box-sizing:border-box;}"
		     "</style></head><body>") != 0) {
		return -1;
	}

	if (saved_ok && send_str(cfd, "<p><strong>Saved.</strong></p>") != 0) {
		return -1;
	}

	{
		char hdr[2048];

		snprintk(hdr, sizeof(hdr),
			 "<h1>MQTT</h1><form method=\"post\" action=\"/\">"
			 "<label>Server host<br/><input name=\"host\" value=\"%s\"/></label>"
			 "<label>Port<br/><input name=\"port\" value=\"%s\"/></label>"
			 "<label>User<br/><input name=\"user\" value=\"%s\"/></label>"
			 "<label>Password<br/><input type=\"password\" name=\"pass\" value=\"%s\"/></label>"
			 "<label>Client ID<br/><input name=\"client\" value=\"%s\"/></label>"
			 "<label><input type=\"checkbox\" name=\"tls\" value=\"1\" %s/> TLS (not implemented)</label>"
			 "<p><button type=\"submit\">Save</button></p></form>"
			 "<p><small>Topics: dualkey/button/{1,2}/action (PRESS), dualkey/led/{1,2}/state (ON/OFF), dualkey/led/{1,2}/rgb (R,G,B)</small></p>"
			 "</body></html>",
			 eh, portbuf, eu, ep, ec, cfg->tls ? "checked" : "");
		return send_str(cfd, hdr);
	}
}

static int hex_val(char c)
{
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	if (c >= 'a' && c <= 'f') {
		return 10 + (c - 'a');
	}
	if (c >= 'A' && c <= 'F') {
		return 10 + (c - 'A');
	}
	return -1;
}

static void url_decode_inplace(char *s)
{
	char *w = s;

	for (char *r = s; *r != '\0';) {
		if (*r == '+') {
			*w++ = ' ';
			r++;
		} else if (*r == '%' && r[1] && r[2]) {
			int hi = hex_val(r[1]);
			int lo = hex_val(r[2]);

			if (hi >= 0 && lo >= 0) {
				*w++ = (char)((hi << 4) | lo);
				r += 3;
			} else {
				*w++ = *r++;
			}
		} else {
			*w++ = *r++;
		}
	}
	*w = '\0';
}

static void form_apply_kv(struct dualkey_mqtt_config *cfg, const char *key, const char *val)
{
	if (strcmp(key, "host") == 0) {
		strncpy(cfg->host, val, sizeof(cfg->host) - 1);
	} else if (strcmp(key, "port") == 0) {
		cfg->port = (uint16_t)strtoul(val, NULL, 10);
		if (cfg->port == 0U) {
			cfg->port = 1883U;
		}
	} else if (strcmp(key, "user") == 0) {
		strncpy(cfg->user, val, sizeof(cfg->user) - 1);
	} else if (strcmp(key, "pass") == 0) {
		strncpy(cfg->pass, val, sizeof(cfg->pass) - 1);
	} else if (strcmp(key, "client") == 0) {
		strncpy(cfg->client_id, val, sizeof(cfg->client_id) - 1);
	} else if (strcmp(key, "tls") == 0) {
		cfg->tls = (strcmp(val, "1") == 0);
	}
}

static void parse_form_body(struct dualkey_mqtt_config *cfg, char *body)
{
	char *save = NULL;
	char *pair;

	for (pair = strtok_r(body, "&", &save); pair != NULL; pair = strtok_r(NULL, "&", &save)) {
		char *eq = strchr(pair, '=');
		char key[32];
		char val[DUALKEY_MQTT_PASS_MAX + 4];

		if (eq == NULL) {
			continue;
		}
		*eq = '\0';
		strncpy(key, pair, sizeof(key) - 1);
		key[sizeof(key) - 1] = '\0';
		strncpy(val, eq + 1, sizeof(val) - 1);
		val[sizeof(val) - 1] = '\0';
		url_decode_inplace(key);
		url_decode_inplace(val);
		form_apply_kv(cfg, key, val);
	}
}

static int recv_headers_and_body(int cfd, char *buf, size_t buf_sz, size_t *body_off, size_t *body_len)
{
	size_t total = 0;
	int clen = -1;

	while (total < buf_sz - 1U) {
		int n = zsock_recv(cfd, buf + total, buf_sz - 1U - total, 0);

		if (n <= 0) {
			return -1;
		}
		total += (size_t)n;
		buf[total] = '\0';

		char *end = strstr(buf, "\r\n\r\n");

		if (end != NULL) {
			char *p;

			*body_off = (size_t)(end - buf) + 4U;
			for (p = buf; p < end; p++) {
				if (strncmp(p, "Content-Length:", 15) == 0) {
					clen = atoi(p + 15);
					break;
				}
			}
			if (clen < 0) {
				clen = 0;
			}
			if (*body_off + (size_t)clen > buf_sz - 1U) {
				return -1;
			}
			while (total < *body_off + (size_t)clen) {
				n = zsock_recv(cfd, buf + total, buf_sz - 1U - total, 0);
				if (n <= 0) {
					return -1;
				}
				total += (size_t)n;
			}
			buf[total] = '\0';
			*body_len = (size_t)clen;
			return 0;
		}
	}
	return -1;
}

static void handle_client(int cfd)
{
	static char buf[CONFIG_DUALKEY_HTTP_WORK_BUF];
	size_t body_off = 0;
	size_t body_len = 0;
	struct dualkey_mqtt_config cfg;

	dualkey_mqtt_settings_get(&cfg);

	if (recv_headers_and_body(cfd, buf, sizeof(buf), &body_off, &body_len) != 0) {
		return;
	}

	if (strncmp(buf, "POST ", 5) == 0) {
		buf[body_off + body_len] = '\0';
		cfg.tls = false;
		parse_form_body(&cfg, buf + body_off);
		(void)dualkey_mqtt_settings_set(&cfg);
		(void)send_str(cfd,
			       "HTTP/1.0 303 See Other\r\n"
			       "Location: /?saved=1\r\n"
			       "Connection: close\r\n"
			       "\r\n");
		return;
	}

	if (strncmp(buf, "GET ", 4) == 0) {
		bool saved = (strstr(buf, "?saved=1") != NULL);

		(void)respond_form(cfd, &cfg, saved);
		return;
	}

	(void)send_str(cfd,
		       "HTTP/1.0 404 Not Found\r\n"
		       "Connection: close\r\n"
		       "\r\n");
}

static void http_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	while (atomic_get(&s_stop_req) == 0) {
		if (!sta_has_ipv4()) {
			k_sleep(K_MSEC(500));
			continue;
		}

		int lfd = zsock_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

		if (lfd < 0) {
			k_sleep(K_SECONDS(2));
			continue;
		}

		{
			int one = 1;

			(void)zsock_setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
		}

		bind_listen_to_sta(lfd);

		{
			struct sockaddr_in sin = { 0 };

			sin.sin_family = AF_INET;
			sin.sin_port = htons(CONFIG_DUALKEY_HTTP_PORT);
			sin.sin_addr.s_addr = htonl(INADDR_ANY);

			if (zsock_bind(lfd, (struct sockaddr *)&sin, sizeof(sin)) != 0) {
				LOG_ERR("MQTT HTTP bind :%u errno=%d", (unsigned int)CONFIG_DUALKEY_HTTP_PORT,
					errno);
				zsock_close(lfd);
				k_sleep(K_SECONDS(5));
				continue;
			}
		}

		if (zsock_listen(lfd, 2) != 0) {
			zsock_close(lfd);
			k_sleep(K_SECONDS(2));
			continue;
		}

		LOG_INF("MQTT HTTP listening on STA :%u", (unsigned int)CONFIG_DUALKEY_HTTP_PORT);

		while (atomic_get(&s_stop_req) == 0 && sta_has_ipv4()) {
			struct zsock_pollfd pfd = { .fd = lfd, .events = ZSOCK_POLLIN };
			int pr = zsock_poll(&pfd, 1, 500);

			if (pr < 0) {
				break;
			}
			if (pr == 0) {
				continue;
			}

			int cfd = zsock_accept(lfd, NULL, NULL);

			if (cfd < 0) {
				continue;
			}

			{
				int nd = 1;

				(void)zsock_setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &nd, sizeof(nd));
			}

			handle_client(cfd);
			zsock_close(cfd);
		}

		zsock_close(lfd);
	}
}

void mqtt_http_start(void)
{
	if (!atomic_cas(&s_running, 0, 1)) {
		return; /* already running */
	}
	atomic_set(&s_stop_req, 0);
	k_thread_create(&s_http_thread, s_http_stack, K_THREAD_STACK_SIZEOF(s_http_stack),
			http_thread, NULL, NULL, NULL, K_PRIO_PREEMPT(7), 0, K_NO_WAIT);
	k_thread_name_set(&s_http_thread, "mqtt-http");
}

void mqtt_http_stop(void)
{
	if (!atomic_cas(&s_running, 1, 0)) {
		return; /* not running */
	}
	atomic_set(&s_stop_req, 1);
	/* Worker exits within <=500 ms (poll timeout) and closes its listen socket. */
	(void)k_thread_join(&s_http_thread, K_FOREVER);
}
