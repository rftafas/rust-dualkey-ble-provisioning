/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "dualkey_mqtt.h"

#include "app_hooks.h"
#include "led_app.h"
#include "mqtt_settings.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/autoconf.h>
#include <zephyr/kernel.h>
#define LOG_LEVEL CONFIG_DUALKEY_LOG_LEVEL_MQTT
#include <zephyr/logging/log.h>
#include <zephyr/net/dns_resolve.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/socket.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(dualkey_mqtt);

/* MQTT worker RAM / stack (were CONFIG_DUALKEY_MQTT_* in Kconfig). */
#define DUALKEY_MQTT_RX_TX_BUF           256
#define DUALKEY_MQTT_THREAD_STACK_SIZE   6144
#define DUALKEY_MQTT_PUB_QUEUE_DEPTH     8

/** Wall-clock ms for Zephyr DNS resolver (dns_get_addr_info). */
#define BROKER_DNS_TIMEOUT_MS 5000

#define TOPIC_BTN0 "dualkey/button/1/action"
#define TOPIC_BTN1 "dualkey/button/2/action"
#define TOPIC_LED0 "dualkey/led/1/state"
#define TOPIC_LED1 "dualkey/led/2/state"
#define TOPIC_RGB0 "dualkey/led/1/rgb"
#define TOPIC_RGB1 "dualkey/led/2/rgb"

enum pub_kind {
	PUB_KIND_PRESS = 0,
	PUB_KIND_LED = 1,
};

struct pub_msg {
	uint8_t kind;
	uint8_t key;
	uint8_t led_on;
	uint8_t pad;
};

static uint8_t s_rx[DUALKEY_MQTT_RX_TX_BUF];
static uint8_t s_tx[DUALKEY_MQTT_RX_TX_BUF];

static struct mqtt_client s_client;
static struct sockaddr_storage s_broker;
static struct zsock_pollfd s_pfd[1];
static int s_nfds;

static uint8_t s_user_utf8[DUALKEY_MQTT_USER_MAX];
static uint8_t s_pass_utf8[DUALKEY_MQTT_PASS_MAX];
static uint8_t s_client_id_utf8[DUALKEY_MQTT_CLIENT_ID_MAX];
static struct mqtt_utf8 s_user_name_obj;
static struct mqtt_utf8 s_password_obj;

static volatile bool s_connected;
static volatile bool s_rgb_subscribed;

static const struct mqtt_topic s_rgb_topics[] = {
	{ .topic = { .utf8 = (uint8_t *)TOPIC_RGB0, .size = sizeof(TOPIC_RGB0) - 1U } },
	{ .topic = { .utf8 = (uint8_t *)TOPIC_RGB1, .size = sizeof(TOPIC_RGB1) - 1U } },
};

static const struct mqtt_subscription_list s_rgb_sub_list = {
	.list = (struct mqtt_topic *)s_rgb_topics,
	.list_count = ARRAY_SIZE(s_rgb_topics),
	.message_id = 1U,
};

static K_THREAD_STACK_DEFINE(s_mqtt_stack, DUALKEY_MQTT_THREAD_STACK_SIZE);
static struct k_thread s_mqtt_thread;
/** 0 = thread not running, 1 = thread running. CAS-guarded by start/stop. */
static atomic_t s_running;
/** Set by _stop() to ask the worker to exit; cleared by _start() before re-creating thread. */
static atomic_t s_stop_req;

K_MSGQ_DEFINE(s_pubq, sizeof(struct pub_msg), DUALKEY_MQTT_PUB_QUEUE_DEPTH, 4);

static const char *topic_for_button(uint8_t k)
{
	return (k == 0U) ? TOPIC_BTN0 : TOPIC_BTN1;
}

static const char *topic_for_led(uint8_t k)
{
	return (k == 0U) ? TOPIC_LED0 : TOPIC_LED1;
}

static bool sta_has_ipv4(void)
{
	struct net_if *sta = net_if_get_wifi_sta();

	if (sta == NULL) {
		return false;
	}
	/* Match dualkey_wifi_sta: DHCP can be TENTATIVE until DAD; PREFERRED misses valid IPv4. */
	return net_if_ipv4_get_global_addr(sta, NET_ADDR_ANY_STATE) != NULL;
}

