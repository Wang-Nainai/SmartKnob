#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "webcfg.h"
#include "form.h"
#include "hass_cfg.h"
#include "app_state.h"
#include "env_hist.h"
#include "motor.h"
#include "blehid.h"
#include "display.h"
#include "led.h"
#include "esp_wifi.h"

static const char *TAG = "webcfg";

#define CFG_NAMESPACE "webcfg"

static webcfg_apply_cb_t s_apply_cb = NULL;
static webcfg_home_cb_t s_home_cb;

void webcfg_set_home_cb(webcfg_home_cb_t cb)
{
    s_home_cb = cb;
}

static httpd_handle_t s_server = NULL;

static volatile bool s_mqtt = false;
static char s_ip[16] = "0.0.0.0";

/* ---------------- NVS config ---------------- */

void webcfg_get_str(const char *key, char *buf, size_t len, const char *fallback)
{
    nvs_handle_t h;
    if (nvs_open(CFG_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        size_t sz = len;
        if (nvs_get_str(h, key, buf, &sz) != ESP_OK) {
            snprintf(buf, len, "%s", fallback);
        }
        nvs_close(h);
    } else {
        snprintf(buf, len, "%s", fallback);
    }
}

bool webcfg_erase_all(void)
{
    nvs_handle_t h;
    if (nvs_open(CFG_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        esp_err_t err = nvs_erase_all(h);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
        return err == ESP_OK;
    }
    return false;
}

/* ---------------- runtime status ---------------- */

void webcfg_set_mqtt_connected(bool connected)
{
    s_mqtt = connected;
}

void webcfg_set_ip(const char *ip_str)
{
    snprintf(s_ip, sizeof(s_ip), "%s", ip_str);
}

/* i32 配置(NVS "webcfg" 命名空间, 与 UI 亮度/熄屏共用) */
bool webcfg_set_i32(const char *key, int32_t value)
{
    nvs_handle_t h;
    if (nvs_open(CFG_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    esp_err_t err = nvs_set_i32(h, key, value);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK;
}

/* ---------------- URL decoding ---------------- */

static bool read_form(httpd_req_t *req, char *buf, size_t cap, form_field_t *fields, size_t n)
{
    size_t total = req->content_len;
    if (!total || total >= cap) return false;
    size_t have = 0;
    while (have < total) {
        int got = httpd_req_recv(req, buf + have, total - have);
        if (got <= 0) return false;
        have += got;
    }
    buf[total] = 0;
    return !memchr(buf, 0, total) && form_parse(buf, fields, n);
}

#include "web_page.h"

static esp_err_t handler_root(httpd_req_t *req)
{
    ESP_LOGI(TAG, "HTTP GET %s", req->uri);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    return httpd_resp_send(req, (const char *)page_gz, sizeof(page_gz));
}

/* JSON 字符串转义(\n -> \\n, " 与 \ 前加 \\), 通用 helper (转义后保证 JSON 可解析) */
static size_t json_escape(const char *src, char *dst, size_t size)
{
    size_t o = 0;
    for (size_t i = 0; src[i] && o + 2 < size; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            dst[o++] = '\\';
            dst[o++] = (char)c;
        } else if (c == '\n') {
            dst[o++] = '\\';
            dst[o++] = 'n';
        } else {
            dst[o++] = c < 0x20 ? ' ' : (char)c;
        }
    }
    dst[o] = 0;
    return o;
}

static esp_err_t handler_status(httpd_req_t *req)
{
    ESP_LOGI(TAG, "HTTP GET %s", req->uri);
    char buf[1920];
    const esp_app_desc_t *app = esp_app_get_description();
    uint32_t uptime_s = esp_timer_get_time() / 1000000ULL;
    char ssid[33] = {0}, mqtt_uri[128] = {0}, mqtt_user[64] = {0};
    webcfg_get_str("wifi_ssid", ssid, sizeof(ssid), "");
    webcfg_get_str("mqtt_uri", mqtt_uri, sizeof(mqtt_uri), "");
    webcfg_get_str("mqtt_user", mqtt_user, sizeof(mqtt_user), "");
    /* 不把内嵌用户信息的旧地址回填到浏览器。 */
    if (strchr(mqtt_uri, '@')) mqtt_uri[0] = 0;
    /* 用户自设字符串可能含 " 或 \ —— 直接 %s 会破坏 JSON 使整页 /status 失败 */
    char ssid_e[66] = {0}, uri_e[256] = {0}, user_e[128] = {0};
    json_escape(ssid, ssid_e, sizeof(ssid_e));
    json_escape(mqtt_uri, uri_e, sizeof(uri_e));
    json_escape(mqtt_user, user_e, sizeof(user_e));
    hass_device_cfg_t list[HASS_MAX_DEVICES];
    int dn = hass_cfg_load(list, HASS_MAX_DEVICES);
    char devcfg[256], devjson[512], states[256];
    size_t o = 0, pos = 0;
    devcfg[0] = states[0] = 0;
    for (int i = 0; i < dn; i++) {
        hass_state_t st = hass_state_get(list[i].id);
        int nw = snprintf(devcfg+o,sizeof(devcfg)-o,"%s,%s,%d\n",list[i].name,
                          list[i].type == HASS_TYPE_AC ? "空调" : "灯",list[i].id);
        int ns = snprintf(states+pos,sizeof(states)-pos,"%s[%d,%d,%d,%u,%u]",i?",":"",
                          st.power,st.temp,st.fan,st.seq,st.probe);
        if (nw < 0 || (size_t)nw >= sizeof(devcfg)-o || ns < 0 || (size_t)ns >= sizeof(states)-pos)
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "invalid devices");
        o += nw;
        pos += ns;
    }
    json_escape(devcfg,devjson,sizeof(devjson));
    app_env_t env;
    app_state_get_env(&env);

    /* rssi (STA 已连接时有效) */
    int rssi = 0;
    wifi_ap_record_t ap_info;
    if (app_state_get_wifi() && esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
        rssi = ap_info.rssi;
    }

    char ap_ssid[33] = {0}, ap_ip[16] = {0};
    bool ap = app_state_get_ap(ap_ssid, sizeof(ap_ssid), ap_ip, sizeof(ap_ip));
    char ap_ssid_e[66] = {0};
    json_escape(ap_ssid, ap_ssid_e, sizeof(ap_ssid_e));

    int n = snprintf(buf, sizeof(buf),
                     "{\"ip\":\"%s\",\"ssid\":\"%s\",\"mqtt_uri\":\"%s\",\"mqtt_user\":\"%s\","
                     "\"hass_devices\":\"%s\",\"states\":[%s],"
                     "\"wifi\":%s,\"mqtt\":%s,\"ap\":%s,\"ap_ssid\":\"%s\",\"ap_ip\":\"%s\","
                     "\"ble\":%s,"
                     "\"has_data\":%s,\"co2\":%u,\"temp\":%.1f,\"rh\":%.1f,"
                     "\"motor_ready\":%s,\"feedback_enabled\":%s,"
                     "\"motor_mode\":%d,\"motor_pos\":%ld,"
                     "\"brightness\":%d,\"timeout\":%d,"
                     "\"heap\":%u,\"rssi\":%d,"
                     "\"version\":\"%s\",\"uptime\":\"%ud %02uh %02um\"}",
                     s_ip, ssid_e, uri_e, user_e, devjson, states,
                     app_state_get_wifi() ? "true" : "false",
                     s_mqtt ? "true" : "false",
                     ap ? "true" : "false",
                     ap_ssid_e, ap_ip,
                     blehid_is_connected() ? "true" : "false",
                     env.has_data ? "true" : "false", env.co2_ppm, (double)env.temperature_c, (double)env.humidity_pct,
                     motor_is_ready() ? "true" : "false", motor_feedback_enabled() ? "true" : "false",
                     (int)motor_get_mode(), (long)motor_get_position(),
                     display_get_brightness(), display_get_screen_timeout() / 60,
                     (unsigned)esp_get_free_heap_size(), rssi,
                     app->version,
                     (unsigned int)(uptime_s / 86400), (unsigned int)((uptime_s % 86400) / 3600),
                     (unsigned int)((uptime_s % 3600) / 60));
    if (n < 0 || (size_t)n >= sizeof(buf)) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "status too long");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, buf, n);
}

