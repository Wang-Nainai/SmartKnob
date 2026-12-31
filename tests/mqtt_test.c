/* Run via tests/run_host.py. Stub the client, not the discovery state machine. */
#include <assert.h>
#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../components/hass_cfg/include/hass_cfg.h"

typedef int *esp_mqtt_client_handle_t;
typedef int *SemaphoreHandle_t;
typedef int motor_mode_t;
typedef struct { int has_data; unsigned co2_ppm; float temperature_c, humidity_pct; } app_env_t;
static app_env_t sample;
unsigned hass_cfg_generation(void) { return 0; }
static int devices, queued, rejected, busy, mode, led, shakes;
static char last_topic[200], last_payload[512];
#define CONFIG_MQTT_HA_CLIENT_ID "knob_test"
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define pdTRUE 1
#define xSemaphoreTake(lock,wait) (!busy)
#define xSemaphoreGive(lock) ((void)0)
#define motor_get_mode_count() 13
#define motor_set_mode(m,n,p) (mode = (m))
#define motor_shake(s,t) (++shakes)
#define led_set_color(r,g,b) (led = ((r)<<16) | ((g)<<8) | (b))
#define app_state_get_env(out) (*(out) = sample)
int hass_cfg_load(hass_device_cfg_t *cfg, int max)
{
    assert(devices <= max);
    for(int i=0;i<devices;i++)cfg[i].id=i+1;
    return devices;
}
static int esp_mqtt_client_enqueue(esp_mqtt_client_handle_t client, const char *topic,
                                   const char *payload, int length, int qos, bool retain, bool store)
{
    assert(client && qos == 1 && store);
    assert(length >= 0 && (size_t)length == strlen(payload));
    assert(strlen(topic) < sizeof(last_topic) && strlen(payload) < sizeof(last_payload));
    assert(retain == (strstr(topic, "/config") != NULL));
    if (rejected) return -1;
    strcpy(last_topic, topic);
    strcpy(last_payload, payload);
    return ++queued;
}
#include "mqtt_logic.h"

static void command(const char *name, const char *payload)
{
    char topic[64];
    int len = snprintf(topic, sizeof(topic), "smartknob/cmnd/%s", name);
    handle_cmnd(topic, len, payload, (int)strlen(payload));
}

int main(void)
{
    devices = 6;
    s_client = &queued;
    s_client_mux = &busy;
    mqtt_ha_discovery_step();
    assert(!queued);
    s_session++;
    s_connected = true;
    publish_discovery(s_client);
    assert(queued == 3);
    publish_state(s_client);
    assert(queued == 3);
    sample = (app_env_t){1, 542, -1.5f, 37.5f};
    publish_state(s_client);
    assert(!strcmp(last_payload, "{\"co2\":542,\"temp\":-1.5,\"rh\":37.5}"));
    busy = 1;
    mqtt_ha_discovery_step();
    assert(queued == 4);
    busy = 0;
    for (size_t i = 0; i < LEGACY_TRIG_NUM; i++) mqtt_ha_discovery_step();
    assert(!*last_payload);
    rejected = 1;
    mqtt_ha_discovery_step();
    assert(!mqtt_ha_publish_level("dev2_temp", 23));
    rejected = 0;
    mqtt_ha_discovery_step();
    assert(strstr(last_topic, "/dev1_on/config") && strstr(last_payload, "\"dev1_on\""));
    for (int i = 1; i < 12; i++) mqtt_ha_discovery_step();
    assert(strstr(last_topic, "/dev6_off/config"));
    devices = 1;
    s_session++;
    int start = queued;
    for (size_t i = 0; i < LEGACY_TRIG_NUM + 10; i++) mqtt_ha_discovery_step();
    assert((size_t)(queued - start) == LEGACY_TRIG_NUM + 2);
    assert(mqtt_ha_publish_level("dev1_temp", 19));
    assert(!strcmp(last_topic, "smartknob/level/dev1_temp") && !strcmp(last_payload, "19"));
    assert(mqtt_ha_home_command(0,"on") && !strcmp(last_topic,"smartknob/action") && !strcmp(last_payload,"dev1_on"));
    assert(mqtt_ha_home_command(5,"off") && !strcmp(last_payload,"dev6_off"));
    assert(mqtt_ha_home_command(3,"t26") && !strcmp(last_topic,"smartknob/level/dev4_temp") && !strcmp(last_payload,"26"));
    assert(mqtt_ha_home_command(3,"f0") && !strcmp(last_topic,"smartknob/level/dev4_fan") && !strcmp(last_payload,"0"));
    assert(!mqtt_ha_home_command(-1,"on") && !mqtt_ha_home_command(999999999,"on"));
    assert(!mqtt_ha_home_command(0,"f4") && !mqtt_ha_home_command(1,"t31") && !mqtt_ha_home_command(1,"t15"));
    assert(!mqtt_ha_home_command(3,"t2a") && !mqtt_ha_home_command(3,"#"));
    assert(mqtt_ha_home_command(999999998,"sync123456") && !strcmp(last_topic,"smartknob/level/dev999999999_sync"));
    assert(mqtt_ha_home_command(999999998,"off") && !strcmp(last_payload,"dev999999999_off"));
    rejected=1; assert(!mqtt_ha_home_command(0,"on")); rejected=0;
    command("mode", "12");
    command("mode", "13");
    command("mode", "bad");
    command("mode", "");
    assert(mode == 12);
    command("led", "012AaB");
    command("led", "xyzxyz");
    assert(led == 0x012aab);
    command("shake", "");
    assert(shakes == 1);
    puts("MQTT discovery, reconnect, state, retry and command tests passed");
    return 0;
}
