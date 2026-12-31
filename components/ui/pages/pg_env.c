#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "page_mgr.h"
#include "motor.h"
#include "smartknob_ui.h"
#include "env_hist.h"
#include "esp_timer.h"

LV_FONT_DECLARE(lv_font_montserrat_8);
LV_FONT_DECLARE(lv_font_montserrat_10);
LV_FONT_DECLARE(lv_font_montserrat_12);
LV_FONT_DECLARE(lv_font_montserrat_14);
LV_FONT_DECLARE(lv_font_montserrat_16);
LV_FONT_DECLARE(lv_font_montserrat_26);
LV_FONT_DECLARE(lv_font_montserrat_48);
LV_FONT_DECLARE(lv_font_msyh_16);

typedef struct {
    uint16_t co2;
    float temp;
    float rh;
    uint8_t has_data;
    lv_obj_t *badge;        /* 等级徽章(圆角胶囊) */
    lv_obj_t *label_badge;
    lv_obj_t *label_value;  /* CO2 大数字 */
    lv_obj_t *bar;          /* CO2 彩色条 */
    lv_obj_t *label_t;      /* 温度值 */
    lv_obj_t *label_h;      /* 湿度值 */
    lv_obj_t *chart;        /* 趋势图(单击/旋钮切换度量) */
    lv_obj_t *empty;
    int32_t lo, hi;
    uint32_t chart_now;
    lv_obj_t *cap;          /* 图内角标 */
    lv_obj_t *ax_hi;        /* 左侧刻度: 上/中/下 */
    lv_obj_t *ax_mid;
    lv_obj_t *ax_lo;
    uint8_t metric;         /* 0=CO2 1=温度(x10) 2=湿度(x10) */
    env_sample_t samples[ENV_HIST_N];
    int count;
    uint32_t last_seq;      /* 上次已同步的采样序号 */
    lv_timer_t *timer;
} env_data_t;

/* 保留七档文字，颜色只分正常、提示和警告。 */
static uint32_t env_level_color(uint16_t co2)
{
    if (co2 < 1000) return XK_COLOR_OK;
    if (co2 < 2500) return XK_COLOR_AMBER;
    return XK_COLOR_ALERT;
}

static const char *env_level_name(uint16_t co2)
{
    if (co2 < 450)  return "\xE6\xB8\x85\xE6\x96\xB0";   /* 清新 */
    if (co2 < 800)  return "\xE4\xBC\x98\xE7\xA7\x80";   /* 优秀 */
    if (co2 < 1000) return "\xE8\x89\xAF\xE5\xA5\xBD";   /* 良好 */
    if (co2 < 1500) return "\xE8\xBE\x83\xE5\xB7\xAE";   /* 较差 */
    if (co2 < 2500) return "\xE4\xB8\xA5\xE9\x87\x8D";   /* 严重 */
    if (co2 < 5000) return "\xE5\x8D\xB1\xE9\x99\xA9";   /* 危险 */
    return "\xE6\x9E\x81\xE6\xAF\x92";                   /* 极毒 */
}

