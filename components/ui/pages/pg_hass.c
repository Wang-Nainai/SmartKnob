#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "page_mgr.h"
#include "panel_icons.h"
#include "motor.h"
#include "mqtt.h"
#include "hass_cfg.h"

LV_FONT_DECLARE(lv_font_montserrat_26);
LV_FONT_DECLARE(lv_font_montserrat_48);
LV_FONT_DECLARE(lv_font_msyh_16);

/* ============================================================
 * 智能家居页 (无限循环, 与主菜单同架构)
 * - 设备列表来自 Web 配置 (hass_cfg, dev1..devN), 上限 6 台
 * - N 设备 x 3 副本环形列表, 触摸可滑, 焦点跟随, 旋转连贯循环
 * - 灯：点击开关或旋转到开/关档。空调：独立电源，点选温度或风速再旋转。
 * ============================================================ */

#define COPY_N        3
#define ROWS_MAX      (HASS_MAX_DEVICES * COPY_N)
#define ITEM_H        UI_ROW_H
#define SWIPE_PX      20

static const char *ac_fan_names[4] = {
    "\xE8\x87\xAA\xE5\x8A\xA8", /* 自动 */
    "\xE4\xBD\x8E\xE9\x80\x9F", /* 低速 */
    "\xE4\xB8\xAD\xE9\x80\x9F", /* 中速 */
    "\xE9\xAB\x98\xE9\x80\x9F", /* 高速 */
};

typedef struct {
    int focus;
    int cur_row;
    bool anim_lock;
    bool in_control;
    lv_obj_t *list;
    lv_obj_t *rows[ROWS_MAX];
    lv_obj_t *infos[ROWS_MAX];
    lv_obj_t *ctrl_scr;     /* 控制视图 */
    lv_obj_t *lamp;
    lv_obj_t *bulb;
    lv_obj_t *toggle;
    lv_obj_t *thumb;
    lv_obj_t *ac_power;
    lv_obj_t *ac_rows[2];
    lv_obj_t *degrees;
    lv_obj_t *temp_bar;
    lv_obj_t *fan_options[4];
    lv_obj_t *label_state;  /* 已开启/已关闭 */
    lv_obj_t *label_name;   /* 设备名 */
    lv_obj_t *label_hint;   /* 底部操作提示(按设备变化) */
    int num;                                       /* 已配置设备数 1..6 */
    hass_device_cfg_t devs[HASS_MAX_DEVICES];      /* 设备列表(Web 配置) */
    char titles[HASS_MAX_DEVICES][HASS_NAME_MAX_BYTES];
    unsigned generation;
    hass_state_t report[HASS_MAX_DEVICES];
    unsigned waiting[HASS_MAX_DEVICES]; /* power, temperature, fan */
    uint32_t sent_at[HASS_MAX_DEVICES][3];
    bool connected;
    const char *notice[HASS_MAX_DEVICES];
    uint32_t notice_at[HASS_MAX_DEVICES];
    bool dev_on[HASS_MAX_DEVICES];
    int ac_temp[HASS_MAX_DEVICES];  /* 空调目标温度 16..30 (按设备独立) */
    int ac_fan[HASS_MAX_DEVICES];   /* 空调目标风速 0自动 1低 2中 3高 (按设备独立) */
    int ac_mode[HASS_MAX_DEVICES];  /* 空调调节模式 0=温度 1=风速 (按设备独立) */
    lv_timer_t *timer;      /* 结算发布: 旋转停止 250ms 后发一次绝对值 */
    uint32_t last_move_tick;
    int last_pub_temp[HASS_MAX_DEVICES];  /* 上次已发布的值(去重, 按设备独立) */
    int last_pub_fan[HASS_MAX_DEVICES];
    bool fan_requested[HASS_MAX_DEVICES]; /* 未收到状态时点默认档也应发送 */
} hass_data_t;

static hass_data_t *s_hass;   /* 行回调取实例用 (单实例页面) */

/* 设备类型判定/图标 */
static bool hass_is_ac(hass_data_t *d, int idx)
{
    return d->devs[idx].type == HASS_TYPE_AC;
}

static const char *hass_icon_by_type(const hass_device_cfg_t *dev)
{
    return dev->type == HASS_TYPE_AC ? SK_AC : SK_BULB;
}