static void prepare_fds(struct mqtt_client *client)
{
	if (client->transport.type == MQTT_TRANSPORT_NON_SECURE) {
		s_pfd[0].fd = client->transport.tcp.sock;
		s_pfd[0].events = ZSOCK_POLLIN;
		s_nfds = 1;
	} else {
		s_nfds = 0;
	}
}

static void clear_fds(void)
{
	s_nfds = 0;
}

static int wait_poll(int timeout_ms)
{
	if (s_nfds <= 0) {
		return 0;
	}
	return zsock_poll(s_pfd, s_nfds, timeout_ms);
}

static int parse_rgb_payload(const char *payload, size_t len, uint8_t *r, uint8_t *g, uint8_t *b)
{
	unsigned int rv, gv, bv;
	char tmp[48];

	if (len >= sizeof(tmp)) {
		return -EINVAL;
	}
	memcpy(tmp, payload, len);
	tmp[len] = '\0';

	if (sscanf(tmp, "%u,%u,%u", &rv, &gv, &bv) != 3) {
		return -EINVAL;
	}
	if (rv > 255U || gv > 255U || bv > 255U) {
		return -EINVAL;
	}
	*r = (uint8_t)rv;
	*g = (uint8_t)gv;
	*b = (uint8_t)bv;
	return 0;
}

static int rgb_topic_key_idx(const struct mqtt_topic *topic)
{
	if (topic->topic.size == sizeof(TOPIC_RGB0) - 1U &&
	    memcmp(topic->topic.utf8, TOPIC_RGB0, topic->topic.size) == 0) {
		return 0;
	}
	if (topic->topic.size == sizeof(TOPIC_RGB1) - 1U &&
	    memcmp(topic->topic.utf8, TOPIC_RGB1, topic->topic.size) == 0) {
		return 1;
	}
	return -1;
}

static void handle_rgb_publish(struct mqtt_client *const client,
			       const struct mqtt_publish_param *pub)
{
	char payload[48];
	uint8_t r, g, b;
	int key_idx;
	int n;

	if (pub->message.payload.len >= sizeof(payload)) {
		LOG_WRN("MQTT rgb payload too long");
		return;
	}

	n = mqtt_read_publish_payload(client, payload, pub->message.payload.len);
	if (n < 0) {
		LOG_WRN("mqtt_read_publish_payload: %d", n);
		return;
	}

	key_idx = rgb_topic_key_idx(&pub->message.topic);
	if (key_idx < 0) {
		return;
	}

	if (parse_rgb_payload(payload, (size_t)n, &r, &g, &b) != 0) {
		LOG_WRN("MQTT rgb parse failed key=%d", key_idx);
		return;
	}

	dualkey_led_set_key_color((uint8_t)key_idx, r, g, b);
	LOG_INF("MQTT rgb key=%d -> %u,%u,%u", key_idx, (unsigned int)r, (unsigned int)g,
		(unsigned int)b);
}

static int mqtt_subscribe_rgb(struct mqtt_client *client)
{
	int err;

	if (s_rgb_subscribed) {
		return 0;
	}

	err = mqtt_subscribe(client, &s_rgb_sub_list);
	if (err != 0) {
		LOG_WRN("mqtt_subscribe rgb: %d", err);
		return err;
	}
	s_rgb_subscribed = true;
	LOG_INF("MQTT subscribed HA Light rgb topics");
	return 0;
}

static void mqtt_evt(struct mqtt_client *const client, const struct mqtt_evt *evt)
{
	ARG_UNUSED(client);

	switch (evt->type) {
	case MQTT_EVT_CONNACK:
		if (evt->result != 0) {
			LOG_ERR("MQTT CONNACK err %d", evt->result);
			s_connected = false;
			break;
		}
		s_connected = true;
		LOG_INF("MQTT connected");
		break;
	case MQTT_EVT_SUBACK:
		if (evt->result != 0) {
			LOG_WRN("MQTT SUBACK err %d", evt->result);
		}
		break;
	case MQTT_EVT_PUBLISH:
		handle_rgb_publish(client, &evt->param.publish);
		break;
	case MQTT_EVT_DISCONNECT:
		LOG_INF("MQTT disconnected (result=%d)", evt->result);
		s_connected = false;
		s_rgb_subscribed = false;
		clear_fds();
		break;
	default:
		break;
	}
}

