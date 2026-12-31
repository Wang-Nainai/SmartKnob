#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "page_mgr.h"
#include "panel_icons.h"
#include "motor.h"
#include "display.h"
#include "blehid.h"

LV_FONT_DECLARE(lv_font_montserrat_26);
LV_FONT_DECLARE(lv_font_montserrat_48);
LV_FONT_DECLARE(lv_font_msyh_16);

#include "smartknob_ui.h"

/* ============================================================
 * X-Knob 风格设置页 (无限循环, 与主菜单同架构)
 * - 4 项 x 3 副本环形列表: 亮度->熄屏时长->蓝牙->校准->亮度...
 *   触摸可滑, 焦点跟随, 旋转居中
 * - 编辑: 线性量程, 旋转调节, 点击保存
 * ============================================================ */

#define SET_N         4
#define COPY_N        3
#define ROWS_N        (SET_N * COPY_N)
#define ITEM_H        UI_ROW_H
#define SWIPE_PX      20

#define SET_BRIGHTNESS 0
#define SET_TIMEOUT    1
#define SET_BLE        2
#define SET_CAL        3

typedef struct {
    int focus;
    int cur_row;
    bool anim_lock;
    int edit_item;          /* -1 = 列表, 否则 SET_x */
    int32_t edit_original;  /* 进入编辑前的值，返回时撤销预览 */
    int32_t brightness;
    int pending_item;       /* 高风险操作仅在本页同一项连续点两次才确认 */
    uint32_t pending_since;
    bool ble_feedback;
    uint32_t ble_feedback_since;
    int32_t timeout_min;
    lv_obj_t *list;
    lv_obj_t *rows[ROWS_N];
    lv_obj_t *val_labels[ROWS_N];
    lv_obj_t *edit_scr;
    lv_obj_t *bar, *low, *high, *edit_icon;
    lv_obj_t *label_value;
    lv_obj_t *edit_name;
    lv_obj_t *label_unit;
    lv_timer_t *timer;
} setting_data_t;

static const char *set_names[SET_N] = {
    "\xE4\xBA\xAE\xE5\xBA\xA6",                         /* 亮度 */
    "\xE7\x86\x84\xE5\xB1\x8F\xE6\x97\xB6\xE9\x95\xBF", /* 熄屏时长 */
    "\xE8\x93\x9D\xE7\x89\x99",                         /* 蓝牙 */
    "\xE9\x87\x8D\xE6\x96\xB0\xE6\xA0\xA1\xE5\x87\x86", /* 重新校准 */
};
static const char *set_icons[SET_N] = {
    SK_SUN,   /* 亮度 */
    SK_MOON,       /* 熄屏时长 */
    SK_BLE,  /* 蓝牙 */
    SK_RESET,    /* 重新校准 */
};
static const char *set_descs[SET_N] = {
    "调节屏幕背光", "自动熄屏", "清除已配对设备", "重启并校准电机",
};

static void setting_focus_visual(setting_data_t *d, int idx)
{
    if (idx < 0 || idx >= SET_N) {
        return;
    }
    if (d->pending_item >= 0 && d->pending_item != idx) {
        int old = d->pending_item;
        for (int c=0; c<COPY_N; ++c)
            lv_label_set_text(d->val_labels[c * SET_N + old], set_descs[old]);
        d->pending_item = -1;
    }
    d->focus = idx;
    for (int k = 0; k < SET_N; k++) {
        bool f = (k == idx);
        for (int c = 0; c < COPY_N; c++) {
            int r = c * SET_N + k;
            ui_row_focus(d->rows[r], f);
        }
    }
}

