#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include "esp_log.h"
#include "mqtt.h"
#include "hass_cfg.h"
#include "webcfg.h"
#include "led.h"
#include "motor.h"
#include "app_state.h"
#include <stdatomic.h>
#include "freertos/semphr.h"
#include <stdlib.h>

#ifndef CONFIG_MQTT_HA_ENABLE
/* MQTT upload disabled in menuconfig */
void mqtt_ha_init(void) {}
void mqtt_ha_reinit(void) {}
void mqtt_ha_publish(void) {}
void mqtt_ha_discovery_step(void) {}
bool mqtt_ha_is_connected(void) { return false; }
bool mqtt_ha_is_configured(void) { return false; }
void mqtt_ha_publish_cmd(const char *device, const char *cmd) { (void)device; (void)cmd; }
bool mqtt_ha_publish_action(int dev_idx, const char *act) { (void)dev_idx; (void)act; return false; }
bool mqtt_ha_publish_level(const char *key, int value) { (void)key; (void)value; return false; }
#else
static const char *TAG = "mqtt";

static esp_mqtt_client_handle_t s_client = NULL;
static atomic_bool s_connected = false;
static atomic_uint s_session;
/* s_client 生命周期互斥: reinit(httpd 任务, stop/destroy) 与
 * publish(scd40/LVGL 任务) 并发时的 use-after-free 防护 */
static SemaphoreHandle_t s_client_mux = NULL;
#define MQTT_DEVICE        CONFIG_MQTT_HA_CLIENT_ID
#define MQTT_TOPIC_STATE   "homeassistant/sensor/" MQTT_DEVICE "/state"
#define MQTT_TOPIC_CO2     "homeassistant/sensor/" MQTT_DEVICE "_co2/config"
#define MQTT_TOPIC_TEMP    "homeassistant/sensor/" MQTT_DEVICE "_temp/config"
#define MQTT_TOPIC_RH      "homeassistant/sensor/" MQTT_DEVICE "_humidity/config"

/* 设备槽位键 dev1..devN (按配置序号, 与具体设备无关, HA 侧映射表按序写) */
#define MQTT_DEV_NUM HASS_MAX_DEVICES

/* ---------------- HA 设备自动化触发器 (旋钮 → HA 任意设备) ----------------
 * 设备列表来自 Web 配置(hass_cfg), 触发器按 dev1..devN 动态生成:
 *   smartknob/action payload = devN_on / devN_off (边沿事件)
 *   smartknob/level/devN_temp / devN_fan (绝对值, 结算发布)
 * HA 侧用一条 YAML 自动化把 devN 映射到真实实体 */

/* 所有已格式化载荷都必须完整，网络发送交给 MQTT 任务。 */
static bool enqueue(esp_mqtt_client_handle_t client, const char *topic, const char *payload,
                    int length, size_t capacity, bool retain)
{
    if (length < 0 || (size_t)length >= capacity ||
        esp_mqtt_client_enqueue(client, topic, payload, length, 1, retain, true) < 0) {
        ESP_LOGW(TAG, "MQTT message not queued");
        return false;
    }
    return true;
}

/* 历史遗留触发器(占位时代 + 真实设备 v1), 连接时发空保留载荷让 HA 清除 */
static const char *s_legacy_trigs[] = {
    "light_on", "light_off", "light_left", "light_right",
    "ac_on", "ac_off", "ac_left", "ac_right",
    "fan_on", "fan_off", "fan_left", "fan_right",
    "washer_on", "washer_off", "washer_left", "washer_right",
    "bedroom_light_on", "bedroom_light_off", "bedroom_light_bright_up",
    "bedroom_light_bright_down",
    "living_light_on", "living_light_off", "living_light_bright_up",
    "living_light_bright_down",
    "hall_light_on", "hall_light_off", "hall_light_bright_up",
    "hall_light_bright_down",
    "bedroom_ac_on", "bedroom_ac_off", "bedroom_ac_temp_up",
    "bedroom_ac_temp_down", "bedroom_ac_fan_up", "bedroom_ac_fan_down",
};
#define LEGACY_TRIG_NUM (sizeof(s_legacy_trigs) / sizeof(s_legacy_trigs[0]))

