#include <stdio.h>
#include <stdlib.h>
#include "page_mgr.h"
#include "panel_icons.h"
#include "motor.h"
#include "blehid.h"

LV_FONT_DECLARE(lv_font_montserrat_26);
LV_FONT_DECLARE(lv_font_montserrat_48);
LV_FONT_DECLARE(lv_font_msyh_16);

#include "smartknob_ui.h"

/* ============================================================
 * S-Dial 电脑控制 (仿 X-Knob Surface Dial)
 * BLE HID 连接电脑, Windows 免驱。单击模式键循环四种本地模式:
 *   模式: 切歌 —— 旋转=下一首/上一首
 *   模式: 音量 (默认) —— 旋转=音量加减
 *   模式: 滚轮        —— 旋转=鼠标滚轮
 *   模式: 表盘        —— Windows 系统拨号盘 (Win10 1903+ 原生):
 *       旋转 = 系统语义(音量/滚动/媒体, 由 Windows 当前工具决定)
 *       长按中央 = 弹系统圆盘菜单, 短按中央 = 播放/暂停
 * 单击中央在音量/滚轮模式 = 播放/暂停; 上一首/下一首均有效。
 * 长按模式键 = 直接回到表盘模式。
 * ============================================================ */

typedef enum {
    PC_MODE_TRACK = 0,    /* 旋转=切歌 */
    PC_MODE_VOLUME,       /* 旋转=音量加减 */
    PC_MODE_SCROLL,       /* 旋转=鼠标滚轮 */
    PC_MODE_DIAL,         /* Surface Dial 原生 (Windows 系统拨号盘) */
    PC_MODE_COUNT,
} pc_mode_t;

typedef struct {
    pc_mode_t mode;
    lv_obj_t *label_ble;
    lv_obj_t *tip;
    lv_obj_t *btn_mode;
    lv_obj_t *label_mode;
    lv_obj_t *directions[2];
    int lit;
    lv_obj_t *btn_play;
    lv_obj_t *label_play;
    lv_obj_t *btn_prev;
    lv_obj_t *btn_next;
    int32_t pending_rot;      /* 尚未发送的累计旋转(限流保留量) */
    uint32_t last_send_tick;  /* 上次发送时刻(30ms 合批窗口) */
    lv_timer_t *flush_timer;  /* pending 补发定时器 */
    int ble_state;            /* 上次蓝牙状态: -1未知 0断开 1连接 */
    bool dial_held;           /* 表盘模式: 中央按钮已进入长按(dial button 已按下) */
} pc_data_t;

/* 模式标签(UTF-8) */
static const char *PC_MODE_LABELS[PC_MODE_COUNT] = {"切歌", "音量", "滚轮", "表盘"};

static void pc_mode_refresh(pc_data_t *d);

static pc_mode_t pc_mode_get(void)
{
    int32_t v = PC_MODE_TRACK;
    if (ui_nvs_load_i32("pcdial_mode2", &v) && v >= 0 && v < PC_MODE_COUNT) {
        return (pc_mode_t)v;
    }
    /* 迁移旧枚举 pcdial_mode (0=音量 1=滚轮 2=表盘) -> 新枚举偏移 +1 */
    if (ui_nvs_load_i32("pcdial_mode", &v) && v >= 0 && v <= 2) {
        return (pc_mode_t)(v + 1);
    }
    /* 兼容更旧键 pcdial_dial (0=媒体键, 1=表盘) */
    int32_t old = 0;
    if (ui_nvs_load_i32("pcdial_dial", &old) && old != 0) {
        return PC_MODE_DIAL;
    }
    return PC_MODE_VOLUME;
}

static void pc_mode_save(pc_mode_t mode)
{
    (void)ui_nvs_save_i32("pcdial_mode2", mode);
}

