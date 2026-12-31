#pragma once

#include <stdint.h>
#include <stdbool.h>

/* 两组环形缓冲(均存 PSRAM, 重启清零, 不磨损 flash):
 *  - 高分辨率: 120 点 x 60s = 2h, 供设备端环境页趋势图
 *  - 粗粒度:   1440 点 x 1min = 24h, 供 web 管理台记录/展示 */
#define ENV_HIST_N       120
#define ENV_HIST_MS      (60 * 1000)
#define ENV_DAY_N        1440
#define ENV_DAY_MS       (60 * 1000)

/* 距上次采样满间隔才入队(首个样本立即入队) */
void env_hist_push_if_due(uint16_t co2_ppm, float temp_c, float rh_pct);

typedef struct {
    uint16_t co2;
    int16_t temp_x10;
    int16_t rh_x10;
    uint32_t uptime_s; /* seconds since boot at capture */
} env_sample_t;

bool env_hist_init(void);
uint32_t env_hist_sequence(void);
/* day=true 时 out 容量须为 ENV_DAY_N，否则为 ENV_HIST_N。按从旧到新返回样本。 */
int env_hist_snapshot(env_sample_t *out, bool day, uint32_t *seq);