/* 一次取得完整快照，分批发送，避免每个数值占用一个 HTTP 块。 */
static esp_err_t handler_envhist(httpd_req_t *req)
{
    env_sample_t *rows = malloc(ENV_DAY_N * sizeof(*rows));
    if (!rows) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    int count = env_hist_snapshot(rows, true, NULL);
    httpd_resp_set_type(req, "application/json");
    char buf[512];
    uint32_t now = esp_timer_get_time() / 1000000LL;
    time_t wall = time(NULL);
    uint32_t epoch = wall > 1577836800 ? (uint32_t)wall : 0;
    int len = snprintf(buf, sizeof(buf), "{\"iv_s\":%d,\"n\":%d,\"epoch_s\":%lu,\"co2\":[",
                       ENV_DAY_MS / 1000, count, (unsigned long)epoch);
    esp_err_t rc = ESP_OK;
    for (int col = 0; col < 4; col++) {
        if (col) {
            len += snprintf(buf + len, sizeof(buf) - len, "],\"%s\":[", col == 1 ? "temp" : col == 2 ? "rh" : "age_s");
        }
        for (int i = 0; i < count; i++) {
            int v = col == 0 ? rows[i].co2 : col == 1 ? rows[i].temp_x10 :
                    col == 2 ? rows[i].rh_x10 : (int)(now - rows[i].uptime_s);
            len += snprintf(buf + len, sizeof(buf) - len, "%s%d", i ? "," : "", v);
            if (len > sizeof(buf) - 32) {
                rc = httpd_resp_send_chunk(req, buf, len);
                if (rc != ESP_OK) goto done;
                len = 0;
            }
        }
    }
    len += snprintf(buf + len, sizeof(buf) - len, "]}");
    rc = httpd_resp_send_chunk(req, buf, len);
    if (rc == ESP_OK) rc = httpd_resp_send_chunk(req, NULL, 0);
done:
    free(rows);
    return rc;
}