static void setting_set_focus(setting_data_t *d, int idx, int dir)
{
    if (idx < 0 || idx >= SET_N) {
        return;
    }
    setting_focus_visual(d, idx);
    int nr = d->cur_row + dir;
    if (dir == 0 || nr < 0 || nr >= ROWS_N || (nr % SET_N) != idx) {
        nr = SET_N + idx;
    }
    d->cur_row = nr;
    lv_obj_t *root = lv_obj_get_parent(d->rows[nr]);
    lv_obj_update_layout(root);
    int32_t vh = lv_obj_get_height(root);
    if (vh < ITEM_H) {
        vh = 3 * ITEM_H;
    }
    int32_t target = (int32_t)nr * ITEM_H - (vh - ITEM_H) / 2;
    d->anim_lock = (lv_obj_get_scroll_y(root) != target);
    lv_obj_scroll_to_y(root, target, LV_ANIM_ON);
}

/* 触摸滑动: 焦点跟随视觉居中的行 */
static void setting_scroll_follow_cb(lv_event_t *e)
{
    setting_data_t *d = lv_event_get_user_data(e);
    if (d->anim_lock || d->edit_item >= 0) {
        return;
    }
    lv_obj_t *root = lv_event_get_target(e);
    int32_t vh = lv_obj_get_height(root);
    if (vh < ITEM_H) {
        return;
    }
    int32_t y = lv_obj_get_scroll_y(root);
    int32_t nr = (y + (vh - ITEM_H) / 2 + ITEM_H / 2) / ITEM_H;
    if (nr < 0) {
        nr = 0;
    }
    if (nr >= ROWS_N) {
        nr = ROWS_N - 1;
    }
    int idx = nr % SET_N;
    if (idx != d->focus) {
        setting_focus_visual(d, idx);
    }
}

/* 滚动停止后归位中间副本 (像素相同, 跳变无感) */
static void setting_scroll_wrap_cb(lv_event_t *e)
{
    setting_data_t *d = lv_event_get_user_data(e);
    d->anim_lock = false;
    lv_obj_t *root = lv_event_get_target(e);
    int32_t vh = lv_obj_get_height(root);
    if (vh < ITEM_H) {
        vh = 3 * ITEM_H;
    }
    int32_t base = (int32_t)SET_N * ITEM_H - (vh - ITEM_H) / 2;
    int32_t y = lv_obj_get_scroll_y(root);
    int32_t ny = y;
    if (ny >= base + SET_N * ITEM_H) {
        ny -= SET_N * ITEM_H;
    } else if (ny < base) {
        ny += SET_N * ITEM_H;
    }
    d->cur_row = SET_N + d->focus;
    if (ny != y) {
        lv_obj_scroll_to_y(root, ny, LV_ANIM_OFF);
    }
}

/* 值文本更新到三份副本 */
static void setting_set_val(setting_data_t *d, int item, const char *text)
{
    if (!text[0]) text = set_descs[item];
    for (int c = 0; c < COPY_N; c++) {
        lv_label_set_text(d->val_labels[c * SET_N + item], text);
    }
}

static void setting_refresh_vals(setting_data_t *d)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%ld %%", (long)d->brightness);
    setting_set_val(d, SET_BRIGHTNESS, buf);
    if (d->timeout_min == 0) {
        setting_set_val(d, SET_TIMEOUT, "\xE5\xB8\xB8\xE4\xBA\xAE");   /* 常亮 */
    } else {
        snprintf(buf, sizeof(buf), "%ld \xE5\x88\x86\xE9\x92\x9F", (long)d->timeout_min);
        setting_set_val(d, SET_TIMEOUT, buf);
    }
}

static void setting_sync_display(setting_data_t *d)
{
    int light = display_get_brightness();
    int minutes = display_get_screen_timeout() / 60;
    if (light == d->brightness && minutes == d->timeout_min) return;
    d->brightness = light;
    d->timeout_min = minutes;
    setting_refresh_vals(d);
}

