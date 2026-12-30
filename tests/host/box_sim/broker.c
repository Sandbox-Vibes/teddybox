/* The MQTT server for ops.c. ESP-IDF's own MQTT client talks to it over
   esp_transport: this file is the transport and the server behind it. It
   can be gone (nothing answers), refuse, stay silent, cut the connection,
   send rubbish or stop reading, and it keeps commands with the retain flag,
   also the message that deletes them goes to the box, as the standard says. */
#define SIM_INTERNAL
#include "sim_io.h"
#include "sim.h"
#include <pthread.h>
#include "broker.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include "esp_transport_tcp.h"
#include "freertos/event_groups.h"
#include "wifi.h"

#ifndef SIM_MOSQUITTO
const char *const broker_name[] = {"ok", "refuses", "gone", "silent", "drops", "rubbish", "stuck", "denies"};
atomic_int broker_mode, broker_volume = -1, broker_discoveries, broker_states, broker_connects;
atomic_bool broker_online, broker_retained;
static char retained[24];
#define BASE "teddybox/020000000001"

/* --- the connection */
static pthread_mutex_t mux = PTHREAD_MUTEX_INITIALIZER;
static uint8_t to_box[8192], from_box[8192];
static size_t to_n, from_n;
static bool open_, subscribed, swallowed;

static void send_box(const void *p, size_t n)
{
    if (to_n + n <= sizeof(to_box))
    {
        memcpy(to_box + to_n, p, n);
        to_n += n;
    }
}
static void publish_box(const char *topic, const char *payload, size_t len, bool retain)
{
    uint8_t h[5] = {0x30 | retain};
    size_t left = 2 + strlen(topic) + len;
    int n = 1;
    do
    {
        h[n++] = left % 128 | (left > 127 ? 128 : 0);
        left /= 128;
    } while (left);
    send_box(h, n);
    send_box((uint8_t[]){strlen(topic) >> 8, strlen(topic)}, 2);
    send_box(topic, strlen(topic));
    send_box(payload, len);
}
void broker_command(const char *cmd, const char *payload)
{
    char topic[64];
    snprintf(topic, sizeof(topic), BASE "/cmd/%s", cmd);
    pthread_mutex_lock(&mux);
    if (open_ && subscribed)
    {
        publish_box(topic, payload, strlen(payload), false);
    }
    pthread_mutex_unlock(&mux);
}
void broker_retain(const char *cmd)
{
    snprintf(retained, sizeof(retained), "%s", cmd);
    broker_retained = true;
}
static void got_publish(const uint8_t *p, size_t n, int head)
{
    int qos = head >> 1 & 3;
    if (n < 2)
    {
        BUG("MQTT: broken PUBLISH");
    }
    size_t tl = p[0] << 8 | p[1];
    char topic[160], body[1100];
    if (tl + 2 + (qos ? 2 : 0) > n || tl >= sizeof(topic) || n - tl > sizeof(body))
    {
        BUG("MQTT: broken PUBLISH, %zu bytes", n);
    }
    memcpy(topic, p + 2, tl);
    topic[tl] = 0;
    const uint8_t *b = p + 2 + tl;
    if (qos)
    {
        send_box((uint8_t[]){0x40, 2, b[0], b[1]}, 4);
        b += 2;
    }
    size_t len = p + n - b;
    memcpy(body, b, len);
    body[len] = 0;
    if (!strcmp(topic, BASE "/availability"))
    {
        broker_online = !strcmp(body, "online");
    }
    else if (!strcmp(topic, BASE "/state"))
    {
        char *v = strstr(body, "\"volume\":");
        if (!v || body[len - 1] != '}')
        {
            BUG("MQTT: state '%s'", body);
        }
        broker_volume = atoi(v + 9);
        broker_states++;
    }
    else if (strstr(topic, "/config"))
    {
        broker_discoveries++;
    }
    else if (!strncmp(topic, BASE "/cmd/", sizeof(BASE "/cmd/") - 1) && !len && head & 1)
    {
        broker_retained = false;
        publish_box(topic, "", 0, false); /* it subscribes to that itself */
    }
    else if (strcmp(topic, BASE "/diag"))
    {
        BUG("MQTT: message to '%s'", topic);
    }
}
static void parse(void)
{
    while (from_n >= 2)
    {
        size_t len = 0, at = 1;
        for (int shift = 0;; shift += 7)
        {
            if (at >= from_n)
            {
                return;
            }
            len |= (size_t)(from_box[at] & 127) << shift;
            if (!(from_box[at++] & 128))
            {
                break;
            }
        }
        if (at + len > from_n)
        {
            return;
        }
        const uint8_t *p = from_box + at;
        switch (from_box[0] >> 4)
        {
        case 1:
            send_box((uint8_t[]){0x20, 2, 0, broker_mode == B_DENY ? 5 : 0}, 4);
            broker_connects++;
            break;
        case 3:
            got_publish(p, len, from_box[0]);
            break;
        case 4: /* the answers to messages with QoS, also to rubbish */
        case 5:
        case 6:
        case 7:
            break;
        case 8:
            subscribed = true;
            send_box((uint8_t[]){0x90, 3, p[0], p[1], 1}, 5);
            if (broker_retained)
            {
                char topic[64];
                snprintf(topic, sizeof(topic), BASE "/cmd/%s", retained);
                publish_box(topic, "PRESS", 5, true);
            }
            break;
        case 12:
            send_box((uint8_t[]){0xD0, 0}, 2);
            break;
        case 14:
            break;
        default:
            BUG("MQTT: packet type %d from the box", from_box[0] >> 4);
        }
        from_n -= at + len;
        memmove(from_box, from_box + at + len, from_n);
    }
}
static void cut(void)
{
    open_ = subscribed = swallowed = false;
    to_n = from_n = 0;
    broker_volume = -1; /* what Home Assistant knows of this connection */
    broker_discoveries = 0;
    if (broker_online)
    {
        broker_online = false; /* the last will */
    }
}

