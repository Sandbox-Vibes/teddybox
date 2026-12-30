#include <time.h>
#include "tonie_names.h"
#include "taskwatch.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "maint.h"
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "mqtt_client.h"

#include "mqtt_ha.h"
#include "wifi.h"
#include "box_state.h"
#include "board.h"
#include "mqtt_ha_payload.h"
#include "settings.h"
#include "playback.h"
#include "mempeak.h"
#include "battery.h"
#include "control.h"
#include "wifi.h"

static const char *TAG = "MQTT";

#define STATE_INTERVAL_MS 30000
/* progress values change every second, they alone go out at most this often */
#define PROGRESS_INTERVAL_MS 10000
#define POLL_INTERVAL_MS 1000

static esp_mqtt_client_handle_t client = NULL;
static volatile bool client_started;
static volatile bool connected = false;
static volatile bool announce = false;
static volatile bool hello_failed = false;

static char device_id[32];
static char base_topic[64];
static char avail_topic[80];
static char state_topic[80];
static char diag_topic[80];
static volatile bool publish_now = false;

static volatile uint32_t diag_sent;

bool mqtt_ha_flush(int timeout_ms)
{
    if (!client)
    {
        return false;
    }
    uint32_t before = diag_sent;
    publish_now = true;
    for (int t = 0; t < timeout_ms; t += 100)
    {
        if (diag_sent != before)
        {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return false;
}

/* diagnostics (heap, start time, reset reason, slot) */
#define DIAG_INTERVAL_MS 60000
static char cmd_topic[80];
static char sw_version[32];
static ha_ctx_t ctx;
static char config_url[32];

/* false: no memory for it now */
static bool mqtt_publish_discovery(void)
{
    char topic[128];
    /* link on the device page in Home Assistant: the setup page in the home
       network (it answers only in setup mode, see "Start setup") */
    esp_netif_ip_info_t ip;
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    config_url[0] = 0;
    if (sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK && ip.ip.addr)
    {
        snprintf(config_url, sizeof(config_url), "http://" IPSTR "/", IP2STR(&ip.ip));
    }
    ctx.config_url = config_url;
    char *payload = malloc(1024);
    if (!payload)
    {
        return false;
    }
    for (int i = 0; i < ha_discovery_count(); i++)
    {
        int len = ha_discovery(&ctx, i, topic, sizeof(topic), payload, 1024);
        if (len < 0)
        {
            ESP_LOGE(TAG, "Discovery message %d too large", i);
            continue;
        }
        /* QoS 0: QoS 1 would keep all ~11 KB in the outbox until acknowledged */
        esp_mqtt_client_publish(client, topic, payload, len, 0, 1);
    }
    free(payload);
    ESP_LOGI(TAG, "Home Assistant discovery sent (%d entities)", ha_discovery_count());
    return true;
}

static void mqtt_handle_command(const char *topic, int topic_len, const char *data, int data_len)
{
    int value = 0;
    ha_cmd_t cmd = ha_parse_command(&ctx, topic, topic_len, data, data_len, &value);
    if (cmd == HA_CMD_NONE)
    {
        ESP_LOGW(TAG, "Unknown command topic '%.*s'", topic_len, topic);
        return;
    }
    box_cmd_exec(cmd, value, "MQTT");
}

/* both need a piece of heap. Without it Home Assistant showed the box as
   unavailable, or the box got no commands, until the next connect */
static bool mqtt_hello(void)
{
    return esp_mqtt_client_publish(client, avail_topic, "online", 0, 1, 1) >= 0 &&
           esp_mqtt_client_subscribe(client, cmd_topic, 1) >= 0;
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id)
    {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "Connected to %s:%d", settings_get()->mqtt_host, settings_get()->mqtt_port);
        connected = true;
        hello_failed = !mqtt_hello(); /* then the poll task tries again */
        /* discovery and first state are sent from the poll task, keeps this stack small */
        announce = true;
        break;

    case MQTT_EVENT_DISCONNECTED:
        if (connected)
        {
            ESP_LOGW(TAG, "Disconnected");
        }
        connected = false;
        break;

    case MQTT_EVENT_DATA:
        /* commands are tiny, ignore fragmented messages */
        if (event->current_data_offset == 0 && event->total_data_len == event->data_len)
        {
            if (event->retain)
            {
                /* a command stored on the broker (published with retain) would
                   be repeated at every start: ignore it and delete it there */
                if (event->data_len > 0 && event->topic_len < 120)
                {
                    char topic[128];
                    memcpy(topic, event->topic, event->topic_len);
                    topic[event->topic_len] = 0;
                    ESP_LOGW(TAG, "Ignoring retained command on '%s', removing it from the broker", topic);
                    esp_mqtt_client_publish(client, topic, "", 0, 1, 1);
                }
            }
            else if (event->data_len > 0)
            {
                /* empty: our own deletion of a stored command, the broker
                   sends it back to us. It was carried out as the command
                   ("poweroff", "original" and "setup" need no payload) */
                mqtt_handle_command(event->topic, event->topic_len, event->data, event->data_len);
            }
        }
        break;

    case MQTT_EVENT_ERROR:
        if (event->error_handle && event->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED)
        {
            ESP_LOGE(TAG, "Connection refused (code %d), check mqtt_user/mqtt_pass", event->error_handle->connect_return_code);
        }
        break;

    default:
        break;
    }
}