/* 编辑视图刷新数值、单位和量程 */
static void setting_edit_visual(setting_data_t *d)
{
    int32_t val;
    int vmin, vmax;
    char buf[24];
    if (d->edit_item == SET_BRIGHTNESS) {
        val = d->brightness;
        vmin = 10;
        vmax = 100;
        lv_obj_set_style_text_font(d->label_value, &lv_font_montserrat_48, 0);
        snprintf(buf, sizeof(buf), "%ld", (long)val);
        lv_label_set_text(d->label_value, buf);
        lv_obj_clear_flag(d->label_unit, LV_OBJ_FLAG_HIDDEN);
    } else {
        val = d->timeout_min;
        vmin = 0;
        vmax = 30;
        if (val == 0) {
            /* 数字字体无中文字形, 常亮切中文字库 */
            lv_obj_set_style_text_font(d->label_value, &lv_font_msyh_16, 0);
            lv_label_set_text(d->label_value, "\xE5\xB8\xB8\xE4\xBA\xAE");
            lv_obj_add_flag(d->label_unit, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_set_style_text_font(d->label_value, &lv_font_montserrat_48, 0);
            snprintf(buf, sizeof(buf), "%ld", (long)val);
            lv_label_set_text(d->label_value, buf);
            lv_obj_clear_flag(d->label_unit, LV_OBJ_FLAG_HIDDEN);
        }
    }
    lv_bar_set_range(d->bar, vmin, vmax);
    lv_bar_set_value(d->bar, val, LV_ANIM_OFF);
}

static void setting_show_edit(setting_data_t *d, int item)
{
    setting_sync_display(d);
    d->edit_item = item;
    lv_obj_set_style_text_font(d->edit_name, &sk_title, 0);
    lv_label_set_text(d->edit_name, set_names[item]);
    lv_label_set_text(d->edit_icon, set_icons[item]);
    bool light = item == SET_BRIGHTNESS;
    lv_label_set_text(d->low, light ? "10%" : "常亮");
    lv_label_set_text(d->high, light ? "100%" : "30 分钟");
    lv_obj_clear_flag(d->edit_scr, LV_OBJ_FLAG_HIDDEN);

    int32_t init = item == SET_BRIGHTNESS ? d->brightness : d->timeout_min;
    d->edit_original = init;
    if (item == SET_BRIGHTNESS) {
        lv_label_set_text(d->label_unit, "%");
        motor_set_mode_range(MOTOR_MODE_FINE_DETENTS, 10, 100, init);
    } else {
        /* 31 档 × 8.23° ≈ 255° 全程: 细微模式(1°/档)只挤在 31° 里, 手感太差 */
        lv_label_set_text(d->label_unit, "\xE5\x88\x86\xE9\x92\x9F");
        motor_set_mode_range(MOTOR_MODE_COARSE_STRONG_DETENTS, 0, 30, init);
    }
    setting_edit_visual(d);
    pm_shake();
}

static void setting_exit_edit(setting_data_t *d, bool save)
{
    bool light = d->edit_item == SET_BRIGHTNESS;
    /* Web 已改过同一项时，先显示最新值，防止旧预览误存。 */
    int current = light ? display_get_brightness() : display_get_screen_timeout() / 60;
    if (save && current != d->edit_original) {
        if (light) display_preview_brightness(-1);
        setting_show_edit(d, d->edit_item);
        lv_label_set_text(d->edit_name, "网页已更新");
        lv_obj_set_style_text_font(d->edit_name, &lv_font_msyh_16, 0);
        return;
    }
    if (save) {
        if (!ui_nvs_save_i32(light ? "brightness" : "timeout",
                             light ? d->brightness : d->timeout_min)) {
            lv_label_set_text(d->label_value, "NVS!");
            return;   /* 留在编辑页，可重试或按压撤销 */
        }
        if (light) {
            display_set_brightness(d->brightness);
        } else {
            display_set_screen_timeout(d->timeout_min * 60);
        }
    } else if (light) {
        display_preview_brightness(-1);
    }
    d->brightness = display_get_brightness();
    d->timeout_min = display_get_screen_timeout() / 60;
    d->edit_item = -1;
    lv_obj_add_flag(d->edit_scr, LV_OBJ_FLAG_HIDDEN);
    setting_refresh_vals(d);
    motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
    if (save) {
        pm_shake();   /* 取消由 page_back 统一反馈 */
    }
}

static setting_data_t *s_setting;   /* 行回调取实例用 (单实例页面) */

/* 点击设置项 (滑动 >20px 不算点击) */
static lv_point_t press_pt;

static void setting_row_press_cb(lv_event_t *e)
{
    lv_indev_get_point(lv_indev_active(), &press_pt);
}

static void cal_restart_timer_cb(lv_timer_t *t)
{
    (void)t;
    esp_restart();
}

static void setting_row_cb(lv_event_t *e)
{
    lv_point_t now;
    lv_indev_get_point(lv_indev_active(), &now);
    int dx = now.x - press_pt.x;
    int dy = now.y - press_pt.y;
    if (dx * dx + dy * dy > SWIPE_PX * SWIPE_PX) {
        return;   /* 滑动, 不是点击 */
    }
    setting_data_t *d = s_setting;
    if (d == NULL || d->edit_item >= 0) {
        return;
    }
    int idx = (int)(intptr_t)lv_event_get_user_data(e) % SET_N;
    setting_set_focus(d, idx, 0);
    uint32_t tick = lv_tick_get();
    bool confirm = d->pending_item == idx && tick - d->pending_since < 4000;
    if (d->pending_item >= 0) setting_set_val(d, d->pending_item, "");
    d->pending_item = -1;
    if (idx == SET_CAL) {
        /* 电机校准重学: 双击确认 -> 清 NVS -> 重启开机校准 */
        if (confirm) {
            lv_timer_t *restart = lv_timer_create(cal_restart_timer_cb, 600, NULL);
            if (!restart) return;
            lv_timer_set_repeat_count(restart, 1);
            if (!motor_clear_calibration()) {
                lv_timer_del(restart);
                setting_set_val(d, SET_CAL, "NVS!");
                return;
            }
            setting_set_val(d, SET_CAL,
                            "\xE6\xA0\xA1\xE5\x87\x86\xE4\xB8\xAD\xE5\xB0\x86\xE9\x87\x8D\xE5\x90\xAF"); /* 校准中即将重启 */
        } else {
            d->pending_since = tick;
            d->pending_item = idx;
            setting_set_val(d, SET_CAL,
                            "\xE5\x86\x8D\xE7\x82\xB9\xE4\xB8\x80\xE6\xAC\xA1\xE7\xA1\xAE\xE8\xAE\xA4"); /* 再点一次确认 */
        }
    } else if (idx == SET_BLE) {
        d->ble_feedback = false;
        /* 清除蓝牙配对: 双击确认防误触 */
        if (confirm) {
            blehid_unpair_all();
            setting_set_val(d, SET_BLE, "\xE5\xB7\xB2\xE6\xB8\x85\xE9\x99\xA4"); /* 已清除 */
            d->ble_feedback = true;
            d->ble_feedback_since = tick;
            pm_shake();
        } else {
            d->pending_since = tick;
            d->pending_item = idx;
            setting_set_val(d, SET_BLE,
                            "\xE5\x86\x8D\xE7\x82\xB9\xE4\xB8\x80\xE6\xAC\xA1\xE7\xA1\xAE\xE8\xAE\xA4");
        }
    } else {
        setting_show_edit(d, idx);
    }
}

/* 编辑视图点击 → 保存退出 */
static void setting_edit_tap_cb(lv_event_t *e)
{
    page_t *p = (page_t *)lv_event_get_user_data(e);
    setting_data_t *d = p->data;
    if (d->edit_item >= 0) {
        setting_exit_edit(d, true);
    }
}

static void setting_timer_cb(lv_timer_t *t)
{
    setting_data_t *d = lv_timer_get_user_data(t);
    uint32_t now = lv_tick_get();
    if (d->pending_item >= 0 && now - d->pending_since >= 4000) {
        setting_set_val(d, d->pending_item, "");
        d->pending_item = -1;
    }
    if (d->ble_feedback && now - d->ble_feedback_since >= 3000) {
        setting_set_val(d, SET_BLE, "");
        d->ble_feedback = false;
    }
}

/* 只响应实际旋转。初始化失败或刚入队尚未切换模式时，旧档位不能覆盖设置。 */
static void setting_adjust(setting_data_t *d)
{
    motor_mode_t expected = d->edit_item == SET_BRIGHTNESS
                          ? MOTOR_MODE_FINE_DETENTS : MOTOR_MODE_COARSE_STRONG_DETENTS;
    if (!motor_is_ready() || motor_get_mode() != expected) return;
    int32_t pos = motor_get_position();
    if (d->edit_item == SET_BRIGHTNESS) {
        /* 快转瞬间端点制动未拉回, position 可短暂越界(9/101):
         * 不钳制会把非法值写进 NVS 并显示 "9 %"/"101 %" */
        if (pos < 10) pos = 10;
        if (pos > 100) pos = 100;
        d->brightness = pos;
        display_preview_brightness(pos);   /* 实时预览 */
    } else {
        if (pos < 0) pos = 0;
        if (pos > 30) pos = 30;
        d->timeout_min = pos;
    }
    setting_edit_visual(d);
}

static void pg_setting_create(page_t *p)
{
    setting_data_t *d = p->data;
    s_setting = d;
    d->pending_item = -1;
    d->focus = 0;
    d->edit_item = -1;
    d->brightness = display_get_brightness();
    d->timeout_min = display_get_screen_timeout() / 60;
    p->title = "\xE8\xAE\xBE\xE7\xBD\xAE";

    /* 列表: 独立滚动容器(flex), 编辑视图作为根上浮层, 互不影响 */
    lv_obj_t *list = ui_list_create(p->root, "点选设置 · 旋转浏览");
    d->list = list;
    lv_obj_add_event_cb(list, setting_scroll_follow_cb, LV_EVENT_SCROLL, d);
    lv_obj_add_event_cb(list, setting_scroll_wrap_cb, LV_EVENT_SCROLL_END, d);

    for (int i = 0; i < ROWS_N; i++) {
        int k = i % SET_N;

        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 220, ITEM_H);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, setting_row_press_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(row, setting_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        d->rows[i] = row;
        d->val_labels[i] = ui_row_content(row, PAGE_SETTING, set_icons[k], set_names[k], set_descs[k]);
    }

    setting_refresh_vals(d);
    setting_set_val(d, SET_BLE, "");

    /* ---- 编辑视图 (线性量程) ---- */
    d->edit_scr = lv_obj_create(p->root);
    lv_obj_remove_style_all(d->edit_scr);
    lv_obj_set_size(d->edit_scr, 240, 320);
    lv_obj_set_pos(d->edit_scr, 0, 0);
    lv_obj_set_style_bg_color(d->edit_scr, lv_color_hex(XK_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(d->edit_scr, LV_OPA_COVER, 0);
    lv_obj_add_flag(d->edit_scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(d->edit_scr, setting_edit_tap_cb, LV_EVENT_CLICKED, p);
    lv_obj_set_user_data(d->edit_scr, p);
    lv_obj_add_flag(d->edit_scr, LV_OBJ_FLAG_HIDDEN);

    lv_obj_remove_flag(d->edit_scr, LV_OBJ_FLAG_SCROLLABLE);
    d->edit_icon = ui_text(d->edit_scr, &sk_icon_30, XK_COLOR_SYSTEM, SK_SUN, LV_ALIGN_TOP_MID, 0, 38);
    d->edit_name = ui_text(d->edit_scr, &sk_title, XK_COLOR_TEXT, "", LV_ALIGN_TOP_MID, 0, 73);
    d->label_value = ui_text(d->edit_scr, &lv_font_montserrat_48, XK_COLOR_TEXT, "0", LV_ALIGN_TOP_MID, 0, 100);
    d->label_unit = ui_text(d->edit_scr, &lv_font_msyh_16, XK_COLOR_GRAY, "%", LV_ALIGN_TOP_MID, 0, 157);
    d->bar = lv_bar_create(d->edit_scr);
    lv_obj_set_size(d->bar, 200, 15);
    lv_obj_set_pos(d->bar, 20, 190);
    lv_obj_set_style_bg_color(d->bar, lv_color_hex(XK_COLOR_BORDER), 0);
    lv_obj_set_style_bg_color(d->bar, lv_color_hex(XK_COLOR_SYSTEM), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(d->bar, LV_OPA_COVER, 0);
    lv_obj_remove_flag(d->bar, LV_OBJ_FLAG_CLICKABLE);
    d->low = ui_text(d->edit_scr, &lv_font_msyh_16, XK_COLOR_GRAY, "", LV_ALIGN_TOP_LEFT, 20, 211);
    d->high = ui_text(d->edit_scr, &lv_font_msyh_16, XK_COLOR_GRAY, "", LV_ALIGN_TOP_RIGHT, -20, 211);
    lv_obj_t *save = ui_block(d->edit_scr, 20, 246, 200, 42, 21, XK_COLOR_PANEL);
    ui_text(save, &lv_font_msyh_16, XK_COLOR_SYSTEM, "点屏保存", LV_ALIGN_CENTER, 0, 0);
    ui_text(d->edit_scr, &lv_font_msyh_16, XK_COLOR_GRAY, "旋转调节 · 返回取消", LV_ALIGN_BOTTOM_MID, 0, -5);

    d->timer = lv_timer_create(setting_timer_cb, 100, d);
    motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
    setting_set_focus(d, 0, 0);
}

static void pg_setting_destroy(page_t *p)
{
    s_setting = NULL;
    setting_data_t *d = p->data;
    if (d) {
        if (d->edit_item == SET_BRIGHTNESS) display_preview_brightness(-1);
        if (d->timer) lv_timer_del(d->timer);
        free(d);
    }
    p->data = NULL;
}

static void pg_setting_on_rotate(page_t *p, int32_t steps)
{
    setting_data_t *d = p->data;
    if (d->edit_item < 0) {
        /* 无级循环: 亮度->熄屏->蓝牙->校准->亮度... */
        d->focus = ((d->focus + steps) % SET_N + SET_N) % SET_N;
        setting_set_focus(d, d->focus, (int)steps);
    } else {
        setting_adjust(d);
    }
}

/* 编辑模式中快转是调值输入, 禁用甩动返回手势 */
static bool setting_flick_block(page_t *p)
{
    setting_data_t *d = p->data;
    return d->edit_item >= 0;
}

static void pg_setting_on_back(page_t *p)
{
    setting_data_t *d = p->data;
    if (d->edit_item >= 0) {
        setting_exit_edit(d, false);
    } else {
        pm_pop();
    }
}

static void pg_setting_on_resume(page_t *p)
{
    setting_data_t *d = p->data;
    if (d->edit_item == SET_BRIGHTNESS) {
        motor_set_mode_range(MOTOR_MODE_FINE_DETENTS, 10, 100, d->brightness);
    } else if (d->edit_item == SET_TIMEOUT) {
        motor_set_mode_range(MOTOR_MODE_COARSE_STRONG_DETENTS, 0, 30, d->timeout_min);
    } else {
        motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
        setting_set_focus(d, d->focus, 0);
    }
}

static void pg_setting_on_tick(page_t *p)
{
    setting_data_t *d = p->data;
    if (d->edit_item < 0) setting_sync_display(d);
}

const page_ops_t pg_setting_ops = {
    .data_size = sizeof(setting_data_t),
    .create = pg_setting_create,
    .destroy = pg_setting_destroy,
    .on_rotate = pg_setting_on_rotate,
    .on_back = pg_setting_on_back,
    .on_tick = pg_setting_on_tick,
    .on_resume = pg_setting_on_resume,
    .flick_block = setting_flick_block,
};