/* 圆角卡片: 名称 + 数值 (加宽铺满两侧, 数值字号收敛一档) */
static void env_card(lv_obj_t *parent, int x, const char *name,
                     lv_obj_t **value_out)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 104, 62);
    lv_obj_set_pos(card, x, 127);
    lv_obj_set_style_bg_color(card, lv_color_hex(XK_COLOR_PANEL), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(XK_COLOR_BORDER), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *nm = lv_label_create(card);
    lv_obj_set_style_text_color(nm, lv_color_hex(XK_COLOR_GRAY), 0);
    lv_obj_set_style_text_font(nm, &lv_font_msyh_16, 0);
    lv_label_set_text(nm, name);
    lv_obj_align(nm, LV_ALIGN_TOP_MID, 0, 4);

    lv_obj_t *val = lv_label_create(card);
    lv_obj_set_style_text_color(val, lv_color_hex(XK_COLOR_TEXT), 0);
    lv_obj_set_style_text_font(val, &lv_font_montserrat_26, 0);
    lv_label_set_text(val, "--");
    /* 固定宽度+居中: 数值滚动过渡时新旧文本完全重合, 位数变化不位移 */
    lv_obj_set_width(val, 96);
    lv_obj_set_style_text_align(val, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(val, LV_ALIGN_BOTTOM_MID, 0, -3);

    *value_out = val;
}

/* ---- 趋势图度量: 单击循环 CO2 -> 温度 -> 湿度 ---- */
#define METRIC_CO2   0
#define METRIC_TEMP  1
#define METRIC_RH    2

static const char *metric_caption[3] = {"CO2 趋势", "温度趋势", "湿度趋势"};

static int32_t env_metric_value(const env_data_t *d, int i)
{
    switch (d->metric) {
    case METRIC_TEMP:
        return d->samples[i].temp_x10;
    case METRIC_RH:
        return d->samples[i].rh_x10;
    default:
        return d->samples[i].co2;
    }
}

static void env_metric_clamp(uint8_t metric, int32_t *v)
{
    if (metric == METRIC_CO2) {
        if (*v < 400) *v = 400;
        if (*v > 5000) *v = 5000;
    } else if (metric == METRIC_TEMP) {
        if (*v < -200) *v = -200;   /* -20.0 C */
        if (*v > 600) *v = 600;     /* 60.0 C */
    } else {
        if (*v < 0) *v = 0;
        if (*v > 1000) *v = 1000;   /* 100 % */
    }
}

/* 自适应量程: 按当前缓冲 min/max 自动扩缩并留边距
 * (湿度是百分比, 天然 0-100 固定; CO2 下限 400; 温度可负)
 * 这样数据飘出旧量程也不会贴顶削平 */
static void env_metric_autorange(const env_data_t *d, int32_t *lo, int32_t *hi)
{
    uint8_t metric = d->metric;
    int cnt = d->count;
    int32_t mn = INT32_MAX, mx = INT32_MIN;
    for (int i = 0; i < cnt; i++) {
        int32_t v = env_metric_value(d, i);
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }
    if (cnt == 0) {
        mn = 0;
        mx = 0;
    }
    if (metric == METRIC_CO2) {
        *lo = (mn < 400) ? 400 : mn - 50;
        *hi = mx + 100;
        if (*hi - *lo < 400) {
            *hi = *lo + 400;
        }
        if (*hi > 5000) {
            *hi = 5000;
        }
    } else if (metric == METRIC_TEMP) {
        *lo = mn - 20;
        *hi = mx + 20;
        if (*hi - *lo < 60) {
            int32_t mid = (*hi + *lo) / 2;
            *lo = mid - 30;
            *hi = mid + 30;
        }
    } else {
        *lo = 0;
        *hi = 1000;
    }
    env_metric_clamp(metric, lo);
    env_metric_clamp(metric, hi);
    /* 全部样本超出显示范围时两个端点会同时被钳到边界。 */
    if (*lo >= *hi) {
        if (metric == METRIC_CO2) {
            *lo = 4600;
            *hi = 5000;
        } else if (*hi <= -200) {
            *hi = -140;
        } else {
            *lo = 540;
        }
    }
}

/* 左侧刻度文字: 按度量格式化 (CO2 整数 / 湿度取整 % / 温度一位小数) */
static void env_axis_label(lv_obj_t *label, uint8_t metric, int32_t v)
{
    char buf[14];
    if (metric == METRIC_CO2) {
        snprintf(buf, sizeof(buf), "%ld", (long)v);
    } else if (metric == METRIC_RH) {
        snprintf(buf, sizeof(buf), "%ld", (long)((v + 5) / 10));
    } else {
        int32_t a = (v < 0) ? -v : v;
        snprintf(buf, sizeof(buf), "%s%ld.%ld", (v < 0) ? "-" : "",
                 (long)(a / 10), (long)(a % 10));
    }
    lv_label_set_text(label, buf);
}

static void env_metric_set_range(env_data_t *d, int32_t lo, int32_t hi)
{
    d->lo = lo;
    d->hi = hi;
    env_axis_label(d->ax_hi, d->metric, hi);
    env_axis_label(d->ax_mid, d->metric, (lo + hi) / 2);
    env_axis_label(d->ax_lo, d->metric, lo);
}

/* 只保留最近两小时内的样本。设备断采时仍推进时间轴。 */
#define WINDOW_S (ENV_HIST_N * (ENV_HIST_MS / 1000U))
static void env_metric_apply(env_data_t *d)
{
    d->count = env_hist_snapshot(d->samples, false, &d->last_seq);
    d->chart_now = (uint32_t)(esp_timer_get_time()/1000000ULL);
    int start = 0;
    while (start < d->count && d->chart_now - d->samples[start].uptime_s > WINDOW_S) ++start;
    d->count -= start;
    if (start) memmove(d->samples, d->samples+start, d->count * sizeof(*d->samples));
    int32_t lo, hi;
    env_metric_autorange(d, &lo, &hi);
    env_metric_set_range(d, lo, hi);
    lv_label_set_text(d->cap, metric_caption[d->metric]);
    lv_obj_update_flag(d->empty, LV_OBJ_FLAG_HIDDEN, d->count > 1);
    lv_obj_align(d->empty, LV_ALIGN_CENTER, -16, d->count ? -15 : 0);
    lv_label_set_text(d->empty, d->count ? "已有 1 条记录" : "等待采样");
    lv_obj_update_flag(d->ax_hi, LV_OBJ_FLAG_HIDDEN, !d->count);
    lv_obj_update_flag(d->ax_mid, LV_OBJ_FLAG_HIDDEN, !d->count);
    lv_obj_update_flag(d->ax_lo, LV_OBJ_FLAG_HIDDEN, !d->count);
    lv_obj_invalidate(d->chart);
}

/* LVGL 9.2 的散点折线不绘制孤立点。直接按采样秒数画线，跳过长间隔。 */
static void env_plot(lv_event_t *e)
{
    env_data_t *d = lv_event_get_user_data(e);
    if (!d->count) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t area;
    lv_obj_get_content_coords(d->chart, &area);
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_hex(XK_COLOR_BORDER);
    line.width = 1;
    for (int i=0; i<3; ++i) {
        int y = area.y1 + (area.y2-area.y1)*i/2;
        line.p1 = (lv_point_precise_t){area.x1, y};
        line.p2 = (lv_point_precise_t){area.x2, y};
        lv_draw_line(layer, &line);
    }
    line.color = lv_color_hex(XK_COLOR_HOME);
    line.width = 2;
    line.round_start = line.round_end = 1;
    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.bg_color = line.color;
    dot.radius = LV_RADIUS_CIRCLE;
    bool linked = false;
    for (int i=0; i<d->count; ++i) {
        uint32_t age = d->chart_now - d->samples[i].uptime_s;
        int32_t val = env_metric_value(d, i);
        if (val < d->lo) val = d->lo;
        if (val > d->hi) val = d->hi;
        int x = area.x2 - (int)((age * (area.x2-area.x1) + WINDOW_S/2) / WINDOW_S);
        int y = area.y2 - (val-d->lo)*(area.y2-area.y1)/(d->hi-d->lo);
        line.p2 = (lv_point_precise_t){x,y};
        if (linked) lv_draw_line(layer,&line);
        line.p1 = line.p2;
        linked = i+1 < d->count && d->samples[i+1].uptime_s - d->samples[i].uptime_s <= 90;
        if (!linked) {
            lv_area_t point = {x-3,y-3,x+3,y+3};
            lv_draw_rect(layer, &dot, &point);
        }
    }
}

static void env_chart_click_cb(lv_event_t *e)
{
    env_data_t *d = lv_event_get_user_data(e);
    d->metric = (d->metric + 1) % 3;
    env_metric_apply(d);
    pm_shake();
}

static void env_timer_cb(lv_timer_t *t)
{
    env_data_t *d = lv_timer_get_user_data(t);
    ui_env_get(&d->co2, &d->temp, &d->rh, &d->has_data);
    char buf[48];

    if (d->has_data) {
        uint32_t col = env_level_color(d->co2);

        lv_obj_set_style_bg_color(d->badge, lv_color_hex(col), 0);
        lv_label_set_text(d->label_badge, env_level_name(d->co2));

        snprintf(buf, sizeof(buf), "%u", d->co2);
        ui_label_roll(d->label_value, buf);
        lv_obj_set_style_text_color(d->label_value, lv_color_hex(col == XK_COLOR_ALERT ? col : XK_COLOR_TEXT), 0);

        lv_bar_set_value(d->bar, d->co2 > 5000 ? 5000 : d->co2, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(d->bar, lv_color_hex(col), LV_PART_INDICATOR);

        snprintf(buf, sizeof(buf), "%.1f", d->temp);
        ui_label_roll(d->label_t, buf);
        snprintf(buf, sizeof(buf), "%.0f", d->rh);
        ui_label_roll(d->label_h, buf);
    } else {
        lv_obj_set_style_bg_color(d->badge, lv_color_hex(XK_COLOR_FAINT), 0);
        lv_label_set_text(d->label_badge, "\xE7\xAD\x89\xE5\xBE\x85\xE6\x95\xB0\xE6\x8D\xAE");
        lv_label_set_text(d->label_value, "--");
        lv_obj_set_style_text_color(d->label_value, lv_color_hex(XK_COLOR_GRAY), 0);
        lv_bar_set_value(d->bar, 0, LV_ANIM_OFF);
        lv_label_set_text(d->label_t, "--");
        lv_label_set_text(d->label_h, "--");
    }

    /* 快照可能包含窗口外的旧记录，不能用它覆盖正在绘制的数组。 */
    uint32_t now = (uint32_t)(esp_timer_get_time()/1000000ULL);
    if (now - d->chart_now >= 60 || env_hist_sequence() != d->last_seq) env_metric_apply(d);
}

static void pg_env_create(page_t *p)
{
    env_data_t *d = p->data;
    p->title = "\xE7\x8E\xAF\xE5\xA2\x83";

    /* ---- CO2 等级徽章(圆角胶囊) ---- */
    d->badge = lv_obj_create(p->root);
    lv_obj_remove_style_all(d->badge);
    lv_obj_set_size(d->badge, 72, 24);
    lv_obj_set_pos(d->badge, 156, 32);
    lv_obj_set_style_bg_color(d->badge, lv_color_hex(XK_COLOR_FAINT), 0);
    lv_obj_set_style_bg_opa(d->badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(d->badge, 12, 0);
    lv_obj_clear_flag(d->badge, LV_OBJ_FLAG_SCROLLABLE);

    d->label_badge = lv_label_create(d->badge);
    lv_obj_set_style_text_color(d->label_badge, lv_color_hex(XK_COLOR_BG), 0);
    lv_obj_set_style_text_font(d->label_badge, &lv_font_msyh_16, 0);
    lv_label_set_text(d->label_badge, "\xE7\xAD\x89\xE5\xBE\x85\xE6\x95\xB0\xE6\x8D\xAE");
    lv_obj_center(d->label_badge);

    /* ---- CO2 大数字 (固定宽度居中: 位数变化不位移, 滚动过渡重合) ---- */
    d->label_value = lv_label_create(p->root);
    lv_obj_set_style_text_color(d->label_value, lv_color_hex(XK_COLOR_GRAY), 0);
    lv_obj_set_style_text_font(d->label_value, &lv_font_montserrat_48, 0);
    lv_label_set_text(d->label_value, "--");
    lv_obj_set_width(d->label_value, 216);
    lv_obj_set_style_text_align(d->label_value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(d->label_value, LV_ALIGN_TOP_MID, 0, 55);

    lv_obj_t *unit = lv_label_create(p->root);
    lv_obj_set_style_text_color(unit, lv_color_hex(XK_COLOR_GRAY), 0);
    lv_obj_set_style_text_font(unit, &lv_font_montserrat_14, 0);
    lv_label_set_text(unit, "CO2 / ppm");
    lv_obj_align(unit, LV_ALIGN_TOP_LEFT, 13, 36);

    /* ---- CO2 彩色条(0-5000ppm) ---- */
    d->bar = lv_bar_create(p->root);
    lv_obj_set_size(d->bar, 216, 6);
    lv_obj_set_pos(d->bar, 12, 112);
    lv_bar_set_range(d->bar, 0, 5000);
    lv_bar_set_value(d->bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_radius(d->bar, 4, 0);
    lv_obj_set_style_bg_color(d->bar, lv_color_hex(XK_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(d->bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(d->bar, lv_color_hex(XK_COLOR_FAINT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(d->bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(d->bar, 4, LV_PART_INDICATOR);

    /* ---- 温度 / 湿度 卡片 (加宽: 12px 边距 + 8px 间隙铺满) ---- */
    env_card(p->root, 12, "温度 °C", &d->label_t);
    env_card(p->root, 124, "湿度 %", &d->label_h);

    /* ---- CO2 趋势图 (2h @ 60s, 数据来自 env_hist) ---- */
    d->chart = ui_block(p->root, 12, 196, 216, 117, 8, XK_COLOR_PANEL);
    lv_obj_add_event_cb(d->chart, env_plot, LV_EVENT_DRAW_MAIN, d);
    lv_obj_set_style_border_color(d->chart, lv_color_hex(XK_COLOR_BORDER), 0);
    lv_obj_set_style_border_width(d->chart, 1, 0);
    lv_obj_set_style_radius(d->chart, 8, 0);
    lv_obj_set_style_pad_all(d->chart, 2, 0);
    lv_obj_set_style_pad_left(d->chart, 42, 0);   /* 左侧留刻度栏 */
    lv_obj_set_style_pad_top(d->chart, 34, 0);
    lv_obj_set_style_pad_bottom(d->chart, 9, 0);
    lv_obj_set_style_pad_right(d->chart, 10, 0);
    lv_obj_remove_flag(d->chart, LV_OBJ_FLAG_SCROLLABLE);
    d->empty = ui_text(d->chart, &lv_font_msyh_16, XK_COLOR_GRAY, "", LV_ALIGN_CENTER, -12, -15);
    lv_obj_set_style_bg_color(d->empty, lv_color_hex(XK_COLOR_PANEL), 0);
    lv_obj_set_style_bg_opa(d->empty, LV_OPA_COVER, 0);

    lv_obj_t *cap = lv_label_create(d->chart);
    lv_obj_set_style_text_color(cap, lv_color_hex(XK_COLOR_TEXT), 0);
    lv_obj_set_style_text_font(cap, &lv_font_msyh_16, 0);
    lv_label_set_text(cap, metric_caption[METRIC_CO2]);
    lv_obj_align(cap, LV_ALIGN_TOP_LEFT, -31, -29);
    ui_text(d->chart, &lv_font_msyh_16, XK_COLOR_GRAY, "2h · 旋转切换", LV_ALIGN_TOP_RIGHT, 0, -29);
    d->cap = cap;

    /* 左侧 Y 轴刻度 (上/中/下, 随自适应量程刷新)
     * 注意: align 原点在内容区(pad_left 之内), 负偏移拉回最左刻度栏 */
    static const lv_align_t ax_align[3] = {LV_ALIGN_TOP_LEFT, LV_ALIGN_LEFT_MID, LV_ALIGN_BOTTOM_LEFT};
    lv_obj_t **ax_out[3] = {&d->ax_hi, &d->ax_mid, &d->ax_lo};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *lb = lv_label_create(d->chart);
        lv_obj_set_style_text_color(lb, lv_color_hex(XK_COLOR_FAINT), 0);
        lv_obj_set_style_text_font(lb, &lv_font_montserrat_10, 0);
        lv_label_set_text(lb, "--");
        lv_obj_align(lb, ax_align[i], -40, 0);
        lv_obj_set_width(lb, 38);
        lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
        *ax_out[i] = lb;
    }

    /* 单击循环切换 CO2/温度/湿度 曲线 */
    lv_obj_add_flag(d->chart, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(d->chart, env_chart_click_cb, LV_EVENT_CLICKED, d);

    lv_obj_remove_flag(p->root, LV_OBJ_FLAG_SCROLLABLE);

    d->metric = METRIC_CO2;
    env_metric_apply(d);

    d->timer = lv_timer_create(env_timer_cb, 1000, d);
    if (d->timer) lv_timer_ready(d->timer);
    /* 有档位手感: 一格 = 切换一次趋势图度量 */
    motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
}

static void pg_env_destroy(page_t *p)
{
    env_data_t *d = p->data;
    if (d) {
        if (d->timer) lv_timer_del(d->timer);
        free(d);
    }
    p->data = NULL;
}

static void pg_env_on_rotate(page_t *p, int32_t steps)
{
    env_data_t *d = p->data;
    if (steps == 0) {
        return;
    }
    /* 度量切换: 每个旋转事件只切一格 (取 steps 符号, 不按幅度累计)。
     * 快速旋转时 5ms 轮询的事件会携带多档 steps, 直接累加会一次跳过
     * 2~3 个度量 —— 视觉上就是"连续转动不止"。
     * 同时不调 pm_shake(): 棘轮力反馈本身已是旋转触觉反馈, 额外的
     * ±力矩脉冲在 UNBOUNDED_DETENTS 模式下会实际推动电机转过脉冲
     * 幅度, 棘轮跟着步进产生更多事件, 形成"电机自转"的正反馈 */
    d->metric = (uint8_t)(((d->metric + (steps > 0 ? 1 : -1)) % 3 + 3) % 3);
    env_metric_apply(d);
}

static void pg_env_on_back(page_t *p)
{
    pm_pop();
}

static void pg_env_on_resume(page_t *p)
{
    motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
}

const page_ops_t pg_env_ops = {
    .data_size = sizeof(env_data_t),
    .create = pg_env_create,
    .destroy = pg_env_destroy,
    .on_rotate = pg_env_on_rotate,
    .on_back = pg_env_on_back,
    .on_resume = pg_env_on_resume,
};
