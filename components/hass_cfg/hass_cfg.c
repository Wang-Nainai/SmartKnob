#include "hass_cfg.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"

#define TAG "hass_cfg"

#define HASS_CFG_NS "webcfg"
#define HASS_CFG_KEY "hass_devices"

static const hass_device_cfg_t s_defaults[HASS_MAX_DEVICES] = {
    { "\xE5\x8D\xA7\xE5\xAE\xA4\xE7\x81\xAF", HASS_TYPE_LIGHT, 0 },   /* 卧室灯 */
    { "\xE5\xAE\xA2\xE5\x8E\x85\xE7\x81\xAF", HASS_TYPE_LIGHT, 0 },   /* 客厅灯 */
    { "\xE8\xBF\x87\xE9\x81\x93\xE7\x81\xAF", HASS_TYPE_LIGHT, 0 },   /* 过道灯 */
    { "\xE5\x8D\xA7\xE5\xAE\xA4\xE7\xA9\xBA\xE8\xB0\x83", HASS_TYPE_AC, 0 }, /* 卧室空调 */
};
#define HASS_DEFAULT_NUM 4

static uint8_t parse_type(const char *t)
{
    while (*t == ' ' || *t == '\t') t++;
    size_t len = strlen(t);
    while (len > 0 && (t[len - 1] == ' ' || t[len - 1] == '\t')) {
        len--;
    }
    if (len == 3 && !strncmp(t, "\xE7\x81\xAF", 3)) {               /* 灯 */
        return HASS_TYPE_LIGHT;
    }
    if (len == 6 && !strncmp(t, "\xE7\xA9\xBA\xE8\xB0\x83", 6)) {   /* 空调 */
        return HASS_TYPE_AC;
    }
    if (len == 5 && !strncmp(t, "light", 5)) {
        return HASS_TYPE_LIGHT;
    }
    if (len == 2 && !strncmp(t, "ac", 2)) {
        return HASS_TYPE_AC;
    }
    return 0xFF;
}

/* 找 UTF-8 全角逗号（EF BC 8C）或 ASCII 逗号, 返回指向分隔符的指针 */
static char *find_comma(char *s)
{
    for (char *p = s; *p; p++) {
        if (*p == ',') {
            return p;
        }
        if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBC &&
            (unsigned char)p[2] == 0x8C) {
            return p;
        }
    }
    return NULL;
}

/* 名称按字节上限截断, 且不切断 UTF-8 多字节序列 */
static size_t utf8_safe_len(const char *s, size_t max_bytes)
{
    size_t len = strlen(s);
    if (len <= max_bytes) {
        return len;
    }
    size_t nl = max_bytes;
    /* 被切位置的后续字节是 UTF-8 连续字节(10xxxxxx)则回退 */
    while (nl > 0 && ((unsigned char)s[nl] & 0xC0) == 0x80) {
        nl--;
    }
    /* 最后保留的字节若是 lead 字节且序列不完整, 丢弃该字符 */
    if (nl > 0 && (unsigned char)s[nl - 1] >= 0x80) {
        size_t start = nl - 1;
        while (start > 0 && ((unsigned char)s[start] & 0xC0) == 0x80) {
            start--;
        }
        unsigned char lead = (unsigned char)s[start];
        size_t seq = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
        if (start + seq > nl) {
            nl = start;
        }
    }
    return nl;
}