/* ---------------- 设备控制 API (POST /api/set, body: action=&value=) ---------------- */

static esp_err_t handler_api_set(httpd_req_t *req)
{
    char body[256];
    form_field_t fields[] = {{"action", 31, NULL}, {"value", 63, NULL}};
    if (!read_form(req, body, sizeof(body), fields, 2) || !fields[0].value) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad form");
        return ESP_FAIL;
    }
    const char *action = fields[0].value;
    const char *value = fields[1].value ? fields[1].value : "";
    const char *msg = "OK";
    int v = 0;
    if (!strcmp(action, "motor_mode") || !strcmp(action, "brightness") || !strcmp(action, "timeout")) {
        if (!*value || strlen(value) > 3 || strspn(value, "0123456789") != strlen(value)) {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid number");
        }
        v = (int)strtol(value, NULL, 10);
    }

    if (!strcmp(action, "motor_mode")) {
        if (v >= motor_get_mode_count()) {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid mode");
        }
        if (!motor_is_ready())
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "电机尚未就绪");
        motor_set_mode((motor_mode_t)v, 0, 0);
        msg = "motor mode set";
    } else if (!strcmp(action, "shake")) {
        if (!motor_is_ready() || !motor_feedback_enabled())
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "力反馈不可用");
        motor_shake(3, 40);
        msg = "motor shake";
    } else if (!strcmp(action, "estop")) {
        motor_disable();
        msg = "已请求暂停力反馈，切换模式后恢复";
    } else if (!strcmp(action, "brightness")) {
        if (v < 10) v = 10;
        if (v > 100) v = 100;
        if (!webcfg_set_i32("brightness", v))
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "亮度保存失败");
        display_set_brightness(v);
        msg = "brightness set";
    } else if (!strcmp(action, "timeout")) {
        if (v < 0) v = 0;
        if (v > 30) v = 30;
        if (!webcfg_set_i32("timeout", v))
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "熄屏时长保存失败");
        display_set_screen_timeout(v * 60);
        msg = "screen timeout set";
    } else if (!strcmp(action, "led")) {
        /* value = RRGGBB */
        if (strlen(value) != 6 || strspn(value, "0123456789abcdefABCDEF") != 6) {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "expected RRGGBB");
        }
        unsigned long rgb = strtoul(value, NULL, 16);
        led_set_color((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
        msg = "led set";
    } else if (!strcmp(action, "home")) {
        /* <id>:<L|A>:<command>:<name>. Recheck the saved mapping for stale tabs. */
        char guard[8];
        if (httpd_req_get_hdr_value_str(req, "X-SmartKnob", guard, sizeof(guard)) != ESP_OK ||
            strcmp(guard, "home") || strlen(value) < 7)
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "家居请求格式错误");
        size_t digits = strspn(value,"0123456789");
        if (digits == 0 || digits > 9 || value[digits] != ':' ||
            strlen(value+digits) < 6 || value[digits+2] != ':')
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "设备标识错误");
        int id = atoi(value);
        hass_device_cfg_t list[HASS_MAX_DEVICES];
        int count = hass_cfg_load(list,HASS_MAX_DEVICES), idx = 0;
        while (idx < count && list[idx].id != id) idx++;
        char *cmd = fields[1].value + digits + 3;
        char *name = strchr(cmd, ':');
        if (!name || idx >= count)
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "请刷新家居列表");
        *name++ = 0;
        bool ac = list[idx].type == HASS_TYPE_AC;
        if (strcmp(name, list[idx].name) || value[digits+1] != (ac ? 'A' : 'L') ||
            (!ac && strncmp(cmd,"sync",4) && strcmp(cmd, "on") && strcmp(cmd, "off")))
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "设备配置已更改，请刷新");
        if (!s_mqtt || !s_home_cb || !s_home_cb(id-1, cmd))
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "未能发送，请检查 MQTT 和控制参数");
        msg = "queued";
    } else if (!strcmp(action, "ble_disc")) {
        blehid_disconnect();
        msg = "BLE HID disconnecting";
    } else if (!strcmp(action, "hid")) {
        /* 网页遥控电脑: 通过 BLE HID 转发消费控制/滚轮 */
        if (!blehid_is_connected()) {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "请先连接蓝牙");
        } else if (!strcmp(value, "vol_up")) {
            blehid_consumer_send(HID_CONSUMER_VOLUME_UP);
            msg = "volume up";
        } else if (!strcmp(value, "vol_dn")) {
            blehid_consumer_send(HID_CONSUMER_VOLUME_DOWN);
            msg = "volume down";
        } else if (!strcmp(value, "mute")) {
            blehid_consumer_send(HID_CONSUMER_MUTE);
            msg = "mute toggle";
        } else if (!strcmp(value, "play")) {
            blehid_consumer_send(HID_CONSUMER_PLAY_PAUSE);
            msg = "play/pause";
        } else if (!strcmp(value, "next")) {
            blehid_consumer_send(HID_CONSUMER_SCAN_NEXT);
            msg = "next track";
        } else if (!strcmp(value, "prev")) {
            blehid_consumer_send(HID_CONSUMER_SCAN_PREV);
            msg = "prev track";
        } else if (!strcmp(value, "scr_up")) {
            blehid_mouse_scroll(2);
            msg = "scroll up";
        } else if (!strcmp(value, "scr_dn")) {
            blehid_mouse_scroll(-2);
            msg = "scroll down";
        } else {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "未知蓝牙指令");
        }
    } else {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "未知操作");
    }

    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t handler_save(httpd_req_t *req)
{
    char body[1536];
    enum {SSID, WIFI_PASS, URI, USER, MQTT_PASS, CLEAR_MQTT, DEVICES, FIELD_COUNT};
    form_field_t f[FIELD_COUNT] = {
        {"wifi_ssid", 32, NULL}, {"wifi_pass", 63, NULL}, {"mqtt_uri", 127, NULL},
        {"mqtt_user", 63, NULL}, {"mqtt_pass", 63, NULL}, {"clear_mqtt", 1, NULL},
        {"hass_devices", 255, NULL},
    };
    if (!read_form(req, body, sizeof(body), f, FIELD_COUNT)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "表单不完整或字段超过字节上限");
        return ESP_FAIL;
    }
    if (f[DEVICES].value) {
        for (int i = 0; i < DEVICES; i++) {
            if (f[i].value) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "请分别保存两个表单");
        }
        if (!hass_cfg_save(f[DEVICES].value)) {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "设备列表无效或保存失败");
        }
        return httpd_resp_sendstr(req, "设备列表已保存");
    } else {
        if (f[URI].value && strchr(f[URI].value, '@')) {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "请使用单独的 MQTT 用户名和密码字段");
        }
        if (f[CLEAR_MQTT].value && strcmp(f[CLEAR_MQTT].value, "1")) {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid clear flag");
        }
        /* 空密码表示未编辑。用户明确选择清除时写入空串，防止回退至编译默认密码。 */
        if (f[WIFI_PASS].value && !*f[WIFI_PASS].value) f[WIFI_PASS].value = NULL;
        if (f[MQTT_PASS].value && !*f[MQTT_PASS].value) f[MQTT_PASS].value = NULL;
        if (f[CLEAR_MQTT].value) f[MQTT_PASS].value = "";
        if (f[URI].value) {
            char old_uri[128];
            webcfg_get_str("mqtt_uri", old_uri, sizeof(old_uri), "");
            if (!*f[URI].value && strchr(old_uri, '@')) f[URI].value = NULL;
            if (f[URI].value && strcmp(old_uri, f[URI].value) && !f[MQTT_PASS].value) {
                return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                    "更改 MQTT 地址时请重新输入密码，无密码请勾选清除");
            }
        }
        nvs_handle_t h;
        esp_err_t err = nvs_open(CFG_NAMESPACE, NVS_READWRITE, &h);
        if (err == ESP_OK) {
            for (int i = 0; i <= MQTT_PASS && err == ESP_OK; i++) {
                if (!f[i].value) continue;
                if (*f[i].value || i == MQTT_PASS) {
                    err = nvs_set_str(h, f[i].name, f[i].value);
                } else {
                    err = nvs_erase_key(h, f[i].name);
                    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
                }
            }
            if (err == ESP_OK) err = nvs_commit(h);
            nvs_close(h);
        }
        if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "配置写入失败");
    }
    httpd_resp_sendstr(req, "配置已保存，正在重连...");
    ESP_LOGI(TAG, "config saved, applying");
    if (s_apply_cb) {
        s_apply_cb();
    }
    return ESP_OK;
}