struct broker_dns_sync {
	struct k_sem sem;
	struct sockaddr_storage storage;
	uint16_t port;
	bool got;
	int err;
	bool terminal;
};

static void broker_dns_cb(enum dns_resolve_status status, struct dns_addrinfo *info, void *user_data)
{
	struct broker_dns_sync *s = user_data;

	if (s->terminal) {
		return;
	}

	if (status == DNS_EAI_INPROGRESS && info != NULL && !s->got &&
	    info->ai_family == NET_AF_INET) {
		struct sockaddr_in *o = (struct sockaddr_in *)&s->storage;

		memset(&s->storage, 0, sizeof(s->storage));
		*o = *net_sin(&info->ai_addr);
		o->sin_port = htons(s->port);
		s->got = true;
		s->err = 0;
		return;
	}

	if (status == DNS_EAI_ALLDONE) {
		s->terminal = true;
		if (!s->got) {
			s->err = -ENOENT;
		}
		k_sem_give(&s->sem);
		return;
	}

	if (status == DNS_EAI_FAIL || status == DNS_EAI_NODATA || status == DNS_EAI_CANCELED) {
		s->terminal = true;
		if (!s->got) {
			s->err = -ENOENT;
		}
		k_sem_give(&s->sem);
		return;
	}

	if (status < 0 && status != DNS_EAI_INPROGRESS) {
		s->terminal = true;
		if (!s->got) {
			s->err = -ENOENT;
		}
		k_sem_give(&s->sem);
	}
}

static int broker_resolve(struct dualkey_mqtt_config *cfg, struct sockaddr_storage *out)
{
	struct net_in_addr n4;
	struct sockaddr_in *out4 = (struct sockaddr_in *)out;
	struct broker_dns_sync sync;
	uint16_t dns_id = 0;
	int ret;

	/* Literal IPv4 -- no DNS. */
	if (net_addr_pton(NET_AF_INET, cfg->host, &n4) == 0) {
		memset(out, 0, sizeof(*out));
		out4->sin_family = AF_INET;
		net_ipv4_addr_copy_raw(out4->sin_addr.s4_addr, n4.s4_addr);
		out4->sin_port = htons(cfg->port);
		return 0;
	}

	memset(&sync, 0, sizeof(sync));
	k_sem_init(&sync.sem, 0, 1);
	sync.port = cfg->port;
	sync.err = -ENOENT;

	ret = dns_get_addr_info(cfg->host, DNS_QUERY_TYPE_A, &dns_id, broker_dns_cb, &sync,
				BROKER_DNS_TIMEOUT_MS);
	if (ret != 0) {
		LOG_ERR("dns_get_addr_info(%s): %d", cfg->host, ret);
		return ret;
	}

	ret = k_sem_take(&sync.sem, K_MSEC(BROKER_DNS_TIMEOUT_MS + 1000));
	if (ret != 0) {
		(void)dns_cancel_addr_info(dns_id);
		LOG_ERR("DNS timeout for %s", cfg->host);
		return -ETIMEDOUT;
	}

	if (sync.err != 0) {
		LOG_ERR("DNS did not resolve %s (%d)", cfg->host, sync.err);
		return sync.err;
	}

	memcpy(out, &sync.storage, sizeof(*out));
	return 0;
}

