/* Run via tests/run_host.py. Host-only replacements for peripherals and clocks. */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <time.h>
#define time(x) ((time_t)0)
#include <stdlib.h>
#include <stdlib.h>
#include <string.h>
#include "../components/webcfg/form.h"
#include "../components/hass_cfg/include/hass_cfg.h"

static int64_t clock_us;
static int locked;
typedef int *SemaphoreHandle_t;
#define xSemaphoreCreateMutex() (&locked)
#define xSemaphoreTake(m,t) do { assert(!locked); locked = 1; } while (0)
#define xSemaphoreGive(m) do { assert(locked); locked = 0; } while (0)
#define esp_timer_get_time() clock_us
#define heap_caps_calloc(n,size,cap) calloc(n,size)
#include "../components/env_hist/env_hist.c"

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_CRC 2
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define SCD40_CMD_DATA_READY 0xE4B8
static int fault, heals;
static uint8_t scd40_crc8(const uint8_t *, size_t);
static int reply(uint8_t *buf)
{
    if (fault == 1) return 1;
    buf[0] = 0x80;
    buf[1] = fault == 0 ? 6 : 0;
    buf[2] = scd40_crc8(buf, 2) ^ (fault == 2);
    return 0;
}
#define i2c_master_transmit_receive(dev,cmd,n,buf,len,timeout) ((void)(cmd), reply(buf))
#define scd40_restart_measurement() (++heals)

typedef struct { size_t content_len; const char *body; } httpd_req_t;
static int httpd_req_recv(httpd_req_t *req, char *dst, size_t len)
{
    if (!req->body[0]) return 0;
    size_t n = strlen(req->body);
    if (n > len) n = len;
    if (n > 3) n = 3;
    memcpy(dst, req->body, n);
    req->body += n;
    return (int)n;
}
static char response[48000];
static int chunks, fail_at;
#define httpd_resp_set_type(...) ((void)0)
#define httpd_resp_send_err(...) (-1)
static int httpd_resp_sendstr(httpd_req_t *r,const char *s){return ESP_OK;}
#define ESP_FAIL (-1)
#define ESP_ERR_NVS_NOT_FOUND 3
typedef int nvs_handle_t;
static int saves, applies, nvs_fail;
static char saved_wifi[64] = "existing", saved_mqtt[64] = "existing";
#define nvs_open(ns,mode,h) (*(h) = 1, ESP_OK)
#define nvs_close(h) ((void)(h))
#define nvs_erase_key(h,key) ESP_OK
#define nvs_commit(h) (nvs_fail)
#define hass_cfg_save(text) ((text)[0] != 0)
#define webcfg_get_str(k,dst,n,fallback) strcpy(dst,"mqtt://old")
static void did_apply(void) { applies++; }
static void (*s_apply_cb)(void) = did_apply;
static int nvs_set_str(nvs_handle_t h, const char *key, const char *value)
{
    saves++;
    if (!strcmp(key, "wifi_pass")) strcpy(saved_wifi, value);
    if (!strcmp(key, "mqtt_pass")) strcpy(saved_mqtt, value);
    return ESP_OK;
}
static int httpd_resp_send_chunk(httpd_req_t *req, const char *data, int n)
{
    assert(!locked && n >= 0 && n < 512);
    if (++chunks == fail_at) return -1;
    assert(strlen(response) + n < sizeof(response));
    if (data) strncat(response, data, n);
    return 0;
}
#define METRIC_CO2 0
#define METRIC_TEMP 1
#define METRIC_RH 2
typedef struct { int count; uint8_t metric; env_sample_t samples[ENV_HIST_N]; } env_data_t;
typedef char lv_obj_t;
#define lv_label_set_text(dst,src) strcpy(dst,src)
#include "audit_logic.h"

static void test_form(void)
{
    const char *text = "name=a%26b%3D1%2B+z&other=abc";
    char buf[128];
    form_field_t fields[] = {{"name", 16, NULL}, {"other", 3, NULL}};
    httpd_req_t req = {strlen(text), text};
    assert(read_form(&req, buf, sizeof(buf), fields, 2));
    assert(!strcmp(fields[0].value, "a&b=1+ z") && !strcmp(fields[1].value, "abc"));
    const char *bad[] = {"name=%", "name=%0", "name=%00", "name=%ZZ", "other=abcd",
                         "name=x&name=y", "unnamed=z", "name"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        fields[0].value = fields[1].value = NULL;
        req = (httpd_req_t){strlen(bad[i]), bad[i]};
        assert(!read_form(&req, buf, sizeof(buf), fields, 2));
    }
    req = (httpd_req_t){64, "name=x"};
    assert(!read_form(&req, buf, sizeof(buf), fields, 2));
    json_escape("a\"\\\nb", buf, sizeof(buf));
    assert(!strcmp(buf, "a\\\"\\\\\\nb"));
    hass_device_cfg_t devices[HASS_MAX_DEVICES];
    assert(parse_lines("客厅，灯\r\n卧室,ac\n12345678901234567灯,light", devices, 6) == 3);
    assert(devices[0].type == HASS_TYPE_LIGHT && devices[1].type == HASS_TYPE_AC);
    assert(!strcmp(devices[2].name, "12345678901234567"));
}