static int parse_lines(const char *text, hass_device_cfg_t *out, int max)
{
    int n = 0;
    const char *p = text;
    char buf[HASS_NAME_MAX_BYTES + 24];
    while (n < max && p && *p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len >= sizeof(buf)) {
            len = sizeof(buf) - 1;
        }
        memcpy(buf, p, len);
        buf[len] = 0;
        /* 去尾部 \r 与空格 */
        size_t bl = strlen(buf);
        while (bl > 0 && (buf[bl - 1] == '\r' || buf[bl - 1] == ' ')) {
            buf[--bl] = 0;
        }
        if (bl > 0) {
            char *comma = find_comma(buf);
            if (comma) {
                char *type_str = comma + (*comma == ',' ? 1 : 3);
                char *suffix = strchr(type_str, ',');
                int id = n + 1; /* migrate legacy rows without changing topics */
                if (suffix) {
                    *suffix++ = 0;
                    if (!*suffix || strlen(suffix) > 9 || strspn(suffix,"0123456789") != strlen(suffix)) return 0;
                    id = atoi(suffix);
                }
                *comma = 0;
                size_t nl = utf8_safe_len(buf, HASS_NAME_MAX_BYTES - 1);
                while (nl > 0 && buf[nl - 1] == ' ') {
                    buf[--nl] = 0;
                }
                if (nl > 0 && nl <= HASS_NAME_MAX_BYTES - 1) {
                    buf[nl] = 0;   /* 强制终止: 名字占满截断宽度时防止 name 无 NUL 越界读 */
                    uint8_t type = parse_type(type_str);
                    if (type != 0xFF) {
                        memcpy(out[n].name, buf, nl + 1);
                        out[n].type = type;
                        out[n].id = id;
                        n++;
                    }
                }
            }
        }
        p = eol ? eol + 1 : NULL;
    }
    return n;
}

static int load_blob(char *text, size_t size)
{
    nvs_handle_t h;
    if (nvs_open(HASS_CFG_NS, NVS_READONLY, &h) != ESP_OK) {
        return 0;
    }
    size_t sz = size;
    esp_err_t err = nvs_get_str(h, HASS_CFG_KEY, text, &sz);
    nvs_close(h);
    return (err == ESP_OK && sz > 0) ? 1 : 0;
}

int hass_cfg_load(hass_device_cfg_t *out, int max)
{
    char text[256] = {0};
    if (load_blob(text, sizeof(text))) {
        int n = parse_lines(text, out, max);
        if (n > 0) {
            return n;
        }
        ESP_LOGW(TAG, "device config invalid, using defaults");
    }
    int n = max < HASS_DEFAULT_NUM ? max : HASS_DEFAULT_NUM;
    for (int i = 0; i < n; i++) {
        out[i] = s_defaults[i];
        out[i].id = i + 1;
    }
    return n;
}

static atomic_uint generation;
unsigned hass_cfg_generation(void) { return generation; }

static portMUX_TYPE state_mux = portMUX_INITIALIZER_UNLOCKED;
static struct {
    int id;
    int64_t received;
    hass_state_t state;
} reports[HASS_MAX_DEVICES];
static unsigned sequence;

/* Never take the NVS lock inside a critical section. */
void hass_state_reset(void)
{
    hass_device_cfg_t list[HASS_MAX_DEVICES];
    int n = hass_cfg_load(list, HASS_MAX_DEVICES);
    portENTER_CRITICAL(&state_mux);
    memset(reports, 0, sizeof(reports));
    for (int i = 0; i < n; i++) reports[i].id = list[i].id;
    portEXIT_CRITICAL(&state_mux);
}

hass_state_t hass_state_get(int id)
{
    hass_state_t result = {-2, -1, -1, 0, 0};
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&state_mux);
    for (int i = 0; i < HASS_MAX_DEVICES; i++) {
        if (reports[i].id == id && reports[i].state.seq && now - reports[i].received < 75000000LL)
            result = reports[i].state;
    }
    portEXIT_CRITICAL(&state_mux);
    return result;
}