static esp_err_t handler_ota(httpd_req_t *req)
{
    esp_ota_handle_t ota_handle;
    const esp_partition_t *update = esp_ota_get_next_update_partition(NULL);
    if (!update) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no OTA partition");
        return ESP_FAIL;
    }
    if (req->content_len <= 0 || req->content_len > update->size) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad firmware size");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "OTA start: %d bytes -> %s", req->content_len, update->label);
    if (esp_ota_begin(update, req->content_len, &ota_handle) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "ota begin failed");
        return ESP_FAIL;
    }

    char *buf = malloc(4096);
    if (!buf) {
        esp_ota_abort(ota_handle);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no mem");
        return ESP_FAIL;
    }

    int remaining = req->content_len;
    while (remaining > 0) {
        int recv = httpd_req_recv(req, buf, remaining < 4096 ? remaining : 4096);
        if (recv <= 0) {
            free(buf);
            esp_ota_abort(ota_handle);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "recv failed");
            return ESP_FAIL;
        }
        if (esp_ota_write(ota_handle, buf, recv) != ESP_OK) {
            free(buf);
            esp_ota_abort(ota_handle);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write failed");
            return ESP_FAIL;
        }
        remaining -= recv;
    }
    free(buf);

    if (esp_ota_end(ota_handle) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "ota end failed");
        return ESP_FAIL;
    }
    if (esp_ota_set_boot_partition(update) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "set boot partition failed");
        return ESP_FAIL;
    }

    httpd_resp_sendstr(req, "烧录完成，设备即将重启...");
    ESP_LOGI(TAG, "OTA success, rebooting");
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
    return ESP_OK;
}