static int save(const char *text)
{
    httpd_req_t req = {strlen(text), text};
    return handler_save(&req);
}

static void test_save(void)
{
    assert(save("wifi_pass=&mqtt_pass=&mqtt_uri=mqtt%3A%2F%2Fold") == ESP_OK);
    assert(!strcmp(saved_wifi, "existing") && !strcmp(saved_mqtt, "existing"));
    assert(save("mqtt_uri=mqtt%3A%2F%2Fnew&mqtt_pass=") != ESP_OK);
    assert(save("wifi_ssid=abc&wifi_pass=bad%") != ESP_OK);
    assert(saves == 1 && applies == 1);
    assert(save("wifi_pass=x%26z%3Da%2Bbc&mqtt_pass=ok%25") == ESP_OK);
    assert(!strcmp(saved_wifi, "x&z=a+bc") && !strcmp(saved_mqtt, "ok%"));
    assert(save("mqtt_uri=mqtt%3A%2F%2Fnew&clear_mqtt=1") == ESP_OK);
    assert(saved_mqtt[0] == 0 && applies == 3);
    nvs_fail = 1;
    assert(save("mqtt_user=x") != ESP_OK && applies == 3);
}

static void test_history(void)
{
    env_sample_t rows[ENV_DAY_N];
    uint32_t seq;
    assert(env_hist_init());
    assert(handler_envhist(NULL) == 0);
    assert(!strcmp(response, "{\"iv_s\":60,\"n\":0,\"epoch_s\":0,\"co2\":[],\"temp\":[],\"rh\":[],\"age_s\":[]}"));
    env_hist_push_if_due(400, -1.5f, 45);
    clock_us = 59999999;
    env_hist_push_if_due(500, 0, 50);
    assert(env_hist_snapshot(rows, true, &seq) == 1 && seq == 1 && rows[0].temp_x10 == -15);
    for (int i = 1; i <= 1500; i++) {
        clock_us = (int64_t)i * 60000000;
        env_hist_push_if_due(400 + i, -1.5f, 45);
    }
    assert(env_hist_snapshot(rows, false, &seq) == 120 && rows[0].co2 == 1781);
    assert(env_hist_snapshot(rows, true, &seq) == 1440 && seq == 1501);
    for (int i = 0; i < 1440; i++) assert(rows[i].co2 == 461 + i && rows[i].rh_x10 == 450);
    response[0] = 0;
    chunks = 0;
    assert(handler_envhist(NULL) == 0 && chunks < 80);
    assert(strstr(response, "1899,1900],\"temp\":[-15,-15,") && strstr(response, "],\"rh\":[450,"));
    chunks = 0;
    assert(strstr(response, "\"age_s\":[86340,86280,"));
    clock_us += 193000000;
    env_hist_push_if_due(420, 21, 42);
    assert(env_hist_snapshot(rows,true,&seq)==1440 && rows[1439].uptime_s-rows[1438].uptime_s==193);
    fail_at = 2;
    response[0] = 0;
    assert(handler_envhist(NULL) != 0 && chunks == 2 && !locked);
    free(s_hist);
}

int main(void)
{
    test_form();
    test_save();
    test_history();
    char label[20];
    env_axis_label(label, METRIC_TEMP, -126);
    assert(!strcmp(label, "-12.6"));
    env_data_t env = {.count=1, .samples={{6000, -300, 700}}};
    for (int i = 0; i < 3; i++) {
        int32_t lo, hi;
        env.metric = i;
        env_metric_autorange(&env, &lo, &hi);
        assert(lo < hi);
    }
    bool ready = false;
    assert(scd40_data_ready(&ready) == ESP_OK && ready);
    for (int i = 0; i < 150; i++) {
        fault = i % 3 + 1;
        scd40_data_ready(&ready);
        assert(heals == (i >= 29) + (i >= 59) + (i >= 149));
    }
    fault = 0;
    assert(scd40_data_ready(&ready) == ESP_OK && ready);
    fault = 2;
    for (int i = 0; i < 30; i++) assert(scd40_data_ready(&ready) == ESP_ERR_INVALID_CRC);
    assert(heals == 4);
    puts("form, HA, history, chart and SCD40 tests passed");
    return 0;
}