static void apply_client_credentials(struct mqtt_client *client, struct dualkey_mqtt_config *cfg)
{
	memset(s_user_utf8, 0, sizeof(s_user_utf8));
	memset(s_pass_utf8, 0, sizeof(s_pass_utf8));
	memset(s_client_id_utf8, 0, sizeof(s_client_id_utf8));

	if (cfg->client_id[0] != '\0') {
		size_t n = strnlen(cfg->client_id, sizeof(cfg->client_id));

		memcpy(s_client_id_utf8, cfg->client_id, n);
		client->client_id.utf8 = s_client_id_utf8;
		client->client_id.size = n;
	} else {
		static const char def[] = "dualkey";

		memcpy(s_client_id_utf8, def, sizeof(def) - 1U);
		client->client_id.utf8 = s_client_id_utf8;
		client->client_id.size = sizeof(def) - 1U;
	}

	if (cfg->user[0] != '\0') {
		size_t n = strnlen(cfg->user, sizeof(cfg->user));

		memcpy(s_user_utf8, cfg->user, n);
		s_user_name_obj.utf8 = s_user_utf8;
		s_user_name_obj.size = n;
		client->user_name = &s_user_name_obj;
	} else {
		client->user_name = NULL;
	}

	if (cfg->pass[0] != '\0') {
		if (cfg->user[0] == '\0') {
			LOG_WRN("MQTT password set without username -- omitting auth");
			client->password = NULL;
		} else {
			size_t n = strnlen(cfg->pass, sizeof(cfg->pass));

			memcpy(s_pass_utf8, cfg->pass, n);
			s_password_obj.utf8 = s_pass_utf8;
			s_password_obj.size = n;
			client->password = &s_password_obj;
		}
	} else {
		client->password = NULL;
	}
}

static int mqtt_do_publish(struct mqtt_client *client, const char *topic, const char *payload,
			   bool retain)
{
	struct mqtt_publish_param param = { 0 };

	param.message.topic.topic.utf8 = (uint8_t *)topic;
	param.message.topic.topic.size = strlen(topic);
	param.message.topic.qos = MQTT_QOS_0_AT_MOST_ONCE;
	param.message.payload.data = (uint8_t *)payload;
	param.message.payload.len = strlen(payload);
	param.message_id = sys_rand16_get();
	param.dup_flag = 0U;
	param.retain_flag = retain ? 1U : 0U;

	return mqtt_publish(client, &param);
}

static int connect_broker(void)
{
	struct dualkey_mqtt_config cfg;
	int err;

	dualkey_mqtt_settings_get(&cfg);

	if (cfg.tls) {
		LOG_WRN("MQTT TLS enabled in settings but not implemented; clear tls or use port 1883");
		return -ENOTSUP;
	}

	err = broker_resolve(&cfg, &s_broker);
	if (err != 0) {
		return err;
	}

	mqtt_client_init(&s_client);
	s_client.evt_cb = mqtt_evt;
	s_client.broker = &s_broker;
	s_client.protocol_version = MQTT_VERSION_3_1_1;
	s_client.rx_buf = s_rx;
	s_client.rx_buf_size = sizeof(s_rx);
	s_client.tx_buf = s_tx;
	s_client.tx_buf_size = sizeof(s_tx);
	s_client.transport.type = MQTT_TRANSPORT_NON_SECURE;

	apply_client_credentials(&s_client, &cfg);

	s_connected = false;

	err = mqtt_connect(&s_client);
	if (err != 0) {
		LOG_WRN("mqtt_connect: %d", err);
		return err;
	}

	prepare_fds(&s_client);

	for (int w = 0; w < 100 && !s_connected; w++) {
		if (wait_poll(50) > 0) {
			err = mqtt_input(&s_client);
			if (err != 0 && err != -EAGAIN) {
				LOG_WRN("mqtt_input: %d", err);
			}
		} else {
			(void)mqtt_input(&s_client);
		}
	}

	if (!s_connected) {
		LOG_WRN("MQTT CONNACK timeout");
		(void)mqtt_abort(&s_client);
		clear_fds();
		return -ETIMEDOUT;
	}

	(void)mqtt_subscribe_rgb(&s_client);

	return 0;
}

static void disconnect_broker(void)
{
	if (s_connected || s_client.transport.tcp.sock >= 0) {
		(void)mqtt_abort(&s_client);
	}
	s_connected = false;
	s_rgb_subscribed = false;
	clear_fds();
}