static esp_err_t handler_restart(httpd_req_t *req)
{
    httpd_resp_sendstr(req, "OK");
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
    return ESP_OK;
}

static esp_err_t handler_factory_reset(httpd_req_t *req)
{
    if (!webcfg_erase_all())
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "清除设置失败，未重启");
    httpd_resp_sendstr(req, "已清除网页配置，正在重启");
    ESP_LOGW(TAG, "factory reset via web");
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
    return ESP_OK;
}

void webcfg_start(void)
{
    /* 可能被 app_main(AP 回退) 和 WiFi 事件任务(连上路由器)并发调用:
     * 临界区只保护 check+flag, httpd_start 本身在临界区外, 仅一方执行 */
    static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
    static bool s_starting = false;
    bool go = false;

    portENTER_CRITICAL(&s_mux);
    if (!s_server && !s_starting) {
        s_starting = true;
        go = true;
    }
    portEXIT_CRITICAL(&s_mux);
    if (!go) {
        return;
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
#if CONFIG_WEBCFG_ENABLE
    cfg.server_port = CONFIG_WEBCFG_HTTP_PORT;
#else
    return;
#endif
    cfg.max_uri_handlers = 8;
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    /* coex + BLE HID 并存时出方向很慢, 5s 默认值会把 10KB 页面
     * 发送超时(EAGAIN); 放宽到 20s, 慢链路也能完成 */
    cfg.send_wait_timeout = 20;
    cfg.recv_wait_timeout = 20;

    esp_err_t hs_err = httpd_start(&s_server, &cfg);
    if (hs_err != ESP_OK) {
        ESP_LOGE(TAG, "failed to start HTTP server: %s (0x%x)",
                 esp_err_to_name(hs_err), (unsigned)hs_err);
        portENTER_CRITICAL(&s_mux);
        s_starting = false;
        portEXIT_CRITICAL(&s_mux);
        return;
    }

    httpd_uri_t uris[] = {
        {.uri = "/",      .method = HTTP_GET,  .handler = handler_root,     .user_ctx = NULL},
        {.uri = "/status",.method = HTTP_GET,  .handler = handler_status,   .user_ctx = NULL},
        {.uri = "/api/envhist",.method = HTTP_GET,.handler = handler_envhist,.user_ctx = NULL},
        {.uri = "/save",  .method = HTTP_POST, .handler = handler_save,     .user_ctx = NULL},
        {.uri = "/api/set",.method = HTTP_POST,.handler = handler_api_set,  .user_ctx = NULL},
        {.uri = "/ota",   .method = HTTP_POST, .handler = handler_ota,      .user_ctx = NULL},
        {.uri = "/restart",.method = HTTP_POST,.handler = handler_restart,  .user_ctx = NULL},
        {.uri = "/factory_reset",.method = HTTP_POST,.handler = handler_factory_reset,.user_ctx = NULL},
    };
    for (int i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        if (httpd_register_uri_handler(s_server, &uris[i]) != ESP_OK) {
            ESP_LOGW(TAG, "failed to register uri %s", uris[i].uri);
        }
    }
    ESP_LOGI(TAG, "web config server ready on port %d", cfg.server_port);
}

void webcfg_set_apply_cb(webcfg_apply_cb_t cb)
{
    s_apply_cb = cb;
}
