#include <stdio.h>
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_app_desc.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "lvgl.h"
#include "display.h"
#include "smartknob_ui.h"
#include "page_mgr.h"
#include "panel_icons.h"
#include "mqtt.h"
#include "motor.h"
#include "wifi.h"
#include "input.h"
#include "app_state.h"
#include "blehid.h"

static const char *TAG = "smartknob_ui";

LV_FONT_DECLARE(lv_font_montserrat_14);
LV_FONT_DECLARE(lv_font_montserrat_26);
LV_FONT_DECLARE(lv_font_montserrat_48);
LV_FONT_DECLARE(lv_font_msyh_16);

lv_obj_t *ui_text(lv_obj_t *parent, const lv_font_t *font, uint32_t color,
                  const char *text, lv_align_t align, int x, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    lv_obj_align(l, align, x, y);
    return l;
}

lv_obj_t *ui_block(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t color)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, radius, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    return b;
}

lv_obj_t *ui_list_create(lv_obj_t *root, const char *hint)
{
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *footer = lv_label_create(root);
    lv_obj_set_style_text_font(footer, &lv_font_msyh_16, 0);
    lv_obj_set_style_text_color(footer, lv_color_hex(XK_COLOR_GRAY), 0);
    lv_label_set_text(footer, hint);
    lv_obj_align(footer, LV_ALIGN_BOTTOM_MID, 0, -5);

    lv_obj_t *list = lv_obj_create(root);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 240, 3 * UI_ROW_H);
    lv_obj_center(list);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(list, LV_SCROLL_SNAP_CENTER);
    return list;
}

static uint32_t page_accent(page_id_t section)
{
    switch (section) {
    case PAGE_PCDIAL:
    case PAGE_PLAYGROUND:
        return XK_COLOR_MEDIA;
    case PAGE_HASS:
    case PAGE_ENV:
        return XK_COLOR_HOME;
    default:
        return XK_COLOR_SYSTEM;
    }
}