static bool publish_trigger_one(esp_mqtt_client_handle_t client, int dev, const char *act)
{
    char topic[160];
    char payload[320];
    int n = snprintf(topic, sizeof(topic),
             "homeassistant/device_automation/" MQTT_DEVICE "/dev%d_%s/config",
             dev + 1, act);
    if (n < 0 || n >= (int)sizeof(topic)) return false;
    int len = snprintf(payload, sizeof(payload),
             "{\"automation_type\":\"trigger\",\"topic\":\"smartknob/action\","
             "\"payload\":\"dev%d_%s\",\"type\":\"action\",\"subtype\":\"button_%d\","
             "\"device\":{\"identifiers\":[\"" MQTT_DEVICE "\"],\"name\":\"SmartKnob\","
             "\"manufacturer\":\"DIY\",\"model\":\"SmartKnob\"}}",
             dev + 1, act, dev * 2 + (strcmp(act, "on") == 0 ? 1 : 2));
    return enqueue(client, topic, payload, len, sizeof(payload), true);
}

/* 传感器发现: 3 条小消息(连接时立即发送) */
static void publish_discovery(esp_mqtt_client_handle_t client)
{
    char payload[512];
    int len;

    len = snprintf(payload, sizeof(payload),
        "{\"name\":\"" MQTT_DEVICE " CO2\",\"unique_id\":\"" MQTT_DEVICE "_co2\","
        "\"object_id\":\"" MQTT_DEVICE "_co2\","
        "\"device_class\":\"carbon_dioxide\",\"unit_of_measurement\":\"ppm\","
        "\"state_topic\":\"" MQTT_TOPIC_STATE "\",\"value_template\":\"{{ value_json.co2 }}\","
        "\"device\":{\"identifiers\":[\"" MQTT_DEVICE "\"],\"name\":\"SmartKnob\",\"manufacturer\":\"DIY\"}}");
    enqueue(client, MQTT_TOPIC_CO2, payload, len, sizeof(payload), true);

    len = snprintf(payload, sizeof(payload),
        "{\"name\":\"" MQTT_DEVICE " Temperature\",\"unique_id\":\"" MQTT_DEVICE "_temp\","
        "\"object_id\":\"" MQTT_DEVICE "_temp\","
        "\"device_class\":\"temperature\",\"unit_of_measurement\":\"\\u00B0C\","
        "\"state_topic\":\"" MQTT_TOPIC_STATE "\",\"value_template\":\"{{ value_json.temp }}\","
        "\"device\":{\"identifiers\":[\"" MQTT_DEVICE "\"],\"name\":\"SmartKnob\",\"manufacturer\":\"DIY\"}}");
    enqueue(client, MQTT_TOPIC_TEMP, payload, len, sizeof(payload), true);

    len = snprintf(payload, sizeof(payload),
        "{\"name\":\"" MQTT_DEVICE " Humidity\",\"unique_id\":\"" MQTT_DEVICE "_humidity\","
        "\"object_id\":\"" MQTT_DEVICE "_humidity\","
        "\"device_class\":\"humidity\",\"unit_of_measurement\":\"%%\","
        "\"state_topic\":\"" MQTT_TOPIC_STATE "\",\"value_template\":\"{{ value_json.rh }}\","
        "\"device\":{\"identifiers\":[\"" MQTT_DEVICE "\"],\"name\":\"SmartKnob\",\"manufacturer\":\"DIY\"}}");
    enqueue(client, MQTT_TOPIC_RH, payload, len, sizeof(payload), true);
}

/* 由 app_main 每 400ms 调用一次。esp_timer 同时负责 LVGL 时钟，不能等待网络锁。
 * 仅 app_main 维护进度，每次 MQTT 重连均从头开始。 */