/* 字库只含 BMP 子集。缺字时用类型和列表序号作屏显别名，不改 MQTT 名称。 */
static bool hass_name_fits_font(const char *name)
{
    const uint8_t *p = (const uint8_t *)name;
    while (*p) {
        uint32_t ch = *p++;
        if (ch >= 0x80) {
            if (ch < 0xc2 || ch >= 0xf0) return false;
            int n = ch < 0xe0 ? 1 : 2;
            ch &= n == 1 ? 31 : 15;
            while (n--) {
                if ((*p & 0xc0) != 0x80) return false;
                ch = (ch << 6) | (*p++ & 63);
            }
        }
        lv_font_glyph_dsc_t glyph;
        if (ch < 32 || !lv_font_get_glyph_dsc(&lv_font_msyh_16, &glyph, ch, 0) ||
            glyph.is_placeholder) return false;
    }
    return true;
}

/* 设备 level 通道键: dev<序号>_temp / dev<序号>_fan */
static void hass_level_key(hass_data_t *d, int idx, bool fan, char *out, size_t size)
{
    snprintf(out, size, "dev%d_%s", d->devs[idx].id, fan ? "fan" : "temp");
}

static void hass_focus_visual(hass_data_t *d, int idx)
{
    if (idx < 0 || idx >= d->num) {
        return;
    }
    d->focus = idx;
    for (int k = 0; k < d->num; k++) {
        bool f = (k == idx);
        for (int c = 0; c < COPY_N; c++) {
            int r = c * d->num + k;
            ui_row_focus(d->rows[r], f);
        }
    }
}