static void pc_ble_status_refresh(pc_data_t *d)
{
    bool conn = blehid_is_connected();
    int state = conn ? 1 : 0;
    if (d->ble_state == state) {
        return;
    }
    d->ble_state = state;
    lv_opa_t opacity = conn ? LV_OPA_COVER : LV_OPA_50;
    lv_obj_set_style_opa(d->btn_prev, opacity, 0);
    lv_obj_set_style_opa(d->btn_play, opacity, 0);
    lv_obj_set_style_opa(d->btn_next, opacity, 0);
    for (int i=0; i<2; ++i) lv_obj_set_style_opa(d->directions[i], opacity, 0);
    lv_label_set_text(d->tip, !conn ? "连接后可控制电脑" :
                      d->mode == PC_MODE_DIAL ? "长按播放键打开表盘" : "点模式名切换");
    if (!conn) {
        d->pending_rot = 0;
    }
    if (conn) {
        lv_label_set_text(d->label_ble, "蓝牙已连接");
        lv_obj_set_style_text_color(d->label_ble, lv_color_hex(XK_COLOR_GRAY), 0);
    } else {
        lv_label_set_text(d->label_ble, "蓝牙搜索 SmartKnob");
        lv_obj_set_style_text_color(d->label_ble, lv_color_hex(XK_COLOR_FAINT), 0);
    }
}

static void pc_mode_refresh(pc_data_t *d)
{
    static const char *const icons[][2] = {
        {LV_SYMBOL_PREV, LV_SYMBOL_NEXT}, {LV_SYMBOL_MINUS, LV_SYMBOL_PLUS},
        {LV_SYMBOL_UP, LV_SYMBOL_DOWN}, {LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT}
    };
    lv_label_set_text(d->label_mode, PC_MODE_LABELS[d->mode]);
    for (int i=0; i<2; ++i) {
        lv_label_set_text(d->directions[i], icons[d->mode][i]);
        lv_obj_set_style_text_color(d->directions[i], lv_color_hex(XK_COLOR_MEDIA), 0);
    }
    d->lit = 0;
    if (d->tip && d->ble_state == 1)
        lv_label_set_text(d->tip, d->mode == PC_MODE_DIAL ? "长按播放键打开表盘" : "点模式名切换");
}

/* 发送 pending 旋转量(30ms 合批窗口, 窗口内只允许一次发送)。
 * 窗口内的旋转累计在 pending_rot, 不丢弃, 由本函数或补发定时器完成。
 * 表盘: 报告是相对值, 一次携带全部积压。
 * 音量: consumer_send 内含 8ms 限速, 单次最多发 2 格。
 * 滚轮: 相对值一次携带多格。 */
static void pc_send_pending(pc_data_t *d)
{
    if (!blehid_is_connected()) {
        d->pending_rot = 0;
        return;
    }
    if (d->pending_rot == 0) {
        return;
    }
    uint32_t now = lv_tick_get();
    if (now - d->last_send_tick < 30) {
        return;   /* 窗口内延后, 不丢量 */
    }
    d->last_send_tick = now;
    int dir = d->pending_rot > 0 ? 1 : -1;
    if (d->lit != dir) {
        lv_obj_set_style_text_color(d->directions[dir > 0], lv_color_hex(XK_COLOR_TEXT), 0);
        lv_obj_set_style_text_color(d->directions[dir < 0], lv_color_hex(XK_COLOR_MEDIA), 0);
        d->lit = dir;
    }
    if (d->mode == PC_MODE_DIAL) {
        /* dial_rotate 内部限幅 ±36 格; 积压超过时分段发完, 不丢步 */
        while (d->pending_rot != 0) {
            int32_t chunk = d->pending_rot;
            if (chunk > 36) {
                chunk = 36;
            } else if (chunk < -36) {
                chunk = -36;
            }
            blehid_dial_rotate(chunk);
            d->pending_rot -= chunk;
        }
        return;
    }
    if (d->mode == PC_MODE_TRACK || d->mode == PC_MODE_VOLUME) {
        int n = d->pending_rot > 0 ? d->pending_rot : -d->pending_rot;
        if (n > 2) {
            n = 2;
        }
        uint16_t usage_pos = (d->mode == PC_MODE_TRACK) ? HID_CONSUMER_SCAN_NEXT
                                                        : HID_CONSUMER_VOLUME_UP;
        uint16_t usage_neg = (d->mode == PC_MODE_TRACK) ? HID_CONSUMER_SCAN_PREV
                                                        : HID_CONSUMER_VOLUME_DOWN;
        for (int i = 0; i < n; i++) {
            blehid_consumer_send(d->pending_rot > 0 ? usage_pos : usage_neg);
        }
        d->pending_rot += (d->pending_rot > 0) ? -n : n;
    } else {
        int32_t v = d->pending_rot;
        if (v > 20) {
            v = 20;
        } else if (v < -20) {
            v = -20;
        }
        /* HID wheel 正值=向上滚; 旋钮顺时针=向下滚, 取反对齐直觉 */
        blehid_mouse_scroll((int8_t)-v);
        d->pending_rot -= v;
    }
}