lv_obj_t *ui_row_content(lv_obj_t *row, page_id_t section, const char *symbol, const char *title, const char *detail)
{
    /* 图标和标题随选中状态展开。保持行距不变，避免触摸滚动重算目标。 */
    bool device = !strcmp(symbol, SK_AC) || !strcmp(symbol, SK_BULB);
    uint32_t accent = page_accent(section);
    lv_obj_t *face = ui_block(row, 0, 0, 220, UI_ROW_H, 20, XK_COLOR_PANEL);
    lv_obj_set_style_bg_color(face, ui_tint(accent, LV_OPA_20), LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(face, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(face, LV_OPA_COVER, LV_STATE_CHECKED);
    lv_obj_set_style_border_width(face, 1, 0);
    lv_obj_set_style_border_color(face, ui_tint(accent, LV_OPA_40), 0);
    lv_obj_set_style_border_opa(face, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(face, LV_OPA_COVER, LV_STATE_CHECKED);

    lv_obj_t *icon = ui_text(face, &sk_icon_30, XK_COLOR_FAINT, symbol, LV_ALIGN_LEFT_MID, 11, 0);
    lv_obj_set_size(icon, 52, 52);
    lv_obj_set_style_pad_top(icon, 11, 0);
    lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(icon, lv_color_mix(lv_color_hex(accent), lv_color_hex(XK_COLOR_FAINT), LV_OPA_30), 0);
    lv_obj_set_style_bg_color(icon, lv_color_hex(accent), 0);
    lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, LV_STATE_CHECKED);
    lv_obj_set_style_text_color(icon, lv_color_hex(XK_COLOR_BG), LV_STATE_CHECKED);
    lv_obj_set_style_radius(icon, 16, 0);

    lv_obj_t *name = ui_text(face, &lv_font_msyh_16, XK_COLOR_GRAY, title, LV_ALIGN_LEFT_MID, 74, device ? -12 : 0);
    lv_obj_set_size(name, 122, 22);
    lv_label_set_long_mode(name, device ? LV_LABEL_LONG_SCROLL : LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(name, lv_color_hex(XK_COLOR_TEXT), LV_STATE_CHECKED);
    if (!device) {
        lv_obj_set_style_text_font(name, &sk_title, LV_STATE_CHECKED);
        lv_obj_set_style_height(name, 28, LV_STATE_CHECKED);
        lv_obj_set_style_y(name, -13, LV_STATE_CHECKED);
    }
    lv_obj_t *info = ui_text(face, &lv_font_msyh_16, XK_COLOR_FAINT, detail, LV_ALIGN_LEFT_MID, 74, 14);
    lv_obj_set_size(info, 140, 22);
    lv_label_set_long_mode(info, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(info, lv_color_hex(XK_COLOR_GRAY), LV_STATE_CHECKED);
    if (!device) lv_obj_set_style_text_opa(info, LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_opa(info, LV_OPA_COVER, LV_STATE_CHECKED);
    lv_obj_t *arrow = ui_text(face, &lv_font_montserrat_14, XK_COLOR_GRAY,
                              LV_SYMBOL_RIGHT, LV_ALIGN_RIGHT_MID, -12, -12);
    lv_obj_set_style_text_opa(arrow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_opa(arrow, LV_OPA_COVER, LV_STATE_CHECKED);
    return info;
}

void ui_row_focus(lv_obj_t *row, bool focused)
{
    lv_obj_t *face = lv_obj_get_child(row, 0);
    if (lv_obj_has_state(face, LV_STATE_CHECKED) == focused) return;
    lv_obj_set_state(face, LV_STATE_CHECKED, focused);
    for (uint32_t i = 0; i < lv_obj_get_child_count(face); ++i)
        lv_obj_set_state(lv_obj_get_child(face, i), LV_STATE_CHECKED, focused);
}

/* ---------------- page table ---------------- */

extern const page_ops_t pg_startup_ops;
extern const page_ops_t pg_menu_ops;
extern const page_ops_t pg_pcdial_ops;
extern const page_ops_t pg_playground_ops;
extern const page_ops_t pg_hass_ops;
extern const page_ops_t pg_env_ops;
extern const page_ops_t pg_setting_ops;
extern const page_ops_t pg_sysinfo_ops;
extern const page_ops_t pg_factory_ops;
extern const page_ops_t pg_apcfg_ops;
extern const page_ops_t pg_tcal_ops;

static const page_ops_t *const page_ops_table[PAGE_COUNT] = {
    [PAGE_STARTUP]    = &pg_startup_ops,
    [PAGE_MENU]       = &pg_menu_ops,
    [PAGE_PCDIAL]     = &pg_pcdial_ops,
    [PAGE_PLAYGROUND] = &pg_playground_ops,
    [PAGE_HASS]       = &pg_hass_ops,
    [PAGE_ENV]        = &pg_env_ops,
    [PAGE_SETTING]    = &pg_setting_ops,
    [PAGE_SYSINFO]    = &pg_sysinfo_ops,
    [PAGE_FACTORY]    = &pg_factory_ops,
    [PAGE_APCFG]      = &pg_apcfg_ops,
    [PAGE_TCAL]       = &pg_tcal_ops,
};

/* ---------------- page stack ---------------- */

#define PM_MAX_DEPTH 8
static page_t *pm_stack[PM_MAX_DEPTH];
static int pm_stack_depth = 0;
static bool pm_animating = false;
static page_t *s_pop_retry;
static lv_obj_t *pm_screen = NULL;
static unsigned s_ccw_acc;
static bool s_click_pending;

static void reset_page_input(void)
{
    s_ccw_acc = 0;
    s_click_pending = false;
    knob_input_reset();
}

/* 转场中页面仍可命中，顶层先接管触摸，避免点到滑入/滑出的按钮。 */
static void set_transition(bool active)
{
    pm_animating = active;
    lv_obj_update_flag(lv_layer_top(), LV_OBJ_FLAG_CLICKABLE, active);
    lv_indev_t *touch = lv_indev_get_next(NULL);
    if (touch && lv_indev_get_state(touch) == LV_INDEV_STATE_PRESSED) {
        lv_indev_reset(touch, NULL);
        lv_indev_wait_release(touch);
    }
    reset_page_input();
}

/* 状态栏部件 */
static lv_obj_t *sb_back_btn;
static lv_obj_t *sb_title;
static lv_obj_t *sb_wifi;
static lv_obj_t *sb_ble;
static lv_obj_t *sb_mqtt;
static lv_obj_t *sb_time;

static void status_bar_update(void);
static void page_gesture_cb(lv_event_t *e);
static void gesture_bubble_install(lv_obj_t *obj);

bool pm_busy(void)
{
    return pm_animating;
}

int pm_depth(void)
{
    return pm_stack_depth;
}

page_t *pm_top(void)
{
    return pm_stack_depth > 0 ? pm_stack[pm_stack_depth - 1] : NULL;
}

void pm_shake(void)
{
#if CONFIG_MOTOR_ENABLE
    motor_shake(1, 15);   /* 轻磕: (2,25) 实测过猛 */
#endif
}

static void anim_opa_cb(void *obj, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)obj, v, 0);
}

static void anim_x_cb(void *obj, int32_t v)
{
    lv_obj_set_x((lv_obj_t *)obj, v);
}

/* ---------------- 数值过渡动画 (纯交叉淡化, X-Knob lv_label_anim_effect 思路) ----------------
 * 文本变化时: 旧文本作为"幽灵"子标签原位淡出, 新文本在下层显露。
 * 幽灵标签【永不删除、复用】: anim ready 回调里删除对象(其上还有
 * 动画在跑)会破坏 LVGL 动画链表 -> 堆损坏 (实测: 状态栏时钟每分钟
 * 滚动一次, 一分钟后随机堆崩溃)。淡出后幽灵 opa=0 隐身, 下次滚动
 * 改文本重新淡出即可; 随宿主标签销毁, 无泄漏。
 * 不做位移 —— 数字宽度变化引起的布局跳动已通过固定宽度标签消除。 */
void ui_label_roll(lv_obj_t *label, const char *text)
{
    if (!label || !text) {
        return;
    }
    const char *old = lv_label_get_text(label);
    if (old && strcmp(old, text) == 0) {
        return;
    }

    lv_obj_t *ghost = (lv_obj_t *)lv_obj_get_user_data(label);
    if (ghost == NULL) {
        ghost = lv_label_create(label);
        lv_obj_set_pos(ghost, 0, 0);
        /* 复刻主标签的宽度/对齐, 新旧文本完全重合 */
        int32_t cw = lv_obj_get_content_width(label);
        if (cw > 0) {
            lv_obj_set_width(ghost, cw);
        }
        lv_obj_set_style_text_align(ghost, lv_obj_get_style_text_align(label, 0), 0);
        lv_obj_set_user_data(label, ghost);
    }
    lv_label_set_text(ghost, old ? old : "");
    lv_obj_set_style_text_color(ghost, lv_obj_get_style_text_color(label, 0), 0);
    lv_obj_set_style_text_font(ghost, lv_obj_get_style_text_font(label, 0), 0);
    lv_obj_set_style_opa(ghost, LV_OPA_COVER, 0);

    /* 旧文本原位淡出, 显露下层新文本 (同 var+cb 重复动画自动替换) */
    lv_anim_t b;
    lv_anim_init(&b);
    lv_anim_set_var(&b, ghost);
    lv_anim_set_exec_cb(&b, anim_opa_cb);
    lv_anim_set_values(&b, LV_OPA_COVER, 0);
    lv_anim_set_duration(&b, 220);
    lv_anim_set_path_cb(&b, lv_anim_path_ease_out);
    lv_anim_start(&b);

    lv_label_set_text(label, text);
}

static void pm_delete_page(page_t *p)
{
    if (!p) {
        return;
    }
    /* 先删对象树再释放数据: lv_obj_delete 会向子树广播 LV_EVENT_DELETE,
     * 此时页面数据必须仍然有效 —— 所有页面回调都不得在 DELETE 事件中
     * 执行业务操作, 但可以安全读取 user_data/p->data (CUR-003 缓解:
     * 原顺序先 destroy 后删树, DELETE 期间数据已失效, 曾致 S-Dial
     * 按住按钮退出页面时崩溃)。已核对全部 11 个页面 destroy 均不访问
     * p->root, 本顺序安全。 */
    if (p->root) {
        lv_obj_delete(p->root);
        p->root = NULL;
    }
    if (p->ops->destroy) {
        p->ops->destroy(p);
    }
    free(p);
}

static void pm_anim_done(lv_anim_t *a)
{
    /* 转场结束时也清除尚在去抖的按压，按住跨页不能触发返回。 */
    set_transition(false);
}

static void pm_old_parallax_done(lv_anim_t *a)
{
    /* 视差页滑出后回位(被新页覆盖时不可见) */
    lv_obj_set_x((lv_obj_t *)a->var, 0);
}

static void pm_pop_finish_cb(void *arg)
{
    page_t *p = (page_t *)arg;
    pm_delete_page(p);

    /* 恢复新栈顶页面的可见状态(如电机手感模式), 并同步旋钮基准 */
    page_t *top = pm_top();
    if (top && top->ops->on_resume) {
        top->ops->on_resume(top);
    }
    set_transition(false);
}

static void pm_pop_anim_done(lv_anim_t *a)
{
    page_t *p = (page_t *)a->user_data;
    /* CUR-003 彻底修复: 动画 ready 回调里不再直接删除页面对象 ——
     * 摘到下一拍(lv_async_call)执行, 回调返回时 pop 动画的链表/内存
     * 已完全处理完, 与 ui_label_roll 幽灵标签的历史堆损坏教训同源 */
    if (lv_async_call(pm_pop_finish_cb, p) != LV_RESULT_OK) {
        /* 内存不足时借用已有的 LVGL 定时器，避免留在转场状态。 */
        s_pop_retry = p;
    }
}

static page_t *pm_create_page(page_id_t id)
{
    page_t *p = calloc(1, sizeof(page_t));
    if (!p) {
        return NULL;
    }
    p->id = id;
    p->ops = page_ops_table[id];
    if (p->ops->data_size) {
        p->data = calloc(1, p->ops->data_size);
        if (!p->data) {
            ESP_LOGE(TAG, "no memory for page %d", id);
            free(p);
            return NULL;
        }
    }
    p->root = lv_obj_create(pm_screen);
    if (!p->root) {
        free(p->data);
        free(p);
        return NULL;
    }
    lv_obj_remove_style_all(p->root);
    lv_obj_set_size(p->root, 240, 320);
    lv_obj_set_pos(p->root, 0, 0);
    lv_obj_set_style_bg_color(p->root, lv_color_hex(XK_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(p->root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(p->root, 0, 0);
    lv_obj_set_style_pad_all(p->root, 0, 0);
    if (p->ops->create) {
        p->ops->create(p);
    }
    /* LVGL 9 默认让有父对象的控件继续传递手势。根容器必须接住它。 */
    lv_obj_remove_flag(p->root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(p->root, page_gesture_cb, LV_EVENT_GESTURE, NULL);
    gesture_bubble_install(p->root);
    return p;
}

static void pm_show_page(page_id_t id, bool replace)
{
    if (pm_animating || id < 0 || id >= PAGE_COUNT || (!replace && pm_stack_depth >= PM_MAX_DEPTH)) {
        return;
    }
    page_t *p = pm_create_page(id);
    if (!p) return;
    /* 仅在新页已建好后才销毁旧页。 */
    if (replace && pm_stack_depth > 0) {
        page_t *removed = pm_stack[--pm_stack_depth];
        pm_stack[pm_stack_depth] = NULL;
        pm_delete_page(removed);
    }
    page_t *old = pm_top();
    pm_stack[pm_stack_depth++] = p;

    /* 视差转场: 新页自右滑入, 旧页向左滑动 1/4 屏宽作纵深
     * (240ms: 更干脆, 全程约 15 帧 60fps, 更不易察觉丢帧) */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, p->root);
    lv_anim_set_values(&a, 240, 0);
    lv_anim_set_time(&a, 240);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, anim_x_cb);
    lv_anim_start(&a);

    lv_anim_t a2;
    lv_anim_init(&a2);
    lv_anim_set_var(&a2, p->root);
    lv_anim_set_values(&a2, 0, LV_OPA_COVER);
    lv_anim_set_time(&a2, 240);
    lv_anim_set_path_cb(&a2, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a2, anim_opa_cb);
    lv_anim_set_ready_cb(&a2, pm_anim_done);
    lv_anim_start(&a2);

    if (old) {
        lv_anim_t a3;
        lv_anim_init(&a3);
        lv_anim_set_var(&a3, old->root);
        lv_anim_set_values(&a3, 0, -60);
        lv_anim_set_time(&a3, 240);
        lv_anim_set_path_cb(&a3, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a3, anim_x_cb);
        lv_anim_set_ready_cb(&a3, pm_old_parallax_done);
        lv_anim_start(&a3);
    }

    set_transition(true);
    status_bar_update();
    ESP_LOGI(TAG, "push page %d (depth %d)", id, pm_stack_depth);
}

void pm_push(page_id_t id)
{
    pm_show_page(id, false);
}

void pm_replace(page_id_t id)
{
    pm_show_page(id, true);
}

void pm_pop(void)
{
    if (pm_animating || pm_stack_depth <= 1) {
        return;
    }
    page_t *p = pm_stack[pm_stack_depth - 1];
    pm_stack_depth--;
    pm_stack[pm_stack_depth] = NULL;
    page_t *under = pm_stack_depth > 0 ? pm_stack[pm_stack_depth - 1] : NULL;

    /* 视差转场(反向): 顶页滑出, 下层页从 -60 滑回原位 */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, p->root);
    lv_anim_set_values(&a, 0, 240);
    lv_anim_set_time(&a, 200);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, anim_x_cb);
    lv_anim_set_user_data(&a, p);
    lv_anim_start(&a);

    lv_anim_t a2;
    lv_anim_init(&a2);
    lv_anim_set_var(&a2, p->root);
    lv_anim_set_values(&a2, LV_OPA_COVER, 0);
    lv_anim_set_time(&a2, 200);
    lv_anim_set_path_cb(&a2, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a2, anim_opa_cb);
    lv_anim_set_ready_cb(&a2, pm_pop_anim_done);
    lv_anim_set_user_data(&a2, p);
    lv_anim_start(&a2);

    if (under) {
        lv_anim_t a3;
        lv_anim_init(&a3);
        lv_anim_set_var(&a3, under->root);
        lv_anim_set_values(&a3, -60, 0);
        lv_anim_set_time(&a3, 200);
        lv_anim_set_path_cb(&a3, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a3, anim_x_cb);
        lv_anim_start(&a3);
    }

    set_transition(true);
    status_bar_update();
    ESP_LOGI(TAG, "pop page (depth %d)", pm_stack_depth);
}

/* ---------------- status bar ---------------- */

static void status_bar_update(void)
{
    time_t now = time(NULL);
    struct tm ti;
    localtime_r(&now, &ti);
    char buf[24];
    if (ti.tm_year > 120) {
        snprintf(buf, sizeof(buf), "%02d:%02d", ti.tm_hour, ti.tm_min);
    } else {
        snprintf(buf, sizeof(buf), "--:--");
    }
    ui_label_roll(sb_time, buf);   /* 分钟变化时数字滚动 */

    bool w = wifi_is_connected();
    bool m = mqtt_ha_is_connected();
    bool b = blehid_is_connected();
    /* 连接图标统一白色，未连接灰色，已配置的 MQTT 异常标红。 */
    lv_obj_set_style_text_color(sb_wifi, lv_color_hex(w ? XK_COLOR_TEXT : XK_COLOR_FAINT), 0);
    lv_obj_set_style_text_color(sb_mqtt,
        lv_color_hex(m ? XK_COLOR_TEXT : (mqtt_ha_is_configured() ? XK_COLOR_ALERT : XK_COLOR_FAINT)), 0);
    lv_obj_set_style_text_color(sb_ble, lv_color_hex(b ? XK_COLOR_TEXT : XK_COLOR_FAINT), 0);

    /* 返回按钮: 仅当页面栈深度 >1 时显示 */
    bool show_back = pm_stack_depth > 1;
    lv_obj_set_style_opa(sb_back_btn, show_back ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(sb_back_btn, LV_OBJ_FLAG_CLICKABLE);
    if (show_back) {
        lv_obj_add_flag(sb_back_btn, LV_OBJ_FLAG_CLICKABLE);
    }

    /* 标题 */
    page_t *top = pm_top();
    if (show_back && top)
        lv_obj_set_style_text_color(sb_back_btn, lv_color_hex(page_accent(top->id)), 0);
    const char *t = (top && top->title) ? top->title : "";
    /* 纯英文标题用 14 号(更小更精致), 中文标题用 16 号中文字库 */
    bool ascii = true;
    for (const char *c = t; *c; c++) {
        if ((unsigned char)*c > 127) { ascii = false; break; }
    }
    lv_obj_set_style_text_font(sb_title,
        ascii ? &lv_font_montserrat_14 : &lv_font_msyh_16, 0);
    if (lv_obj_get_style_x(sb_title, 0) != (show_back ? 26 : 10))
        lv_obj_set_x(sb_title, show_back ? 26 : 10);
    if (strcmp(lv_label_get_text(sb_title), t)) lv_label_set_text(sb_title, t);
}

/* 各入口共用页面语义。编辑/控制/触摸测试先退出子视图，不能直接 pop。 */
static void page_back(void)
{
    if (pm_busy() || pm_depth() <= 1) {
        return;
    }
    page_t *top = pm_top();
    if (!top || !top->ops->on_back || top->ops == &pg_tcal_ops) {
        return;
    }
    top->ops->on_back(top);
    if (!pm_busy()) {
        reset_page_input();   /* 留在本页时也要清掉旋转和待处理的按压 */
    }
    pm_shake();
}

static void sb_back_cb(lv_event_t *e)
{
    page_back();
}

static void status_bar_create(void)
{
    lv_obj_t *top = lv_layer_top();

    lv_obj_t *bar = lv_obj_create(top);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, 240, 24);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(XK_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bar, 0, 0);

    sb_back_btn = lv_label_create(bar);
    lv_obj_set_style_text_color(sb_back_btn, lv_color_hex(XK_COLOR_SYSTEM), 0);
    lv_obj_set_style_text_font(sb_back_btn, &lv_font_montserrat_14, 0);
    lv_label_set_text(sb_back_btn, LV_SYMBOL_LEFT);
    lv_obj_align(sb_back_btn, LV_ALIGN_LEFT_MID, 9, 0);
    lv_obj_set_ext_click_area(sb_back_btn, 25);   /* 14px 符号太小, 大幅扩大触摸热区 */
    lv_obj_add_event_cb(sb_back_btn, sb_back_cb, LV_EVENT_CLICKED, NULL);

    sb_title = lv_label_create(bar);
    lv_obj_set_style_text_color(sb_title, lv_color_hex(XK_COLOR_TEXT), 0);
    lv_obj_set_style_text_font(sb_title, &lv_font_msyh_16, 0);
    lv_label_set_text(sb_title, "");
    /* 左对齐+限宽: 避免长标题(如 SmartKnob)与右侧图标重叠 */
    lv_obj_set_width(sb_title, 92);
    lv_label_set_long_mode(sb_title, LV_LABEL_LONG_DOT);
    lv_obj_align(sb_title, LV_ALIGN_LEFT_MID, 26, 0);

    /* 右侧三图标: 等宽格子 + 统一间距的 flex 容器。
     * 原先各自固定右偏移(-90/-66/-44), 但 WiFi 符号比其它宽,
     * 视觉间距忽大忽小; 现在每格 18px 居中、间距 4px, 完全均匀 */
    lv_obj_t *icons = lv_obj_create(bar);
    lv_obj_remove_style_all(icons);
    lv_obj_set_size(icons, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(icons, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(icons, 4, 0);
    lv_obj_align(icons, LV_ALIGN_RIGHT_MID, -53, 0);

    sb_wifi = lv_label_create(icons);
    lv_obj_set_style_text_color(sb_wifi, lv_color_hex(XK_COLOR_FAINT), 0);
    lv_obj_set_style_text_font(sb_wifi, &lv_font_montserrat_14, 0);
    lv_label_set_text(sb_wifi, LV_SYMBOL_WIFI);
    lv_obj_set_width(sb_wifi, 18);
    lv_obj_set_style_text_align(sb_wifi, LV_TEXT_ALIGN_CENTER, 0);

    sb_ble = lv_label_create(icons);
    lv_obj_set_style_text_color(sb_ble, lv_color_hex(XK_COLOR_FAINT), 0);
    lv_obj_set_style_text_font(sb_ble, &lv_font_montserrat_14, 0);
    lv_label_set_text(sb_ble, LV_SYMBOL_BLUETOOTH);
    lv_obj_set_width(sb_ble, 18);
    lv_obj_set_style_text_align(sb_ble, LV_TEXT_ALIGN_CENTER, 0);

    sb_mqtt = lv_label_create(icons);
    lv_obj_set_style_text_color(sb_mqtt, lv_color_hex(XK_COLOR_FAINT), 0);
    lv_obj_set_style_text_font(sb_mqtt, &lv_font_montserrat_14, 0);
    lv_label_set_text(sb_mqtt, LV_SYMBOL_UPLOAD);
    lv_obj_set_width(sb_mqtt, 18);
    lv_obj_set_style_text_align(sb_mqtt, LV_TEXT_ALIGN_CENTER, 0);

    sb_time = lv_label_create(bar);
    lv_obj_set_style_text_color(sb_time, lv_color_hex(XK_COLOR_TEXT), 0);
    lv_obj_set_style_text_font(sb_time, &lv_font_montserrat_14, 0);
    lv_label_set_text(sb_time, "--:--");
    /* 固定宽度+居中: 数字滚动动画时新旧文本完全重合, 位数变化不位移 */
    lv_obj_set_width(sb_time, 44);
    lv_obj_set_style_text_align(sb_time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(sb_time, LV_ALIGN_RIGHT_MID, -6, 0);

    lv_obj_remove_flag(bar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(bar, page_gesture_cb, LV_EVENT_GESTURE, NULL);
    gesture_bubble_install(bar);
}

/* ---------------- 触摸手势 (LVGL 原生 GESTURE 事件) ----------------
 * 拖动超过 LVGL 手势阈值时 LVGL 发送 LV_EVENT_GESTURE:
 *   - S-Dial 页: 横滑=音量加减, 竖滑=鼠标滚轮
 *   - 其它页: 左右横滑 = 返回
 * 回调内 lv_indev_reset 取消本次按压, 手势绝不误触发 CLICKED */
static void page_gesture_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_event_get_indev(e);
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    display_notify_activity();
    if (pm_animating) {
        return;
    }
    page_t *top = pm_top();
    if (!top) {
        return;
    }
    if (top->ops == &pg_tcal_ops) {
        lv_indev_reset(indev, NULL);
        lv_indev_wait_release(indev);   /* 校准页: 触摸即采样, 不响应手势 */
        return;
    }
    if (top->ops == &pg_pcdial_ops) {
        extern void pg_pcdial_gesture(lv_dir_t dir);
        pg_pcdial_gesture(dir);
        lv_indev_reset(indev, NULL);
        lv_indev_wait_release(indev);
        return;
    }
    if (dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT) {
        page_back();
        lv_indev_reset(indev, NULL);
        lv_indev_wait_release(indev);
    }
}

/* 子控件开启手势冒泡, 使 GESTURE 事件汇聚到容器(页面根/状态栏) */
static void gesture_bubble_install(lv_obj_t *obj)
{
    uint32_t n = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(obj, i);
        lv_obj_add_flag(c, LV_OBJ_FLAG_GESTURE_BUBBLE);
        gesture_bubble_install(c);
    }
}

/* ---------------- 旋钮输入消费 (LVGL 任务内) ---------------- */

/* 逆时针连续十格返回。S-Dial 不能撤回已发送的 HID，先暂存候选手势。
 * 普通浏览页实时滚动，编辑、手感测试及触摸按住表盘时仍允许快速调节。 */
#define FLICK_BACK_STEPS 10
#define FLICK_BACK_MS 350U
#define DIAL_IDLE_MS 100U
static uint32_t s_ccw_times[FLICK_BACK_STEPS];
static bool s_dial_was_connected;

static bool flick_back_allowed(page_t *top)
{
    const page_ops_t *ops = top->ops;
    return pm_stack_depth > 1 && ops->on_back &&
           (ops == &pg_pcdial_ops || ops == &pg_env_ops || ops == &pg_hass_ops ||
            ops == &pg_setting_ops || ops == &pg_sysinfo_ops ||
            ops == &pg_factory_ops || ops == &pg_apcfg_ops) &&
           !(ops->flick_block && ops->flick_block(top));
}

/* 只交付已确定不属于返回手势的逆时针输入。时钟与 Input 使用同一来源。 */
static void drain_ccw(page_t *top, uint32_t now, bool finish)
{
    if (!s_ccw_acc) return;
    bool dial = top->ops == &pg_pcdial_ops;
    if (dial && now - s_ccw_times[s_ccw_acc - 1] >= DIAL_IDLE_MS) finish = true;
    unsigned n = 0;
    while (n < s_ccw_acc && (finish || now - s_ccw_times[n] > FLICK_BACK_MS)) ++n;
    if (!n) return;
    s_ccw_acc -= n;
    memmove(s_ccw_times, s_ccw_times + n, s_ccw_acc * sizeof(*s_ccw_times));
    if (dial && s_dial_was_connected && blehid_is_connected()) {
        top->ops->on_rotate(top, -(int32_t)n);
    }
}

static void route_rotation(page_t *top, const knob_event_t *evt, bool touching)
{
    bool dial = top->ops == &pg_pcdial_ops;
    if (dial && s_click_pending) return;   /* 按下选模式期间不误调电脑 */
    if (touching || !flick_back_allowed(top)) {
        s_ccw_acc = 0;
    } else {
        drain_ccw(top, evt->timestamp_ms, evt->steps >= 0);
        if (evt->steps < 0) {
            if (dial && !s_ccw_acc) s_dial_was_connected = blehid_is_connected();
            if (evt->steps <= -(int32_t)(FLICK_BACK_STEPS - s_ccw_acc)) {
                page_back();
                return;
            }
            for (int i = 0; i > evt->steps; --i) s_ccw_times[s_ccw_acc++] = evt->timestamp_ms;
            if (dial) return;
        }
    }
    if (top->ops->on_rotate) top->ops->on_rotate(top, evt->steps);
}

static void input_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (s_pop_retry) {
        page_t *p = s_pop_retry;
        s_pop_retry = NULL;
        pm_pop_finish_cb(p);
        return;
    }
    /* 校准需要跟随触摸输入，500 ms 一次的状态栏刷新会漏掉短点。 */
    page_t *active = pm_top();
    if (!pm_busy() && active && active->ops == &pg_tcal_ops) {
        active->ops->on_tick(active);
    }
    lv_indev_t *screen = lv_indev_get_next(NULL);
    bool touching = screen && lv_indev_get_state(screen) == LV_INDEV_STATE_PRESSED;
    if (touching) {
        s_click_pending = false;
        s_ccw_acc = 0;
    }
    knob_event_t evt;
    bool woke = false;
    while (knob_input_get_event(&evt)) {
        if (!woke) {
            display_notify_activity();
            woke = true;
        }
        page_t *top = pm_top();
        if (pm_animating || !top) continue;
        if (evt.type == KNOB_EVENT_ROTATE) {
            route_rotation(top, &evt, touching);
        } else if (!touching && evt.type == KNOB_EVENT_PRESS) {
            s_ccw_acc = 0;
            if (top->ops->on_press) top->ops->on_press(top);
            else if (top->ops->on_click) s_click_pending = true;
            else page_back();
        } else if (!touching && s_click_pending && top->ops->on_click &&
                   (evt.type == KNOB_EVENT_SHORT || evt.type == KNOB_EVENT_LONG)) {
            s_click_pending = false;
            top->ops->on_click(top, evt.type == KNOB_EVENT_LONG);
        }
    }
    page_t *top = pm_top();
    if (!pm_busy() && top && top->ops == &pg_pcdial_ops) {
        if (!blehid_is_connected()) s_dial_was_connected = false;
        drain_ccw(top, (uint32_t)(esp_timer_get_time() / 1000ULL), false);
    }
}

/* ---------------- periodic refresh ---------------- */

/* SoftAP 配网页状态(仅 LVGL 任务访问) */
static bool s_apcfg_dismissed = false;

void ui_apcfg_set_dismissed(void)
{
    s_apcfg_dismissed = true;
}

static void apcfg_poll(void)
{
    bool ap = wifi_ap_is_active();
    if (!ap) s_apcfg_dismissed = false;  /* 仅忽略当前这次热点 */
    page_t *top = pm_top();
    bool on_ap_page = (top && top->ops == &pg_apcfg_ops);

    /* 启动/触摸校准的定时器会替换栈顶，不能让配网页抢占。 */
    if (!top || top->ops == &pg_startup_ops || top->ops == &pg_tcal_ops) return;
    if (ap && !on_ap_page) {
        if (!s_apcfg_dismissed) {
            pm_push(PAGE_APCFG);   /* 热点开启: 自动弹配网页 */
        }
    } else if (!ap && on_ap_page) {
        pm_pop();                  /* 配网成功/热点关闭: 自动退出 */
    }
}

static void refresh_timer_cb(lv_timer_t *t)
{
    status_bar_update();
    apcfg_poll();
    page_t *top = pm_top();
    if (top && top->ops != &pg_tcal_ops && top->ops->on_tick) {
        top->ops->on_tick(top);
    }
}

/* ---------------- NVS persistence (brightness / timeout) ---------------- */

bool ui_nvs_load_i32(const char *key, int32_t *out)
{
    nvs_handle_t h;
    if (nvs_open("webcfg", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    esp_err_t err = nvs_get_i32(h, key, out);
    nvs_close(h);
    return err == ESP_OK;
}

bool ui_nvs_save_i32(const char *key, int32_t value)
{
    nvs_handle_t h;
    if (nvs_open("webcfg", NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    esp_err_t err = nvs_set_i32(h, key, value);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) ESP_LOGE(TAG, "NVS save failed: %s", key);
    return err == ESP_OK;
}

/* ---------------- env data (来自 app_state, 由 scd40 任务写入) ---------------- */

void ui_env_get(uint16_t *co2, float *temp, float *rh, uint8_t *has_data)
{
    app_env_t env;
    app_state_get_env(&env);
    *co2 = env.co2_ppm;
    *temp = env.temperature_c;
    *rh = env.humidity_pct;
    *has_data = env.has_data;
}

/* ---------------- init ---------------- */

void smartknob_ui_init(void)
{
    display_lvgl_lock();

    pm_screen = lv_screen_active();
    lv_obj_clean(pm_screen);
    lv_obj_set_style_bg_color(pm_screen, lv_color_hex(XK_COLOR_BG), 0);

    status_bar_create();
    status_bar_update();

    /* restore persisted settings */
    int32_t brightness = 100, timeout = 2;
    ui_nvs_load_i32("brightness", &brightness);
    ui_nvs_load_i32("timeout", &timeout);
    if (brightness < 10 || brightness > 100) brightness = 100;
    if (timeout < 0 || timeout > 30) timeout = 2;
    display_set_brightness(brightness);
    display_set_screen_timeout(timeout * 60);

    lv_timer_create(refresh_timer_cb, 500, NULL);
    lv_timer_create(input_timer_cb, 20, NULL);

    /* stack starts at startup page, then replaced by menu */
    page_t *p = pm_create_page(PAGE_STARTUP);
    if (p) {
        pm_stack[pm_stack_depth++] = p;
    }
    status_bar_update();

    display_lvgl_unlock();

    ESP_LOGI(TAG, "SmartKnob UI initialized (X-Knob style, touch+knob)");
}