#endif

/* --- the transport */
struct esp_transport_item_t { int dummy; };
static struct esp_transport_item_t tcp;
esp_transport_list_handle_t esp_transport_list_init(void) { return (esp_transport_list_handle_t)&tcp; }
esp_err_t esp_transport_list_destroy(esp_transport_list_handle_t l) { (void)l; return ESP_OK; }
esp_err_t esp_transport_list_add(esp_transport_list_handle_t l, esp_transport_handle_t t, const char *s) { (void)l, (void)t, (void)s; return ESP_OK; }
esp_transport_handle_t esp_transport_list_get_transport(esp_transport_list_handle_t l, const char *s) { (void)l, (void)s; return &tcp; }
esp_transport_handle_t esp_transport_tcp_init(void) { return &tcp; }
esp_err_t esp_transport_destroy(esp_transport_handle_t t) { (void)t; return ESP_OK; }
int esp_transport_get_default_port(esp_transport_handle_t t) { (void)t; return 1883; }
esp_err_t esp_transport_set_default_port(esp_transport_handle_t t, int p) { (void)t, (void)p; return ESP_OK; }
void esp_transport_tcp_set_keep_alive(esp_transport_handle_t t, esp_transport_keep_alive_t *c) { (void)t, (void)c; }
void esp_transport_tcp_set_interface_name(esp_transport_handle_t t, struct ifreq *i) { (void)t, (void)i; }
int esp_transport_get_errno(esp_transport_handle_t t) { (void)t; return 0; }
esp_tls_error_handle_t esp_transport_get_error_handle(esp_transport_handle_t t) { (void)t; return NULL; }

#ifdef SIM_MOSQUITTO
#include "broker_real.c"
#else
int esp_transport_connect(esp_transport_handle_t t, const char *host, int port, int timeout_ms)
{
    (void)t, (void)host, (void)port;
    if (!wifi_is_connected() || broker_mode == B_REFUSE)
    {
        sim_sleep(20);
        return -1;
    }
    if (broker_mode == B_GONE)
    {
        sim_sleep(timeout_ms); /* the computer is off: nobody answers */
        return -1;
    }
    sim_sleep(5 + sim_rnd(50));
    pthread_mutex_lock(&mux);
    cut();
    open_ = true;
    pthread_mutex_unlock(&mux);
    return 0;
}
int esp_transport_close(esp_transport_handle_t t)
{
    (void)t;
    pthread_mutex_lock(&mux);
    cut();
    pthread_mutex_unlock(&mux);
    return 0;
}
int esp_transport_write(esp_transport_handle_t t, const char *buf, int len, int timeout_ms)
{
    (void)t;
    if (broker_mode == B_STUCK || !wifi_is_connected())
    {
        sim_sleep(timeout_ms);
        return 0;
    }
    sim_sleep(1);
    int n = 1 + sim_rnd(len);
    pthread_mutex_lock(&mux);
    bool ok = open_ && broker_mode != B_REFUSE && broker_mode != B_GONE;
    if (ok && broker_mode == B_SILENT)
    {
        swallowed = true;
    }
    else if (ok && swallowed)
    {
        cut(); /* the server hung and was started again */
        ok = false;
    }
    else if (ok)
    {
        if (from_n + n > sizeof(from_box))
        {
            BUG("MQTT: packet too long");
        }
        memcpy(from_box + from_n, buf, n);
        from_n += n;
        parse();
    }
    pthread_mutex_unlock(&mux);
    return ok ? n : -1;
}
int esp_transport_poll_read(esp_transport_handle_t t, int timeout_ms)
{
    (void)t;
    for (int waited = 0;; waited += 10)
    {
        pthread_mutex_lock(&mux);
        if (open_ && broker_mode == B_GARBAGE && sim_rnd(20) == 0)
        {
            uint8_t junk[64];
            size_t n = 1 + sim_rnd(sizeof(junk));
            for (size_t i = 0; i < n; i++)
            {
                junk[i] = sim_rnd(256);
            }
            if (sim_rnd(2))
            {
                /* at least it begins like a packet for the box */
                junk[0] = (uint8_t[]){0x20, 0x30, 0x31, 0x32, 0x3D, 0x40, 0x50, 0x62, 0x70, 0x90, 0xB0, 0xD0}[sim_rnd(12)];
                junk[1] = sim_rnd(3) ? sim_rnd(70) : 0xFF;
            }
            send_box(junk, n);
        }
        int r = !open_ || broker_mode == B_REFUSE || (broker_mode == B_DROP && sim_rnd(30) == 0) ? -1 : to_n > 0;
        pthread_mutex_unlock(&mux);
        if (r || waited >= timeout_ms)
        {
            return r;
        }
        sim_sleep(10);
    }
}
int esp_transport_read(esp_transport_handle_t t, char *buf, int len, int timeout_ms)
{
    int r = esp_transport_poll_read(t, timeout_ms);
    if (r <= 0)
    {
        return r;
    }
    pthread_mutex_lock(&mux);
    int n = to_n < (size_t)len ? (int)to_n : len;
    /* long messages arrive in pieces. Not the short ones: esp-mqtt takes a
       data byte over 127 for the length if a piece ends there (such pieces
       are not to be expected from TCP, and it connects again) */
    n = n > 8 ? 8 + sim_rnd(n - 7) : n;
    memcpy(buf, to_box, n);
    to_n -= n;
    memmove(to_box, to_box + n, to_n);
    pthread_mutex_unlock(&mux);
    return n;
}
#endif

