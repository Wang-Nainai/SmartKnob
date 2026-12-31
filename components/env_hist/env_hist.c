#include <stdlib.h>
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "env_hist.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

typedef struct {
    /* 2h @ 60s */
    uint16_t co2[ENV_HIST_N];
    int16_t  temp_x10[ENV_HIST_N];
    int16_t  rh_x10[ENV_HIST_N];
    uint32_t uptime_s[ENV_HIST_N];
    int      head;
    int      count;
    uint32_t seq;
    int64_t  last_us;
    /* 24h @ 60s */
    uint16_t day_co2[ENV_DAY_N];
    int16_t  day_temp_x10[ENV_DAY_N];
    int16_t  day_rh_x10[ENV_DAY_N];
    uint32_t day_uptime_s[ENV_DAY_N];
    int      day_head;
    int      day_count;
    uint32_t day_seq;
    int64_t  last_day_us;
} env_hist_t;

static env_hist_t *s_hist;

static SemaphoreHandle_t s_mutex;

/* 在启动采样、UI 和 Web 之前完成分配，锁内只读写内存。 */
bool env_hist_init(void)
{
    if (!s_hist) {
        s_hist = heap_caps_calloc(1, sizeof(env_hist_t), MALLOC_CAP_SPIRAM);
        if (!s_hist) {
            s_hist = calloc(1, sizeof(env_hist_t));   /* 无 PSRAM 兜底 */
        }
        if (!s_hist) {
            return false;
        }
        s_hist->last_us = -((int64_t)ENV_HIST_MS * 1000);     /* 首样本立即入队 */
        s_hist->last_day_us = -((int64_t)ENV_DAY_MS * 1000);
    }

    if (!s_mutex) s_mutex = xSemaphoreCreateMutex();
    return s_mutex != NULL;
}

void env_hist_push_if_due(uint16_t co2_ppm, float temp_c, float rh_pct)
{
    if (!s_mutex) return;
    int16_t t10 = (int16_t)(temp_c * 10.0f);
    int16_t r10 = (int16_t)(rh_pct * 10.0f);
    int64_t now = esp_timer_get_time();

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (now - s_hist->last_us >= (int64_t)ENV_HIST_MS * 1000) {
        s_hist->last_us = now;
        s_hist->co2[s_hist->head] = co2_ppm;
        s_hist->temp_x10[s_hist->head] = t10;
        s_hist->rh_x10[s_hist->head] = r10;
        s_hist->uptime_s[s_hist->head] = now / 1000000LL;
        s_hist->head = (s_hist->head + 1) % ENV_HIST_N;
        if (s_hist->count < ENV_HIST_N) {
            s_hist->count++;
        }
        s_hist->seq++;
    }

    if (now - s_hist->last_day_us >= (int64_t)ENV_DAY_MS * 1000) {
        s_hist->last_day_us = now;
        s_hist->day_co2[s_hist->day_head] = co2_ppm;
        s_hist->day_temp_x10[s_hist->day_head] = t10;
        s_hist->day_rh_x10[s_hist->day_head] = r10;
        s_hist->day_uptime_s[s_hist->day_head] = now / 1000000LL;
        s_hist->day_head = (s_hist->day_head + 1) % ENV_DAY_N;
        if (s_hist->day_count < ENV_DAY_N) {
            s_hist->day_count++;
        }
        s_hist->day_seq++;
    }
    xSemaphoreGive(s_mutex);
}

uint32_t env_hist_sequence(void)
{
    if (!s_mutex) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint32_t seq = s_hist->seq;
    xSemaphoreGive(s_mutex);
    return seq;
}

/* 一次快照包含同一时间窗口的三列。网络和绘图必须在释放锁后进行。 */
int env_hist_snapshot(env_sample_t *out, bool day, uint32_t *seq)
{
    if (!s_mutex || !out) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int count = day ? s_hist->day_count : s_hist->count;
    int head = day ? s_hist->day_head : s_hist->head;
    int size = day ? ENV_DAY_N : ENV_HIST_N;
    if (seq) *seq = day ? s_hist->day_seq : s_hist->seq;
    for (int i = 0; i < count; i++) {
        int idx = (head - count + size + i) % size;
        out[i].uptime_s = day ? s_hist->day_uptime_s[idx] : s_hist->uptime_s[idx];
        out[i].co2 = day ? s_hist->day_co2[idx] : s_hist->co2[idx];
        out[i].temp_x10 = day ? s_hist->day_temp_x10[idx] : s_hist->temp_x10[idx];
        out[i].rh_x10 = day ? s_hist->day_rh_x10[idx] : s_hist->rh_x10[idx];
    }
    xSemaphoreGive(s_mutex);
    return count;
}