static void pc_flush_timer_cb(lv_timer_t *t)
{
    pc_data_t *d = lv_timer_get_user_data(t);
    pc_send_pending(d);
    if (d->lit && lv_tick_elaps(d->last_send_tick) >= 160) {
        lv_obj_set_style_text_color(d->directions[d->lit > 0], lv_color_hex(XK_COLOR_MEDIA), 0);
        d->lit = 0;
    }
}

static void pc_apply_rotate(pc_data_t *d, int32_t steps)
{
    if (!blehid_is_connected()) {
        return;
    }
    d->pending_rot += steps;
    pc_send_pending(d);
}

/* 两侧符号是一步快捷键。只有中间文字区负责模式切换。 */
static void pc_direction_cb(lv_event_t *e)
{
    pc_data_t *d = lv_event_get_user_data(e);
    if (pm_busy() || !blehid_is_connected()) return;
    int dir = lv_event_get_current_target(e) == d->directions[1] ? 1 : -1;
    pc_apply_rotate(d, dir);
    pm_shake();
}

/* 删除对象时也会广播事件，回调只处理交互事件。 */

static void pc_select_mode(pc_data_t *d, pc_mode_t next)
{
    d->pending_rot = 0;
    if (d->mode != next) {
        d->mode = next;
        pc_mode_save(next);
        pc_mode_refresh(d);
    }
    pm_shake();
}

static void pg_pcdial_on_click(page_t *p, bool held)
{
    pc_data_t *d = p->data;
    if (held) {
        pc_select_mode(d, (d->mode + 1) % PC_MODE_COUNT);
    } else if (blehid_is_connected()) {
        blehid_consumer_send(HID_CONSUMER_PLAY_PAUSE);
        pm_shake();
    } else {
        pc_ble_status_refresh(d);
    }
}

/* 触屏模式键与旋钮长按共用切换逻辑，长按触屏模式键直达表盘。 */
static void pc_mode_btn_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_LONG_PRESSED && code != LV_EVENT_SHORT_CLICKED) return;
    page_t *p = lv_obj_get_user_data(lv_event_get_current_target(e));
    pc_data_t *d = p->data;
    pc_select_mode(d, code == LV_EVENT_LONG_PRESSED ? PC_MODE_DIAL : (d->mode + 1) % PC_MODE_COUNT);
}

/* 中央按钮:
 * 表盘模式: 长按按住 = dial button down -> Windows 弹系统圆盘菜单;
 *           短按 = 播放/暂停 (Windows 对无上下文的 dial click 无默认动作,
 *           直接补发媒体键, 两类功能都保留)。
 * 音量/滚轮模式: 单击 = 播放/暂停 */
static void pc_play_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_DELETE) {
        return;
    }
    lv_obj_t *obj = lv_event_get_current_target(e);
    page_t *p = (page_t *)lv_obj_get_user_data(obj);
    pc_data_t *d = p->data;
    if (d->mode == PC_MODE_DIAL) {
        if (code == LV_EVENT_LONG_PRESSED) {
            d->dial_held = true;
            blehid_dial_button(true);
        } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST ||
                   (code == LV_EVENT_INDEV_RESET && d->dial_held)) {
            blehid_dial_button(false);
            bool held = d->dial_held;
            d->dial_held = false;
            if (!held && code == LV_EVENT_RELEASED && blehid_is_connected()) {
                blehid_consumer_send(HID_CONSUMER_PLAY_PAUSE);
                pm_shake();
            }
        }
    } else if (code == LV_EVENT_SHORT_CLICKED) {
        if (blehid_is_connected()) {
            blehid_consumer_send(HID_CONSUMER_PLAY_PAUSE);
            pm_shake();
        }
    }
}