static void drain_pub_queue(void)
{
	struct pub_msg m;

	while (k_msgq_get(&s_pubq, &m, K_NO_WAIT) == 0) {
		if (!s_connected) {
			continue;
		}
		if (m.kind == PUB_KIND_PRESS) {
			(void)mqtt_do_publish(&s_client, topic_for_button(m.key), "PRESS", false);
		} else {
			(void)mqtt_do_publish(&s_client, topic_for_led(m.key), m.led_on ? "ON" : "OFF",
					      true);
		}
		(void)wait_poll(0);
		(void)mqtt_input(&s_client);
	}
}

static void mqtt_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	while (atomic_get(&s_stop_req) == 0) {
		if (!sta_has_ipv4() || !dualkey_mqtt_settings_configured()) {
			if (s_connected) {
				disconnect_broker();
			}
			k_sleep(K_MSEC(500));
			continue;
		}

		struct dualkey_mqtt_config cfg_tls;

		dualkey_mqtt_settings_get(&cfg_tls);
		if (cfg_tls.tls) {
			k_sleep(K_SECONDS(2));
			continue;
		}

		if (!s_connected) {
			if (connect_broker() != 0) {
				k_sleep(K_SECONDS(2));
				continue;
			}
			if (atomic_get(&s_stop_req) != 0) {
				break;
			}
		}

		drain_pub_queue();

		if (wait_poll(200) > 0) {
			int rc = mqtt_input(&s_client);

			if (rc != 0 && rc != -EAGAIN) {
				LOG_WRN("mqtt_input %d", rc);
			}
		}

		int ml = mqtt_live(&s_client);

		if (ml != 0 && ml != -EAGAIN) {
			LOG_WRN("mqtt_live %d", ml);
		}

		if (!sta_has_ipv4()) {
			disconnect_broker();
		}
	}

	/* Always leave the broker disconnected so _start() begins from a clean slate. */
	if (s_connected || s_client.transport.tcp.sock >= 0) {
		disconnect_broker();
	}
}

void dualkey_mqtt_start(void)
{
	if (!atomic_cas(&s_running, 0, 1)) {
		return; /* already running */
	}
	atomic_set(&s_stop_req, 0);
	k_thread_create(&s_mqtt_thread, s_mqtt_stack, K_THREAD_STACK_SIZEOF(s_mqtt_stack),
			mqtt_thread, NULL, NULL, NULL, K_PRIO_PREEMPT(8), 0, K_NO_WAIT);
	k_thread_name_set(&s_mqtt_thread, "dualkey-mqtt");
}

void dualkey_mqtt_stop(void)
{
	if (!atomic_cas(&s_running, 1, 0)) {
		return; /* not running */
	}
	atomic_set(&s_stop_req, 1);
	/*
	 * Wake any zsock_poll() blocked on the broker socket. mqtt_abort closes the underlying
	 * socket; the worker treats that as disconnect, sees s_stop_req, and exits.
	 */
	if (s_connected || s_client.transport.tcp.sock >= 0) {
		(void)mqtt_abort(&s_client);
	}
	(void)k_thread_join(&s_mqtt_thread, K_FOREVER);
}

static bool may_publish(void)
{
	if (app_provisioning_is_busy()) {
		return false;
	}
	if (!sta_has_ipv4() || !dualkey_mqtt_settings_configured()) {
		return false;
	}
	return true;
}

void dualkey_mqtt_publish_press(uint8_t key_idx)
{
	struct pub_msg m = { .kind = PUB_KIND_PRESS, .key = key_idx, .led_on = 0, .pad = 0 };

	if (key_idx > 1U) {
		return;
	}
	if (!may_publish()) {
		return;
	}
	if (k_msgq_put(&s_pubq, &m, K_NO_WAIT) != 0) {
		/* drop */
	}
}

void dualkey_mqtt_publish_led(uint8_t key_idx, bool on)
{
	struct pub_msg m = {
		.kind = PUB_KIND_LED,
		.key = key_idx,
		.led_on = on ? 1U : 0U,
		.pad = 0,
	};

	if (key_idx > 1U) {
		return;
	}
	if (!may_publish()) {
		return;
	}
	if (k_msgq_put(&s_pubq, &m, K_NO_WAIT) != 0) {
		/* drop */
	}
}