void mqtt_ha_discovery_step(void)
{
    static unsigned session;
    static int index, devices;
    static unsigned generation;
    static hass_device_cfg_t cfg[MQTT_DEV_NUM];
    if (!s_connected || !s_client_mux || xSemaphoreTake(s_client_mux, 0) != pdTRUE) return;
    if (s_connected && s_client) {
        unsigned current = s_session;
        if (session != current || generation != hass_cfg_generation()) {
            generation = hass_cfg_generation();
            devices = hass_cfg_load(cfg, MQTT_DEV_NUM);
            index = 0;
            session = current;
        }
        if (index < (int)LEGACY_TRIG_NUM) {
            char topic[160];
            int n = snprintf(topic, sizeof(topic),
                             "homeassistant/device_automation/" MQTT_DEVICE "/%s/config",
                             s_legacy_trigs[index]);
            if (n < 0 || n >= (int)sizeof(topic) || enqueue(s_client, topic, "", 0, 1, true)) index++;
        } else {
            int i = index - (int)LEGACY_TRIG_NUM;
            if (i < devices * 2 && publish_trigger_one(s_client, cfg[i/2].id - 1, (i % 2) ? "off" : "on")) index++;
        }
    }
    xSemaphoreGive(s_client_mux);
}

/* ---------------- HA → 旋钮 命令 (smartknob/cmnd/<cmd>) ---------------- */

static void handle_cmnd(const char *topic, int topic_len, const char *data, int data_len)
{
    const char *prefix = "smartknob/cmnd/";
    int prefix_len = strlen(prefix);
    if (topic_len <= prefix_len || strncmp(topic, prefix, prefix_len) != 0) {
        return;
    }
    const char *sub = topic + prefix_len;
    int sub_len = topic_len - prefix_len;

    char arg[16] = {0};
    if (data_len < 0 || data_len >= (int)sizeof(arg)) return;
    if (data_len > 0) {
        if (!data || memchr(data, 0, data_len)) return;
        memcpy(arg, data, data_len);
    }

    if (sub_len == 5 && !strncmp(sub, "shake", 5)) {
        motor_shake(3, 40);
        ESP_LOGI(TAG, "cmnd: shake");
    } else if (sub_len == 4 && !strncmp(sub, "mode", 4)) {
        if (!*arg || data_len > 3 || strspn(arg, "0123456789") != (size_t)data_len) return;
        int m = atoi(arg);
        if (m >= motor_get_mode_count()) return;
        motor_set_mode((motor_mode_t)m, 0, 0);
        ESP_LOGI(TAG, "cmnd: mode=%d", m);
    } else if (sub_len == 3 && !strncmp(sub, "led", 3)) {
        bool hex_ok = strlen(arg) == 6;
        for (int i = 0; hex_ok && i < 6; i++) {
            if (!isxdigit((unsigned char)arg[i])) {
                hex_ok = false;   /* 非 hex 字符: strtol 静默置 0 会黑灯 */
            }
        }
        if (hex_ok) {
            char hex[3] = {0};
            hex[0] = arg[0]; hex[1] = arg[1];
            int r = (int)strtol(hex, NULL, 16);
            hex[0] = arg[2]; hex[1] = arg[3];
            int g = (int)strtol(hex, NULL, 16);
            hex[0] = arg[4]; hex[1] = arg[5];
            int b = (int)strtol(hex, NULL, 16);
            led_set_color(r, g, b);
            ESP_LOGI(TAG, "cmnd: led=%02X%02X%02X", r, g, b);
        } else {
            ESP_LOGW(TAG, "cmnd: led payload invalid, expected RRGGBB");
        }
    }
}

static void publish_state(esp_mqtt_client_handle_t client)
{
    app_env_t env;
    app_state_get_env(&env);
    if (!env.has_data) return;
    char payload[96];
    int n = snprintf(payload, sizeof(payload), "{\"co2\":%u,\"temp\":%.1f,\"rh\":%.1f}",
                     env.co2_ppm, env.temperature_c, env.humidity_pct);
    enqueue(client, MQTT_TOPIC_STATE, payload, n, sizeof(payload), false);
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;
    esp_mqtt_client_handle_t client = event->client;

    switch (event->event_id) {
    case MQTT_EVENT_CONNECTED:
        hass_state_reset();
        s_session++;
        s_connected = true;
        ESP_LOGI(TAG, "Connected to broker");
        webcfg_set_mqtt_connected(true);
        led_set_color(0, 255, 255);   /* 青: WiFi+MQTT 就绪 */
        publish_discovery(client);            /* 3 条传感器发现 */
        esp_mqtt_client_subscribe(client, "smartknob/cmnd/#", 1);
        esp_mqtt_client_subscribe(client, "smartknob/state/+", 1);
        publish_state(client);
        break;
    case MQTT_EVENT_DISCONNECTED:
        s_connected = false;
        webcfg_set_mqtt_connected(false);
        ESP_LOGW(TAG, "Disconnected from broker");
        led_set_color(0, 255, 0);     /* 绿: 仅 WiFi */
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGW(TAG, "MQTT error, type=%d", event->error_handle ? event->error_handle->error_type : -1);
        break;
    case MQTT_EVENT_DATA:
        if (event->topic && event->topic_len > 0) {
            /* 分片消息(超长 payload)只交付首片: 短命令不应分片,
             * 分片即异常 payload —— 丢弃而不是解析半截数据 */
            if (event->total_data_len > 0 && event->data_len != event->total_data_len) {
                ESP_LOGW(TAG, "cmnd payload fragmented (%d/%d), dropped",
                         event->data_len, event->total_data_len);
                break;
            }
            if (event->topic_len >= 16 && !memcmp(event->topic, "smartknob/state/", 16)) {
                if (!event->retain && s_connected)
                    hass_state_receive(event->topic, event->topic_len, event->data, event->data_len);
                break;
            }
            handle_cmnd(event->topic, event->topic_len, event->data, event->data_len);
        }
        break;
    default:
        break;
    }
}