/* --- the client's event loop: run by its task, under its lock */
static struct event { int32_t id; esp_event_base_t base; char data[256]; } events[8];
static int n_events;
static pthread_mutex_t events_mux = PTHREAD_MUTEX_INITIALIZER;
static esp_event_handler_t handler;
static void *handler_arg;
esp_err_t esp_event_loop_create(const esp_event_loop_args_t *a, esp_event_loop_handle_t *l) { (void)a, *l = events; return ESP_OK; }
esp_err_t esp_event_loop_delete(esp_event_loop_handle_t l) { (void)l; return ESP_OK; }
esp_err_t esp_event_handler_register_with(esp_event_loop_handle_t l, esp_event_base_t b, int32_t id, esp_event_handler_t h, void *arg)
{
    (void)l, (void)b, (void)id;
    handler = h;
    handler_arg = arg;
    return ESP_OK;
}
esp_err_t esp_event_handler_unregister_with(esp_event_loop_handle_t l, esp_event_base_t b, int32_t id, esp_event_handler_t h)
{
    (void)l, (void)b, (void)id, (void)h;
    return ESP_OK;
}
esp_err_t esp_event_post_to(esp_event_loop_handle_t l, esp_event_base_t b, int32_t id, const void *data, size_t n, TickType_t t)
{
    (void)l, (void)t;
    pthread_mutex_lock(&events_mux);
    if (n_events == 8 || n > sizeof(events[0].data))
    {
        BUG("MQTT events: %d waiting, %zu bytes", n_events, n);
    }
    events[n_events].id = id;
    events[n_events].base = b;
    memcpy(events[n_events++].data, data, n);
    pthread_mutex_unlock(&events_mux);
    return ESP_OK;
}
esp_err_t esp_event_loop_run(esp_event_loop_handle_t l, TickType_t t)
{
    (void)l, (void)t;
    while (true)
    {
        struct event e;
        pthread_mutex_lock(&events_mux);
        bool have = n_events > 0;
        if (have)
        {
            e = events[0];
            memmove(events, events + 1, --n_events * sizeof(e));
        }
        pthread_mutex_unlock(&events_mux);
        if (!have)
        {
            return ESP_OK;
        }
        handler(handler_arg, e.base, e.id, e.data);
    }
}

/* --- event groups */
struct sim_events { pthread_mutex_t m; EventBits_t bits; };
EventGroupHandle_t xEventGroupCreate(void)
{
    EventGroupHandle_t g = calloc(1, sizeof(*g));
    pthread_mutex_init(&g->m, NULL);
    return g;
}
void vEventGroupDelete(EventGroupHandle_t g) { free(g); }
static EventBits_t change(EventGroupHandle_t g, EventBits_t set, EventBits_t clear)
{
    pthread_mutex_lock(&g->m);
    EventBits_t before = g->bits;
    g->bits = (g->bits | set) & ~clear;
    pthread_mutex_unlock(&g->m);
    return before;
}
EventBits_t xEventGroupSetBits(EventGroupHandle_t g, EventBits_t b) { return change(g, b, 0) | b; }
EventBits_t xEventGroupClearBits(EventGroupHandle_t g, EventBits_t b) { return change(g, 0, b); }
EventBits_t xEventGroupWaitBits(EventGroupHandle_t g, EventBits_t b, BaseType_t clear, BaseType_t all, TickType_t t)
{
    for (int64_t t0 = esp_timer_get_time();;)
    {
        EventBits_t now = xEventGroupGetBits(g) & b;
        if (all ? now == b : now)
        {
            return change(g, 0, clear ? b : 0);
        }
        if (t != portMAX_DELAY && esp_timer_get_time() - t0 >= t * 5000LL)
        {
            return now;
        }
        sim_sleep(10);
    }
}
uint32_t esp_random(void) { return sim_rnd(1u << 30); }