static void mqtt_publish_diag(void)
{
    static box_diag_t b;
    box_diag_collect(&b);
    static char json[640]; /* static: the MQTT task stack is small */
    int len = ha_diag_json(&b.d, json, sizeof(json));
    if (len > 0)
    {
        if (esp_mqtt_client_publish(client, diag_topic, json, len, 0, 1) >= 0)
        {
            diag_sent++;
        }
    }
}

/* the discovery messages (about 11 KB in one go) wait for a tonie start to
   settle, at most this long */
#define DISCOVERY_WAIT_MS 15000

static void mqtt_ha_task(void *arg)
{
    /* static: the task runs once, and the name lookup in mqtt_collect_state
       reads the SD card, which needs ~1.5 KB of stack on its own */
    static ha_state_t last = {.battery_state = ""};
    static ha_state_t now;
    static box_name_cache_t names;
    static char json[768];
    UBaseType_t stack_warned = 0;
    TickType_t last_sent = 0;
    TickType_t last_diag = 0;
    TickType_t announce_since = 0;
    bool announce_waits = false;

    /* start the client once the box has an address: started before, the
       first connect fails at once and the client waits its reconnect time
       (10 s) before the next try */
    while (!client_started && !wifi_is_connected())
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (!client_started)
    {
        /* needs a piece of 4 KB for its task. It was tried only once: no
           Home Assistant until the next start of the box */
        while (esp_mqtt_client_start(client) != ESP_OK)
        {
            vTaskDelay(pdMS_TO_TICKS(5000));
        }
        client_started = true;
    }

    while (true)
    {
        vTaskDelay(pdMS_TO_TICKS(POLL_INTERVAL_MS));
        if (!connected)
        {
            continue;
        }
        if (hello_failed)
        {
            hello_failed = !mqtt_hello();
            if (hello_failed)
            {
                continue;
            }
            ESP_LOGW(TAG, "Availability and commands: out of memory at first, now done");
        }

        bool force = publish_now;
        publish_now = false;
        if (announce && !announce_waits)
        {
            announce_waits = true;
            announce_since = xTaskGetTickCount();
        }
        if (announce &&
            (!pb_settling() || xTaskGetTickCount() - announce_since >= pdMS_TO_TICKS(DISCOVERY_WAIT_MS)))
        {
            announce = false;
            announce_waits = false;
            /* not next to a TLS handshake or a decoder start: log 17, they
               ran together with the time request and left 1.9 KB (#148) */
            bool peak = mempeak_enter("HA discovery", 8000);
            if (!mqtt_publish_discovery())
            {
                announce = true; /* in a second again */
            }
            mempeak_leave(peak);
            force = true;
        }

        if (force || xTaskGetTickCount() - last_diag >= pdMS_TO_TICKS(DIAG_INTERVAL_MS))
        {
            mqtt_publish_diag();
            last_diag = xTaskGetTickCount();
        }

        box_state_collect(&now, &names);
        TickType_t since = xTaskGetTickCount() - last_sent;
        bool periodic = since >= pdMS_TO_TICKS(STATE_INTERVAL_MS);
        bool progress = since >= pdMS_TO_TICKS(PROGRESS_INTERVAL_MS) &&
                        (now.progress != last.progress || now.chapter_progress != last.chapter_progress ||
                         now.position_ds / 10 != last.position_ds / 10 || now.download != last.download);
        if (force || periodic || progress || box_state_differs(&now, &last))
        {
            int len = ha_state_json(&now, json, sizeof(json));
            UBaseType_t left = uxTaskGetStackHighWaterMark(NULL);
            if (left < 1024 && (!stack_warned || left < stack_warned))
            {
                ESP_LOGW(TAG, "Only %u bytes of stack left", (unsigned)left);
                stack_warned = left;
            }
            if (len > 0 && esp_mqtt_client_publish(client, state_topic, json, len, 0, 1) >= 0)
            {
                last = now;
                last_sent = xTaskGetTickCount();
            }
        }
    }
}