bool hass_state_receive(const char *topic, int tlen, const char *data, int len)
{
    static const char prefix[] = "smartknob/state/dev";
    int offset = sizeof(prefix) - 1;
    if (!topic || tlen <= offset || tlen > offset + 9 || memcmp(topic, prefix, offset) ||
        !data || len < 5 || len > 15 || memchr(data, 0, len)) return false;
    int id = 0;
    for (int i = offset; i < tlen; i++) {
        if (topic[i] < '0' || topic[i] > '9') return false;
        id = id * 10 + topic[i] - '0';
    }
    char buf[16];
    memcpy(buf, data, len);
    buf[len] = 0;
    /* power|temperature|fan[|probe]. A heartbeat must not erase a pending
     * probe reply before the next HTTP poll. */
    int values[3];
    char *p = buf;
    unsigned probe = 0;
    for (int i = 0; i < 3; i++) {
        if (strcspn(p, "|") > 2 || (*p != '-' && (*p < '0' || *p > '9'))) return false;
        char *end;
        values[i] = (int)strtol(p, &end, 10);
        if (p == end || (*end != '|' && (i != 2 || *end != 0))) return false;
        if (i == 2 && *end == '|') {
            const char *token = end + 1;
            if (!*token || strlen(token) > 6 || strspn(token,"0123456789") != strlen(token)) return false;
            probe = atoi(token);
        }
        p = end + 1;
    }
    int power = values[0], temp = values[1], fan = values[2];
    if (!id || power < -1 || power > 1 || (temp != -1 && (temp < 16 || temp > 30)) ||
        fan < -1 || fan > 3) return false;
    bool found = false;
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&state_mux);
    for (int i = 0; i < HASS_MAX_DEVICES; i++) {
        if (reports[i].id != id) continue;
        if (++sequence == 0) sequence++;
        reports[i].state = (hass_state_t){power,temp,fan,sequence,probe ? probe : reports[i].state.probe};
        reports[i].received = now;
        found = true;
        break;
    }
    portEXIT_CRITICAL(&state_mux);
    return found;
}

static bool contains_id(const hass_device_cfg_t *list, int n, int id, int type)
{
    for (int i=0; i<n; i++)
        if (list[i].id == id && (type < 0 || list[i].type == type)) return true;
    return false;
}

bool hass_cfg_save(const char *lines)
{
    if (!lines || !*lines || strlen(lines) > 255) return false;
    hass_device_cfg_t old[HASS_MAX_DEVICES], tmp[HASS_MAX_DEVICES];
    int count = hass_cfg_load(old, HASS_MAX_DEVICES);
    int n = 0;
    char norm[256];
    size_t off = 0;
    while (*lines) {
        size_t len = strcspn(lines, "\n");
        char row[48];
        if (!len || len >= sizeof(row) || n >= HASS_MAX_DEVICES) return false;
        memcpy(row, lines, len);
        row[len] = 0;
        lines += len;
        if (*lines) lines++;
        char *comma = find_comma(row);
        if (!comma || comma == row || comma - row >= HASS_NAME_MAX_BYTES ||
            !parse_lines(row, &tmp[n], 1)) return false;
        /* Older clients have no id. Preserve only exact name/type matches. */
        if (!strchr(comma+1, ',')) {
            tmp[n].id = 0;
            for (int j=0; j<count; j++)
                if (!strcmp(old[j].name,tmp[n].name) && old[j].type == tmp[n].type) tmp[n].id = old[j].id;
        }
        for (int j=0; j<n; j++) if (!strcmp(tmp[n].name,tmp[j].name)) return false;
        if (tmp[n].id) {
            if (!contains_id(old,count,tmp[n].id,tmp[n].type) || contains_id(tmp,n,tmp[n].id,-1)) return false;
        } else {
            do {
                tmp[n].id = 100000000 + esp_random() % 900000000;
            } while (contains_id(old,count,tmp[n].id,-1) || contains_id(tmp,n,tmp[n].id,-1));
        }
        int nw = snprintf(norm + off, sizeof(norm) - off, "%s,%s,%d\n",tmp[n].name,
                          tmp[n].type == HASS_TYPE_AC ? "空调" : "灯",tmp[n].id);
        if (nw < 0 || (size_t)nw >= sizeof(norm)-off) return false;
        off += nw;
        n++;
    }
    nvs_handle_t h;
    if (!n || nvs_open(HASS_CFG_NS,NVS_READWRITE,&h) != ESP_OK) return false;
    bool ok = nvs_set_str(h,HASS_CFG_KEY,norm) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (ok) {
        hass_state_reset();
        generation++;
    }
    return ok;
}