static void pc_prev_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) {
        return;
    }
    if (blehid_is_connected()) {
        blehid_consumer_send(HID_CONSUMER_SCAN_PREV);
        pm_shake();
    }
}

static void pc_next_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) {
        return;
    }
    if (blehid_is_connected()) {
        blehid_consumer_send(HID_CONSUMER_SCAN_NEXT);
        pm_shake();
    }
}

static lv_obj_t *pc_button_create(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                                  lv_coord_t w, lv_coord_t h, const char *text,
                                  lv_event_cb_t cb, page_t *p)
{
    lv_obj_t *btn = lv_obj_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_style_bg_color(btn, lv_color_hex(XK_COLOR_PANEL), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, 21, 0);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(btn, ui_tint(XK_COLOR_MEDIA, LV_OPA_30), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(btn, lv_color_hex(XK_COLOR_BORDER), 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(btn, p);
    /* LV_EVENT_ALL: 长按与单击在同一回调内分流; DELETE 事件由回调内拦截 */
    lv_obj_add_event_cb(btn, cb, LV_EVENT_ALL, NULL);

    lv_obj_t *label = lv_label_create(btn);
    lv_obj_set_style_text_color(label, lv_color_hex(XK_COLOR_TEXT), 0);
    lv_obj_set_style_text_font(label, &lv_font_msyh_16, 0);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return btn;
}

static void pg_pcdial_create(page_t *p)
{
    pc_data_t *d = p->data;
    d->mode = pc_mode_get();
    d->ble_state = -1;
    p->title = "S-Dial";

    d->label_ble = lv_label_create(p->root);
    lv_obj_set_style_text_font(d->label_ble, &lv_font_msyh_16, 0);
    lv_obj_align(d->label_ble, LV_ALIGN_TOP_MID, 0, 30);

    /* 模式区两侧标注逆/顺转含义，短暂高亮实际发送方向，不推测电脑音量。 */
    d->btn_mode = pc_button_create(p->root, 12, 60, 216, 68, "", pc_mode_btn_cb, p);
    lv_obj_set_style_bg_color(d->btn_mode, ui_tint(XK_COLOR_MEDIA, LV_OPA_20), 0);
    d->label_mode = lv_obj_get_child(d->btn_mode, 0);
    lv_obj_set_style_text_font(d->label_mode, &sk_title, 0);
    d->directions[0] = ui_text(d->btn_mode, &lv_font_montserrat_26, XK_COLOR_MEDIA, "", LV_ALIGN_LEFT_MID, 18, 0);
    d->directions[1] = ui_text(d->btn_mode, &lv_font_montserrat_26, XK_COLOR_MEDIA, "", LV_ALIGN_RIGHT_MID, -18, 0);
    for (int i=0; i<2; ++i) {
        lv_obj_add_flag(d->directions[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(d->directions[i], 14);
        lv_obj_add_event_cb(d->directions[i], pc_direction_cb, LV_EVENT_SHORT_CLICKED, d);
    }
    pc_mode_refresh(d);

    d->btn_prev = pc_button_create(p->root, 10, 155, 58, 60, LV_SYMBOL_PREV, pc_prev_cb, p);
    d->btn_next = pc_button_create(p->root, 172, 155, 58, 60, LV_SYMBOL_NEXT, pc_next_cb, p);
    d->btn_play = pc_button_create(p->root, 78, 143, 84, 84, LV_SYMBOL_PLAY LV_SYMBOL_PAUSE, pc_play_cb, p);
    lv_obj_set_style_text_font(lv_obj_get_child(d->btn_prev, 0), &lv_font_montserrat_26, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(d->btn_next, 0), &lv_font_montserrat_26, 0);
    lv_obj_set_style_radius(d->btn_play, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(d->btn_play, lv_color_hex(XK_COLOR_MEDIA), 0);
    lv_obj_set_style_bg_color(d->btn_play, lv_color_hex(XK_COLOR_TEXT), LV_STATE_PRESSED);
    d->label_play = lv_obj_get_child(d->btn_play, 0);
    lv_obj_set_style_text_font(d->label_play, &lv_font_montserrat_26, 0);
    lv_obj_set_style_text_letter_space(d->label_play, 3, 0);
    lv_obj_set_style_text_color(d->label_play, lv_color_hex(XK_COLOR_BG), 0);

    d->tip = ui_text(p->root, &lv_font_msyh_16, XK_COLOR_FAINT, "", LV_ALIGN_TOP_MID, 0, 235);
    pc_ble_status_refresh(d);
    lv_obj_t *hint = lv_label_create(p->root);
    lv_obj_set_style_text_color(hint, lv_color_hex(XK_COLOR_GRAY), 0);
    lv_obj_set_style_text_font(hint, &lv_font_msyh_16, 0);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
#if CONFIG_KNOB_PRESS_ENABLE
    lv_label_set_text(hint, "短按播放/暂停 · 长按切模式\n快速逆转 10 格返回");
#else
    lv_label_set_text(hint, "点按模式切换 · 快速逆转返回");
#endif
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -7);

    lv_obj_remove_flag(p->root, LV_OBJ_FLAG_SCROLLABLE);
    /* 棘轮手感: 旋转一格一咔哒(齿轮感), 一格=一次音量/滚轮动作 */
    motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);

    /* 媒体键模式 pending 旋转补发(30ms 周期, pending=0 时开销仅一次函数调用) */
    d->flush_timer = lv_timer_create(pc_flush_timer_cb, 30, d);
}

static void pg_pcdial_destroy(page_t *p)
{
    pc_data_t *d = p->data;
    if (d) {
        if (d->dial_held) blehid_dial_button(false);
        if (d->flush_timer) {
            lv_timer_del(d->flush_timer);
        }
        free(d);
    }
    p->data = NULL;
}

static void pg_pcdial_on_rotate(page_t *p, int32_t steps)
{
    if (!p->data) {
        return;
    }
    pc_apply_rotate((pc_data_t *)p->data, steps);
}

static void pg_pcdial_on_back(page_t *p)
{
    pc_data_t *d = p->data;
    d->pending_rot = 0;   /* 退场动画时不再补发媒体指令 */
    pm_pop();
}

static void pg_pcdial_on_tick(page_t *p)
{
    if (!p->data) {
        return;
    }
    pc_ble_status_refresh((pc_data_t *)p->data);
}

static void pg_pcdial_on_resume(page_t *p)
{
    (void)p;
    /* 从子页面/工厂测试返回后重新声明本页手感(幂等) */
    motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
}

/* 触摸手势(LVGL 原生 GESTURE 事件, 由 smartknob_ui 路由):
 * 横滑=音量加减, 竖滑=鼠标滚轮 */
void pg_pcdial_gesture(lv_dir_t dir)
{
    if (!blehid_is_connected()) {
        return;
    }
    /* 节流: 手势连发时限制发送频率 */
    static uint32_t last_gesture_tick = 0;
    uint32_t now = lv_tick_get();
    if (now - last_gesture_tick < 150) {
        return;
    }
    last_gesture_tick = now;

    switch (dir) {
    case LV_DIR_RIGHT:
        blehid_consumer_send(HID_CONSUMER_VOLUME_UP);
        pm_shake();
        break;
    case LV_DIR_LEFT:
        blehid_consumer_send(HID_CONSUMER_VOLUME_DOWN);
        pm_shake();
        break;
    case LV_DIR_TOP:
        blehid_mouse_scroll(2);
        break;
    case LV_DIR_BOTTOM:
        blehid_mouse_scroll(-2);
        break;
    default:
        break;
    }
}

const page_ops_t pg_pcdial_ops = {
    .data_size = sizeof(pc_data_t),
    .create = pg_pcdial_create,
    .destroy = pg_pcdial_destroy,
    .on_rotate = pg_pcdial_on_rotate,
    .on_click = pg_pcdial_on_click,
    .on_back = pg_pcdial_on_back,
    .on_resume = pg_pcdial_on_resume,
    .on_tick = pg_pcdial_on_tick,
};