void mqtt_ha_init(void)
{
    const settings_t *s = settings_get();
    esp_log_level_set(TAG, ESP_LOG_INFO);

    if (!s->mqtt_host[0])
    {
        ESP_LOGI(TAG, "No mqtt_host configured, Home Assistant integration off");
        return;
    }

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char mac_str[13];
    snprintf(mac_str, sizeof(mac_str), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    ha_set_german(s->text_de);
    snprintf(device_id, sizeof(device_id), "teddybox_%s", mac_str);
    if (s->mqtt_topic[0])
    {
        snprintf(base_topic, sizeof(base_topic), "%s", s->mqtt_topic);
    }
    else
    {
        snprintf(base_topic, sizeof(base_topic), "teddybox/%s", mac_str);
    }
    snprintf(avail_topic, sizeof(avail_topic), "%s/availability", base_topic);
    snprintf(state_topic, sizeof(state_topic), "%s/state", base_topic);
    snprintf(diag_topic, sizeof(diag_topic), "%s/diag", base_topic);
    snprintf(cmd_topic, sizeof(cmd_topic), "%s/cmd/+", base_topic);

    esp_app_desc_t app;
    esp_ota_get_partition_description(esp_ota_get_running_partition(), &app);
    snprintf(sw_version, sizeof(sw_version), "%s", app.version);

    ctx = (ha_ctx_t){
        .device_id = device_id,
        .base_topic = base_topic,
        .prefix = s->ha_discovery_prefix,
        .sw_version = sw_version,
        .volume_max = s->volume_max,
        .battery_test = BATTERY_TEST_BUILT,
    };

    esp_mqtt_client_config_t cfg = {
        .broker.address.hostname = s->mqtt_host,
        .broker.address.port = s->mqtt_port,
        .broker.address.transport = MQTT_TRANSPORT_OVER_TCP,
        .credentials.client_id = device_id,
        .credentials.username = s->mqtt_user[0] ? s->mqtt_user : NULL,
        .credentials.authentication.password = s->mqtt_pass[0] ? s->mqtt_pass : NULL,
        .session.last_will.topic = avail_topic,
        .session.last_will.msg = "offline",
        .session.last_will.qos = 1,
        .session.last_will.retain = 1,
        .session.keepalive = 30,
        .task.stack_size = 4096,
        /* the client is locked while it connects or waits for the broker,
           power off waits for that */
        .network.timeout_ms = 5000,
        .buffer.size = 1024,
        .buffer.out_size = 1280,
    };

    client = esp_mqtt_client_init(&cfg);
    if (!client)
    {
        ESP_LOGE(TAG, "Client init failed");
        return;
    }
    esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    /* started by mqtt_ha_task when WiFi is up */

    xTaskCreate(&mqtt_ha_task, "[TB] mqtt_ha", 5120 /* 2.5 KB used incl. discovery */, NULL, 4, NULL);
    ESP_LOGI(TAG, "Home Assistant integration started, topic %s", base_topic);
}

void mqtt_ha_shutdown(void)
{
    if (!client)
    {
        return;
    }
    bool was_connected = connected;
    /* stops the poll task from publishing */
    connected = false;
    if (was_connected)
    {
        /* retained so Home Assistant shows the box as off instead of waiting for the LWT */
        esp_mqtt_client_publish(client, avail_topic, "offline", 0, 1, 1);
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    /* not connected: nothing to end, and it could be in the middle of a
       connect to a broker that does not answer */
    if (client_started && was_connected)
    {
        esp_mqtt_client_stop(client);
    }
}