static void client_start_locked(void)
{
    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = NULL,
        .credentials.username = NULL,
        .credentials.client_id = CONFIG_MQTT_HA_CLIENT_ID,
        .session.keepalive = 60,
        .network.reconnect_timeout_ms = 30000,   /* 5s->30s: broker 不可达时 TLS 重连风暴
                                              * (mbedtls ~40KB 内部内存峰值)会挤掉 BLE
                                              * 连接期分配, 实测 BLE_INIT Malloc failed */
        .network.timeout_ms = 30000,   /* BLE 广播抢占空口时发布变慢, 默认 10s 会误超时 */
        .task.stack_size = 4096,   /* 默认 6144, 开机 BLE+WiFi 同开后 6KB 连续栈可能分配失败 */
    };
    char uri[128] = {0};
    char user[64] = {0};
    char pass[64] = {0};
    webcfg_get_str("mqtt_uri", uri, sizeof(uri), CONFIG_MQTT_HA_BROKER_URI);
    webcfg_get_str("mqtt_user", user, sizeof(user), CONFIG_MQTT_HA_USERNAME);
    webcfg_get_str("mqtt_pass", pass, sizeof(pass), CONFIG_MQTT_HA_PASSWORD);
    if (!uri[0]) return;
    cfg.broker.address.uri = uri;
    cfg.credentials.username = user;
    if (strlen(pass) > 0) {
        cfg.credentials.authentication.password = pass;
    }

    s_client = esp_mqtt_client_init(&cfg);
    if (!s_client) {
        ESP_LOGE(TAG, "Failed to init MQTT client");
        return;
    }
    if (esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL) != ESP_OK ||
        esp_mqtt_client_start(s_client) != ESP_OK) {
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        ESP_LOGE(TAG, "MQTT start failed");
        return;
    }
    ESP_LOGI(TAG, "MQTT client started");
}

void mqtt_ha_init(void)
{
    if (!s_client_mux) {
        s_client_mux = xSemaphoreCreateMutex();
        if (!s_client_mux) {
            ESP_LOGE(TAG, "MQTT mutex unavailable");
            return;
        }
    }
    xSemaphoreTake(s_client_mux, portMAX_DELAY);
    if (!s_client) {
        client_start_locked();
    }
    xSemaphoreGive(s_client_mux);
}

void mqtt_ha_reinit(void)
{
    if (!s_client_mux) {
        return;
    }
    xSemaphoreTake(s_client_mux, portMAX_DELAY);
    s_connected = false;
    if (s_client) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
    }
    s_connected = false;
    client_start_locked();
    xSemaphoreGive(s_client_mux);
}

void mqtt_ha_publish(void)
{
    if (!s_connected || !s_client_mux || xSemaphoreTake(s_client_mux, 0) != pdTRUE) return;
    if (s_connected && s_client) {
        publish_state(s_client);
    }
    xSemaphoreGive(s_client_mux);
}

bool mqtt_ha_is_connected(void)
{
    return s_connected;
}

bool mqtt_ha_is_configured(void)
{
    return s_client != NULL;
}