static void hass_set_focus(hass_data_t *d, int idx, int dir)
{
    if (idx < 0 || idx >= d->num) {
        return;
    }
    hass_focus_visual(d, idx);
    if (d->num == 1) return;
    int nr = d->cur_row + dir;
    if (dir == 0 || nr < 0 || nr >= d->num * COPY_N || (nr % d->num) != idx) {
        nr = d->num + idx;
    }
    if (d->num == 2) nr = 1 + idx;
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
static void hass_scroll_follow_cb(lv_event_t *e)
{
    hass_data_t *d = lv_event_get_user_data(e);
    if (d->anim_lock || d->in_control) {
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
    if (nr >= d->num * COPY_N) {
        nr = d->num * COPY_N - 1;
    }
    int idx = d->num == 2 ? (nr >= 2) : nr % d->num;
    if (idx != d->focus) {
        hass_focus_visual(d, idx);
    }
}

/* 滚动停止后归位中间副本 (像素相同, 跳变无感) */
static void hass_scroll_wrap_cb(lv_event_t *e)
{
    hass_data_t *d = lv_event_get_user_data(e);
    d->anim_lock = false;
    if (d->num <= 2) return;
    lv_obj_t *root = lv_event_get_target(e);
    int32_t vh = lv_obj_get_height(root);
    if (vh < ITEM_H) {
        vh = 3 * ITEM_H;
    }
    int32_t base = (int32_t)d->num * ITEM_H - (vh - ITEM_H) / 2;
    int32_t y = lv_obj_get_scroll_y(root);
    int32_t ny = y;
    if (ny >= base + d->num * ITEM_H) {
        ny -= d->num * ITEM_H;
    } else if (ny < base) {
        ny += d->num * ITEM_H;
    }
    d->cur_row = d->num + d->focus;
    if (ny != y) {
        lv_obj_scroll_to_y(root, ny, LV_ANIM_OFF);
    }
}

/* 空调电机模式: 温度 16..30 -> 15 个档位 (0..14), 风速 4 档 (0..3)
 * 状态按设备槽位独立(多台空调不互串) */
static void hass_ac_motor_mode(hass_data_t *d)
{
    int f = d->focus;
    if (d->ac_mode[f] == 0) {
        motor_set_mode_range(MOTOR_MODE_ADJUSTER, 0, 14, d->ac_temp[f] - 16);
    } else {
        motor_set_mode_range(MOTOR_MODE_ADJUSTER, 0, 3, d->ac_fan[f]);
    }
}

static void hass_ctrl_visual(hass_data_t *d);

static void hass_notice(hass_data_t *d, int f, const char *message)
{
    d->notice[f] = message;
    d->notice_at[f] = lv_tick_get();
}

static void hass_sent(hass_data_t *d, int f, int field)
{
    d->waiting[f] |= 1u << field;
    d->sent_at[f][field] = lv_tick_get();
    d->notice[f] = NULL;
}

static void restore_position(hass_data_t *d, int f)
{
    if (!d->in_control || d->focus != f) return;
    int pos = hass_is_ac(d,f) ? (d->ac_mode[f] ? d->ac_fan[f] : d->ac_temp[f]-16)
                               : (int)d->dev_on[f];
    motor_set_position(pos);
}

/* 结算发布: 空调节值(温度/风速)在旋转静止 250ms 后发布一次绝对值,
 * 惯性滑过若干档也只发终值, HA 不会收到一串中间值.
 * 拒绝入队时撤销本次调节，不能每 50 ms 自动重试或在重连后重放 */
static void hass_flush_pending(hass_data_t *d)
{
    int f = d->focus;
    if (d->generation != hass_cfg_generation()) return;
    if (!mqtt_ha_is_connected()) {
        d->ac_temp[f] = d->last_pub_temp[f];
        d->ac_fan[f] = d->last_pub_fan[f];
        d->fan_requested[f] = false;
        d->connected = false;
        return;
    }
    if (!hass_is_ac(d, f)) {
        return;
    }
    bool rejected = false;
    char key[24];
    if (d->ac_temp[f] != d->last_pub_temp[f]) {
        hass_level_key(d, f, false, key, sizeof(key));
        if (mqtt_ha_publish_level(key, d->ac_temp[f])) {
            d->last_pub_temp[f] = d->ac_temp[f];
            hass_sent(d, f, 1);
        } else {
            d->ac_temp[f] = d->last_pub_temp[f];
            rejected = true;
        }
    }
    if (d->fan_requested[f] || d->ac_fan[f] != d->last_pub_fan[f]) {
        hass_level_key(d, f, true, key, sizeof(key));
        if (mqtt_ha_publish_level(key, d->ac_fan[f])) {
            d->fan_requested[f] = false;
            d->last_pub_fan[f] = d->ac_fan[f];
            hass_sent(d, f, 2);
        } else {
            d->fan_requested[f] = false;
            d->ac_fan[f] = d->last_pub_fan[f];
            rejected = true;
        }
    }
    if (rejected) {
        hass_notice(d, f, "发送失败");
        restore_position(d, f);
        if (d->in_control) hass_ctrl_visual(d);
    }
}

static void hass_timer_cb(lv_timer_t *t)
{
    hass_data_t *d = lv_timer_get_user_data(t);
    if (!d->in_control || !hass_is_ac(d, d->focus)) {
        return;
    }
    if ((uint32_t)(lv_tick_get() - d->last_move_tick) < 250) {
        return;   /* 还在转 */
    }
    hass_flush_pending(d);
}

static const char *report_label(hass_data_t *d, int f)
{
    if (!mqtt_ha_is_connected()) return "未连接";
    if (hass_is_ac(d, f) && (d->fan_requested[f] || d->ac_temp[f] != d->last_pub_temp[f] ||
                              d->ac_fan[f] != d->last_pub_fan[f])) return "调节中";
    if (d->notice[f]) return d->notice[f];
    if (d->waiting[f]) return "等待同步";
    if (d->report[f].power == -2) return "未同步";
    if (d->report[f].power < 0) return "不可用";
    return d->report[f].power ? "已开启" : "已关闭";
}

static void visible(lv_obj_t *obj, bool show)
{
    if (show) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

/* 区分本地编辑值、等待回报和设备实测状态，不能把电机初始档位当成 HA 回报。 */
static void hass_ctrl_visual(hass_data_t *d)
{
    int f = d->focus;
    bool ac = hass_is_ac(d, f);
    bool online = mqtt_ha_is_connected();
    bool known = online && (d->report[f].power >= 0 || (d->waiting[f] & 1));
    bool on = known && d->dev_on[f];
    bool fan = d->ac_mode[f] != 0;
    bool temp_edit = d->ac_temp[f] != d->last_pub_temp[f];
    bool fan_edit = d->fan_requested[f] || d->ac_fan[f] != d->last_pub_fan[f];
    if (strcmp(lv_label_get_text(d->label_name), d->titles[f]))
        lv_label_set_text(d->label_name, d->titles[f]);
    lv_label_set_text(d->label_state, report_label(d, f));
    lv_obj_set_style_text_color(d->label_state, lv_color_hex(online && d->notice[f] ? XK_COLOR_ALERT :
                                online && d->waiting[f] ? XK_COLOR_AMBER :
                                on ? XK_COLOR_TEXT : XK_COLOR_GRAY), 0);
    visible(d->lamp, !ac);
    visible(d->ac_power, ac);
    visible(d->ac_rows[0], ac);
    visible(d->ac_rows[1], ac);
    if (!ac) {
        lv_label_set_text(d->bulb, on ? SK_LIT : SK_BULB);
        lv_obj_set_style_text_color(d->bulb, lv_color_hex(on ? XK_COLOR_AMBER : XK_COLOR_FAINT), 0);
        lv_obj_set_style_bg_color(d->toggle, lv_color_hex(on ? XK_COLOR_SWITCH : XK_COLOR_BORDER), 0);
        lv_obj_set_x(d->thumb, known ? (on ? 89 : 5) : 47);
        lv_obj_set_style_bg_color(d->thumb, lv_color_hex(known ? XK_COLOR_TEXT : XK_COLOR_FAINT), 0);
        lv_label_set_text(d->label_hint, online ? "逆转关灯 · 顺转开灯" : "等待恢复连接");
        return;
    }

    lv_obj_set_style_bg_color(d->ac_power, lv_color_hex(on ? XK_COLOR_HOME : XK_COLOR_PANEL), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(d->ac_power, 0),
                                lv_color_hex(on ? XK_COLOR_BG : XK_COLOR_TEXT), 0);
    bool temp_known = online && (d->report[f].temp >= 16 || temp_edit || (d->waiting[f] & 2));
    bool fan_known = online && (d->report[f].fan >= 0 || fan_edit || (d->waiting[f] & 4));
    char buf[12] = "--";
    if (temp_known) snprintf(buf, sizeof(buf), "%d", d->ac_temp[f]);
    lv_label_set_text(d->degrees, buf);
    lv_bar_set_value(d->temp_bar, temp_known ? d->ac_temp[f] - 16 : 0, LV_ANIM_OFF);
    /* 未选中的参数仍显示当前值，旋钮焦点由高亮边框和主题色填充共同标识。 */
    lv_obj_set_style_bg_color(d->temp_bar, lv_color_hex(fan ? XK_COLOR_GRAY : XK_COLOR_HOME), LV_PART_INDICATOR);
    lv_obj_set_state(d->ac_rows[0], LV_STATE_CHECKED, !fan);
    lv_obj_set_state(d->ac_rows[1], LV_STATE_CHECKED, fan);
    for (int i = 0; i < 4; ++i) {
        bool chosen = fan_known && d->ac_fan[f] == i;
        if (chosen) lv_obj_set_style_bg_color(d->fan_options[i],
                        lv_color_hex(fan ? XK_COLOR_HOME : XK_COLOR_GRAY), LV_STATE_CHECKED);
        lv_obj_set_state(d->fan_options[i], LV_STATE_CHECKED, chosen);
    }
    lv_label_set_text(d->label_hint, !online ? "等待恢复连接" :
                      fan ? "旋转调风速 · 点温度切换" : "旋转调温度 · 点风速切换");
}

/* The MQTT task updates snapshots only. All LVGL and detent changes stay on the UI task. */
static void sync_reports(hass_data_t *d)
{
    bool connected = mqtt_ha_is_connected();
    bool reconnected = connected && !d->connected;
    d->connected = connected;
    for (int f=0; f<d->num; f++) {
        hass_state_t s = connected ? hass_state_get(d->devs[f].id) : (hass_state_t){-2,-1,-1,0,0};
        bool active = d->in_control && d->focus == f;
        bool ac = hass_is_ac(d,f);
        bool editing = active && ac && (d->fan_requested[f] || d->ac_temp[f] != d->last_pub_temp[f] ||
                                        d->ac_fan[f] != d->last_pub_fan[f]);
        if (editing && connected) continue;
        unsigned prior = d->waiting[f];
        if (!connected) d->waiting[f] = 0;
        if (!connected || lv_tick_elaps(d->notice_at[f]) >= 3500) d->notice[f] = NULL;
        if (s.seq && s.seq != d->report[f].seq) {
            if (s.power == (int)d->dev_on[f]) d->waiting[f] &= ~1u;
            if (s.temp == d->ac_temp[f]) d->waiting[f] &= ~2u;
            if (s.fan == d->ac_fan[f]) d->waiting[f] &= ~4u;
        }
        for (int field=0; field<3; ++field) {
            unsigned bit = 1u << field;
            if ((d->waiting[f] & bit) && lv_tick_elaps(d->sent_at[f][field]) >= 6000) {
                d->waiting[f] &= ~bit;
                hass_notice(d, f, "未确认");
            }
        }
        bool changed = reconnected || s.seq != d->report[f].seq || prior != d->waiting[f] ||
                       s.power != d->report[f].power || s.temp != d->report[f].temp ||
                       s.fan != d->report[f].fan;
        d->report[f] = s;
        if (!(d->waiting[f] & 1) && s.power >= 0 && d->dev_on[f] != (bool)s.power) {
            d->dev_on[f] = s.power;
            if (active && !ac) motor_set_position(s.power);
        }
        if (!connected) {
            d->fan_requested[f] = false;
            d->ac_temp[f] = d->last_pub_temp[f];
            d->ac_fan[f] = d->last_pub_fan[f];
        }
        if (!(d->waiting[f] & 2) && s.temp >= 16 && s.temp != d->ac_temp[f]) {
            d->ac_temp[f] = d->last_pub_temp[f] = s.temp;
            if (active && !d->ac_mode[f] && ac) motor_set_position(s.temp-16);
        }
        if (!(d->waiting[f] & 4) && s.fan >= 0 && s.fan != d->ac_fan[f]) {
            d->ac_fan[f] = d->last_pub_fan[f] = s.fan;
            if (active && d->ac_mode[f] && ac) motor_set_position(s.fan);
        }
        if (reconnected) restore_position(d, f);
        const char *label = report_label(d,f);
        for (int i=f; i<d->num*COPY_N; i+=d->num)
            if (strcmp(lv_label_get_text(d->infos[i]),label)) lv_label_set_text(d->infos[i],label);
        if (active && (changed || strcmp(lv_label_get_text(d->label_state),label))) hass_ctrl_visual(d);
    }
}

static void hass_show_control(hass_data_t *d, bool ctrl)
{
    if (ctrl) sync_reports(d);
    d->in_control = ctrl;
    if (ctrl) {
        hass_ctrl_visual(d);
        lv_obj_clear_flag(d->ctrl_scr, LV_OBJ_FLAG_HIDDEN);
        if (hass_is_ac(d, d->focus)) {
            /* 温度/风速: 每度一个档位 */
            hass_ac_motor_mode(d);
        } else {
            /* 灯: 开/关两档, 初始档位=当前状态 */
            motor_set_mode_range(MOTOR_MODE_ON_OFF, 0, 1, d->dev_on[d->focus] ? 1 : 0);
        }
    } else {
        lv_obj_add_flag(d->ctrl_scr, LV_OBJ_FLAG_HIDDEN);
        hass_flush_pending(d);   /* 退出控制视图前把未结算的值发出去 */
        /* 离开后不重放失败或离线的输入。 */
        int f = d->focus;
        d->fan_requested[f] = false;
        d->ac_temp[f] = d->last_pub_temp[f];
        d->ac_fan[f] = d->last_pub_fan[f];
        motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
    }
}

/* 点击设备行 → 控制视图 (滑动 >20px 不算点击) */
static lv_point_t press_pt;

static void hass_row_press_cb(lv_event_t *e)
{
    lv_indev_get_point(lv_indev_active(), &press_pt);
}

static void hass_row_cb(lv_event_t *e)
{
    lv_point_t now;
    lv_indev_get_point(lv_indev_active(), &now);
    int dx = now.x - press_pt.x;
    int dy = now.y - press_pt.y;
    if (dx * dx + dy * dy > SWIPE_PX * SWIPE_PX) {
        return;   /* 滑动, 不是点击 */
    }
    hass_data_t *d = s_hass;
    if (d == NULL || d->in_control) {
        return;
    }
    int idx = (int)(intptr_t)lv_event_get_user_data(e) % d->num;
    hass_set_focus(d, idx, 0);
    hass_show_control(d, true);
    pm_shake();
}

/* 开/关切换 (所有设备) */
static void hass_toggle_power(hass_data_t *d, bool from_touch)
{
    if (d->generation != hass_cfg_generation() || !mqtt_ha_is_connected()) return;
    bool on = !d->dev_on[d->focus];
    if (!mqtt_ha_publish_action(d->devs[d->focus].id-1, on ? "on" : "off")) {
        hass_notice(d, d->focus, "发送失败");
        if (!hass_is_ac(d, d->focus)) restore_position(d, d->focus);
        hass_ctrl_visual(d);
        return;
    }
    hass_sent(d, d->focus, 0);
    d->dev_on[d->focus] = on;
    mqtt_ha_publish_cmd(d->devs[d->focus].name, on ? "ON" : "OFF");
    /* 灯: 电机同步到对应档位, 圆点与状态一致 */
    if (from_touch && !hass_is_ac(d, d->focus)) {
        motor_set_position(on ? 1 : 0);
    }
    hass_ctrl_visual(d);
    pm_shake();
}

/* 只有明确的电源键才能切换开关，点空白处或调节区不会误关空调。 */
static void hass_control_cb(lv_event_t *e)
{
    hass_data_t *d = lv_event_get_user_data(e);
    if (!d->in_control || d->generation != hass_cfg_generation()) return;
    lv_obj_t *target = lv_event_get_current_target(e);
    if (target == d->ac_power || target == d->toggle) {
        hass_toggle_power(d, true);
        return;
    }
    int f = d->focus;
    if (!hass_is_ac(d, f)) return;
    int next = target != d->ac_rows[0];
    int choice = -1;
    for (int i = 0; i < 4; ++i) if (target == d->fan_options[i]) choice = i;
    if (next == d->ac_mode[f] && choice < 0) return;
    if (next != d->ac_mode[f]) hass_flush_pending(d);
    d->ac_mode[f] = next;
    /* 点风速标题只切换焦点，直接点档位则与旋钮共用 250 ms 合并发布。 */
    if (choice >= 0 && mqtt_ha_is_connected()) {
        d->fan_requested[f] = d->report[f].fan < 0 && !(d->waiting[f] & 4);
        d->ac_fan[f] = choice;
        d->last_move_tick = lv_tick_get();
    }
    hass_ctrl_visual(d);
    hass_ac_motor_mode(d);
    pm_shake();
}

static lv_obj_t *control_button(hass_data_t *d, lv_obj_t *parent, int x, int y, int w, int h, int r)
{
    lv_obj_t *b = ui_block(parent, x, y, w, h, r, XK_COLOR_PANEL);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, hass_control_cb, LV_EVENT_CLICKED, d);
    lv_obj_set_style_bg_color(b, ui_tint(XK_COLOR_HOME, LV_OPA_30), LV_STATE_PRESSED);
    return b;
}

static void create_controls(hass_data_t *d)
{
    lv_obj_t *root = d->ctrl_scr;
    d->label_name = ui_text(root, &lv_font_msyh_16, XK_COLOR_TEXT, "", LV_ALIGN_TOP_LEFT, 16, 32);
    lv_obj_set_size(d->label_name, 154, 22);
    lv_label_set_long_mode(d->label_name, LV_LABEL_LONG_SCROLL);
    d->label_state = ui_text(root, &lv_font_msyh_16, XK_COLOR_GRAY, "", LV_ALIGN_TOP_LEFT, 16, 55);
    d->label_hint = ui_text(root, &lv_font_msyh_16, XK_COLOR_GRAY, "", LV_ALIGN_BOTTOM_MID, 0, -6);

    d->lamp = ui_block(root, 0, 82, 240, 200, 0, XK_COLOR_BG);
    d->bulb = ui_text(d->lamp, &sk_icon_80, XK_COLOR_AMBER, SK_LIT, LV_ALIGN_TOP_MID, 0, 7);
    d->toggle = control_button(d, d->lamp, 49, 111, 142, 58, 29);
    d->thumb = ui_block(d->toggle, 5, 5, 48, 48, 24, XK_COLOR_TEXT);

    d->ac_power = control_button(d, root, 177, 30, 50, 48, 24);
    ui_text(d->ac_power, &sk_icon_30, XK_COLOR_TEXT, SK_POWER, LV_ALIGN_CENTER, 0, 0);
    d->ac_rows[0] = control_button(d, root, 10, 86, 220, 105, 18);
    d->ac_rows[1] = control_button(d, root, 10, 199, 220, 85, 18);
    for (int i = 0; i < 2; ++i) {
        lv_obj_t *b = d->ac_rows[i];
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(XK_COLOR_PANEL), 0);
        lv_obj_set_style_border_color(b, lv_color_hex(XK_COLOR_HOME), LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(b, ui_tint(XK_COLOR_HOME, LV_OPA_20), LV_STATE_CHECKED);
    }
    lv_obj_t *temp = d->ac_rows[0];
    ui_text(temp, &sk_icon_30, XK_COLOR_GRAY, SK_TEMP, LV_ALIGN_TOP_LEFT, 11, 11);
    ui_text(temp, &lv_font_msyh_16, XK_COLOR_TEXT, "目标温度", LV_ALIGN_TOP_LEFT, 12, 44);
    d->degrees = ui_text(temp, &lv_font_montserrat_48, XK_COLOR_TEXT, "--", LV_ALIGN_TOP_RIGHT, -37, 8);
    ui_text(temp, &lv_font_msyh_16, XK_COLOR_GRAY, "°C", LV_ALIGN_TOP_RIGHT, -12, 16);
    d->temp_bar = lv_bar_create(temp);
    lv_obj_set_size(d->temp_bar, 138, 7);
    lv_obj_align(d->temp_bar, LV_ALIGN_BOTTOM_MID, 0, -16);
    lv_obj_set_style_bg_color(d->temp_bar, lv_color_hex(XK_COLOR_BORDER), 0);
    lv_obj_set_style_bg_opa(d->temp_bar, LV_OPA_COVER, 0);
    lv_obj_remove_flag(d->temp_bar, LV_OBJ_FLAG_CLICKABLE);
    lv_bar_set_range(d->temp_bar, 0, 14);
    ui_text(temp, &lv_font_montserrat_14, XK_COLOR_GRAY, "16", LV_ALIGN_BOTTOM_LEFT, 12, -11);
    ui_text(temp, &lv_font_montserrat_14, XK_COLOR_GRAY, "30", LV_ALIGN_BOTTOM_RIGHT, -12, -11);
    lv_obj_t *air = d->ac_rows[1];
    ui_text(air, &sk_icon_30, XK_COLOR_GRAY, SK_AIR, LV_ALIGN_TOP_LEFT, 11, 4);
    ui_text(air, &lv_font_msyh_16, XK_COLOR_TEXT, "风速", LV_ALIGN_TOP_LEFT, 48, 8);
    for (int i = 0; i < 4; ++i) {
        lv_obj_t *option = ui_text(air, &lv_font_msyh_16, XK_COLOR_GRAY, ac_fan_names[i],
                                   LV_ALIGN_TOP_LEFT, 6 + 51*i, 39);
        lv_obj_set_size(option, 51, 34);
        lv_obj_set_style_pad_top(option, 6, 0);
        lv_obj_set_style_text_align(option, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_bg_opa(option, LV_OPA_COVER, LV_STATE_CHECKED);
        lv_obj_set_style_text_color(option, lv_color_hex(XK_COLOR_BG), LV_STATE_CHECKED);
        lv_obj_set_style_radius(option, 12, 0);
        lv_obj_add_flag(option, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(option, hass_control_cb, LV_EVENT_CLICKED, d);
        d->fan_options[i] = option;
    }
}

static void pg_hass_create(page_t *p)
{
    hass_data_t *d = p->data;
    s_hass = d;
    d->focus = 0;
    d->in_control = false;
    /* 设备列表: Web 配置驱动 (缺省回退 卧室灯/客厅灯/过道灯/卧室空调) */
    d->generation = hass_cfg_generation();
    d->num = hass_cfg_load(d->devs, HASS_MAX_DEVICES);
    for (int i = 0; i < d->num; i++) {
        d->dev_on[i] = false;
        if (hass_name_fits_font(d->devs[i].name))
            memcpy(d->titles[i], d->devs[i].name, sizeof(d->titles[i]));
        else
            snprintf(d->titles[i], sizeof(d->titles[i]), "%s · %02d",
                     hass_is_ac(d,i) ? "空调" : "灯", i+1);
    }
    p->title = "\xE6\x99\xBA\xE8\x83\xBD\xE5\xAE\xB6\xE5\xB1\x85";

    /* 设备列表: 独立滚动容器(flex), 控制视图作为根上浮层, 互不影响 */
    lv_obj_t *list = ui_list_create(p->root, d->num == 1 ? "点选设备进入控制" : "旋转浏览 · 点选设备");
    d->list = list;
    lv_obj_add_event_cb(list, hass_scroll_follow_cb, LV_EVENT_SCROLL, d);
    lv_obj_add_event_cb(list, hass_scroll_wrap_cb, LV_EVENT_SCROLL_END, d);

    if (d->num == 1) lv_obj_remove_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    int rows_n = d->num * COPY_N;
    for (int i = 0; i < rows_n; i++) {
        int k = i % d->num;

        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 220, ITEM_H);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, hass_row_press_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(row, hass_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        d->rows[i] = row;
        d->infos[i] = ui_row_content(row, PAGE_HASS, hass_icon_by_type(&d->devs[k]), d->titles[k], "未同步");
        /* 一两台设备只展示中间副本，两头各留一行空位供居中。 */
        if (d->num <= 2 && (i < d->num || i >= 2 * d->num)) {
            if (i < d->num - 1 || i > 2 * d->num) lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_flag(lv_obj_get_child(row, 0), LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* ---- 控制视图 (Apple Home / watchOS 风格) ---- */
    d->ctrl_scr = lv_obj_create(p->root);
    lv_obj_remove_style_all(d->ctrl_scr);
    lv_obj_set_size(d->ctrl_scr, 240, 320);
    lv_obj_set_pos(d->ctrl_scr, 0, 0);
    lv_obj_set_style_bg_color(d->ctrl_scr, lv_color_hex(XK_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(d->ctrl_scr, LV_OPA_COVER, 0);
    lv_obj_add_flag(d->ctrl_scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(d->ctrl_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(d->ctrl_scr, LV_OBJ_FLAG_HIDDEN);
    create_controls(d);

    for (int i = 0; i < d->num; i++) {
        d->ac_temp[i] = 26;
        d->ac_fan[i] = 0;
        d->ac_mode[i] = 0;
        d->last_pub_temp[i] = 26;
        d->last_pub_fan[i] = 0;
    }
    d->last_move_tick = 0;
    sync_reports(d);
    hass_ctrl_visual(d);
    d->timer = lv_timer_create(hass_timer_cb, 50, d);

    motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
    hass_set_focus(d, 0, 0);
}

static void pg_hass_destroy(page_t *p)
{
    hass_data_t *d = p->data;
    if (s_hass == d) s_hass = NULL;
    if (d) {
        if (d->timer) lv_timer_del(d->timer);
        free(d);
    }
    p->data = NULL;
}

static void pg_hass_on_rotate(page_t *p, int32_t steps)
{
    hass_data_t *d = p->data;
    if (d->in_control) {
        if (!mqtt_ha_is_connected() || !d->connected || d->generation != hass_cfg_generation()) return;
        motor_mode_t expected = hass_is_ac(d, d->focus) ? MOTOR_MODE_ADJUSTER : MOTOR_MODE_ON_OFF;
        if (!motor_is_ready() || motor_get_mode() != expected) return;
        if (hass_is_ac(d, d->focus)) {
            /* 空调: 电机档位即值, 界面实时跟随; MQTT 由 timer 结算后发布终值.
             * 快转瞬间端点制动尚未拉回, position 可短暂越界(15/-1/4),
             * 必须钳制 —— 否则 ac_temp 显示非法温度、ac_fan 越界索引
             * ac_fan_names[4] 数组 */
            int f = d->focus;
            int32_t pos = motor_get_position();
            if (d->ac_mode[f] == 0) {
                int t = 16 + pos;
                if (t < 16) t = 16;
                if (t > 30) t = 30;
                if (t != d->ac_temp[f]) {
                    d->ac_temp[f] = t;
                    hass_ctrl_visual(d);
                    d->last_move_tick = lv_tick_get();
                }
            } else {
                if (pos < 0) pos = 0;
                if (pos > 3) pos = 3;
                if (pos != d->ac_fan[f]) {
                    d->ac_fan[f] = pos;
                    hass_ctrl_visual(d);
                    d->last_move_tick = lv_tick_get();
                }
            }
        } else {
            /* 灯: 转动即控制开关 —— 顺时针=开, 逆时针=关 (电机两档, 位置即状态) */
            int32_t pos = motor_get_position();
            bool on = pos > 0;
            if (on != d->dev_on[d->focus]) hass_toggle_power(d, false);
        }
    } else {
        /* 无级循环: 按配置设备数循环 */
        d->focus = ((d->focus + steps) % d->num + d->num) % d->num;
        hass_set_focus(d, d->focus, (int)steps);
    }
}

/* 控制视图中快转是 LEFT/RIGHT 输入, 禁用甩动返回手势 */
static bool hass_flick_block(page_t *p)
{
    hass_data_t *d = p->data;
    return d->in_control;
}

static void pg_hass_on_back(page_t *p)
{
    hass_data_t *d = p->data;
    if (d->in_control) {
        hass_show_control(d, false);
    } else {
        pm_pop();
    }
}

static void pg_hass_on_resume(page_t *p)
{
    hass_data_t *d = p->data;
    if (d->in_control && hass_is_ac(d, d->focus)) {
        /* 空调: 温度/风速档位恢复 */
        hass_ac_motor_mode(d);
    } else if (d->in_control) {
        /* 灯: 恢复开/关两档, 档位对齐当前状态 */
        motor_set_mode_range(MOTOR_MODE_ON_OFF, 0, 1, d->dev_on[d->focus] ? 1 : 0);
    } else {
        motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
    }
    if (!d->in_control) {
        hass_set_focus(d, d->focus, 0);
    } else {
        hass_ctrl_visual(d);
    }
}

static void pg_hass_on_tick(page_t *p)
{
    hass_data_t *d = p->data;
    if (d->generation != hass_cfg_generation()) {
        if (!pm_busy() && pm_top() == p) pm_replace(PAGE_HASS);
        return;
    }
    sync_reports(d);
}

const page_ops_t pg_hass_ops = {
    .data_size = sizeof(hass_data_t),
    .create = pg_hass_create,
    .destroy = pg_hass_destroy,
    .on_rotate = pg_hass_on_rotate,
    .on_back = pg_hass_on_back,
    .on_tick = pg_hass_on_tick,
    .on_resume = pg_hass_on_resume,
    .flick_block = hass_flick_block,
};