void mqtt_ha_publish_cmd(const char *device, const char *cmd)
{
    if (!s_connected || !s_client_mux || !device || !cmd) {
        return;
    }
    if (xSemaphoreTake(s_client_mux, pdMS_TO_TICKS(10)) != pdTRUE) {
        ESP_LOGW(TAG, "MQTT client busy");
        return;
    }
    if (s_connected && s_client) {
        char topic[192];
        char prefix[64] = {0};
        webcfg_get_str("mqtt_topic", prefix, sizeof(prefix), CONFIG_MQTT_HA_TOPIC);
        snprintf(topic, sizeof(topic), "%s/HOME/%s", prefix, device);
        if (enqueue(s_client, topic, cmd, strlen(cmd), strlen(cmd) + 1, false)) {
            ESP_LOGI(TAG, "queued %s -> %s", topic, cmd);
        }
    }
    xSemaphoreGive(s_client_mux);
}

/* HA 设备自动化动作: dev_idx(0..N-1, 对应 Web 配置的设备槽位)
 * + act("on"/"off") 发布 smartknob/action, payload = devN_<act>,
 * HA 触发器捕获后在自动化里绑定到真实实体 */
bool mqtt_ha_publish_action(int dev_idx, const char *act)
{
    if (!s_connected || !s_client_mux || dev_idx < 0 || dev_idx >= 999999999 || !act) {
        return false;
    }
    bool queued = false;
    char payload[24];
    snprintf(payload, sizeof(payload), "dev%d_%s", dev_idx + 1, act);
    if (xSemaphoreTake(s_client_mux, pdMS_TO_TICKS(10)) != pdTRUE) {
        ESP_LOGW(TAG, "MQTT client busy");
        return false;
    }
    if (s_connected && s_client) {
        if (enqueue(s_client, "smartknob/action", payload, strlen(payload), sizeof(payload), false)) {
            queued = true;
            ESP_LOGI(TAG, "queued action: %s", payload);
        }
    }
    xSemaphoreGive(s_client_mux);
    return queued;
}

/* 绝对量值通道: smartknob/level/<key>, payload = 整数值.
 * 旋转类调节(温度/风速)用它: 结算后只发一条终值, 惯性滑过若干档
 * 也不会触发多次 HA 动作 */
bool mqtt_ha_publish_level(const char *key, int value)
{
    bool queued = false;
    if (!s_connected || !s_client_mux || !key) {
        return false;
    }
    char topic[64];
    char payload[16];
    snprintf(topic, sizeof(topic), "smartknob/level/%s", key);
    snprintf(payload, sizeof(payload), "%d", value);
    if (xSemaphoreTake(s_client_mux, pdMS_TO_TICKS(10)) != pdTRUE) {
        ESP_LOGW(TAG, "MQTT client busy");
        return false;
    }
    if (s_connected && s_client) {
        queued = enqueue(s_client, topic, payload, strlen(payload), sizeof(payload), false);
        if (queued) ESP_LOGI(TAG, "queued level: %s = %s", topic, payload);
    }
    xSemaphoreGive(s_client_mux);
    return queued;
}
#endif /* CONFIG_MQTT_HA_ENABLE */

/* Web controls use only the HA slot topics. Never accept an arbitrary MQTT topic. */
bool mqtt_ha_home_command(int index, const char *cmd)
{
    if (index < 0 || index >= 999999999 || !cmd) return false;
    if (!strcmp(cmd, "on") || !strcmp(cmd, "off")) return mqtt_ha_publish_action(index, cmd);
    if (!strncmp(cmd, "sync",4) && strlen(cmd)==10 && strspn(cmd+4,"0123456789")==6) {
        char query[24];
        snprintf(query, sizeof(query), "dev%d_sync", index+1);
        return mqtt_ha_publish_level(query, atoi(cmd+4));
    }
    bool fan = cmd[0] == 'f';
    if ((!fan && cmd[0] != 't') || !cmd[1] || strlen(cmd + 1) > 2 ||
        strspn(cmd + 1, "0123456789") != strlen(cmd + 1)) return false;
    int value = atoi(cmd + 1);
    if (fan ? value > 3 : (value < 16 || value > 30)) return false;
    char key[24];
    snprintf(key, sizeof(key), "dev%d_%s", index + 1, fan ? "fan" : "temp");
    return mqtt_ha_publish_level(key, value);
}
