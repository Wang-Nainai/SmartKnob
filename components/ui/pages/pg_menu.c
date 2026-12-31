#include <stdlib.h>
#include "page_mgr.h"
#include "panel_icons.h"
#include "motor.h"

LV_FONT_DECLARE(lv_font_montserrat_26);
LV_FONT_DECLARE(lv_font_msyh_16);

/* ============================================================
 * X-Knob 风格主菜单 (无限循环)
 * - 内容复制 3 份(18 行), 滚过末尾无缝接回首行, 首尾相连
 *   (副本间像素完全相同, 跳变无感)
 * - 触摸可上下滑动浏览; 旋转 = 移动焦点(居中跟随);
 *   点击 = 进入(滑动 >20px 不算点击)
 * - 固定两行显示名称与说明，焦点整行高亮。
 * ============================================================ */

#define ITEM_H        UI_ROW_H
#define SWIPE_PX      20
#define COPY_N        3                          /* 内容复制份数 */
#define ROWS_N        (MENU_COUNT * COPY_N)      /* 18 行 */
#define COPY_H        (MENU_COUNT * ITEM_H)      /* 单份高度 */

typedef struct {
    const char *icon;
    const char *name;
    const char *desc;
    page_id_t page;
} menu_item_t;

static const menu_item_t items[] = {
    { SK_AUDIO, "S-Dial",   "电脑媒体控制", PAGE_PCDIAL },
    { SK_KNOB,    "手感",     "13 种力反馈模式", PAGE_PLAYGROUND },
    { SK_HOUSE,       "智能家居", "灯光与空调控制", PAGE_HASS },
    { SK_AIR,       "环境",     "CO2 与温湿度", PAGE_ENV },
    { SK_SLIDERS,   "设置",     "显示与校准", PAGE_SETTING },
    { SK_CHIP,       "系统",     "网络与固件信息", PAGE_SYSINFO },
};
#define MENU_COUNT (sizeof(items) / sizeof(items[0]))

typedef struct {
    int focus;
    int cur_row;      /* 上次聚焦动画所居中的行(沿旋转方向连贯滚动用) */
    bool anim_lock;   /* 焦点滚动动画进行中: 忽略触摸滚动跟随, 防经过行闪烁 */
    lv_obj_t *rows[ROWS_N];
} menu_data_t;

static menu_data_t *s_menu;   /* 单实例 */

static void menu_set_focus_visual(menu_data_t *d, int idx)
{
    int n = (int)MENU_COUNT;
    if (idx < 0 || idx >= n) {
        return;
    }
    d->focus = idx;
    for (int k = 0; k < n; k++) {
        bool f = (k == idx);
        /* 三份副本同步(副本像素一致, 循环跳变才无感) */
        for (int c = 0; c < COPY_N; c++) {
            int r = c * n + k;
            ui_row_focus(d->rows[r], f);
        }
    }
}

static void menu_set_focus(menu_data_t *d, int idx, int dir)
{
    int n = (int)MENU_COUNT;
    if (idx < 0 || idx >= n) {
        return;
    }
    menu_set_focus_visual(d, idx);
    /* 目标行: 沿旋转方向取相邻副本 —— 系统→S-Dial 也继续向下滚一行,
     * 全程连贯 (而不是回卷一整轮 跳回顶部); 动画结束后由 wrap 归位 */
    int nr = d->cur_row + dir;
    if (dir == 0 || nr < 0 || nr >= ROWS_N || (nr % n) != idx) {
        nr = n + idx;
    }
    d->cur_row = nr;
    lv_obj_t *root = lv_obj_get_parent(d->rows[nr]);
    lv_obj_update_layout(root);
    int32_t vh = lv_obj_get_height(root);
    if (vh < ITEM_H) {
        vh = 3 * ITEM_H;   /* 布局未就绪兜底 */
    }
    /* 无内外边距: 行顶 = nr*ITEM_H, 聚焦行竖直居中 */
    int32_t target = (int32_t)nr * ITEM_H - (vh - ITEM_H) / 2;
    d->anim_lock = (lv_obj_get_scroll_y(root) != target);
    lv_obj_scroll_to_y(root, target, LV_ANIM_ON);
}

/* 触摸滑动: 焦点跟随视觉居中的行 —— 与旋钮一致, 滑动即聚焦导航 */
static void menu_scroll_follow_cb(lv_event_t *e)
{
    menu_data_t *d = lv_event_get_user_data(e);
    if (d->anim_lock) {
        return;   /* 焦点动画滚动中不跟随, 防路过的行闪烁 */
    }
    lv_obj_t *root = lv_event_get_target(e);
    int32_t vh = lv_obj_get_height(root);
    if (vh < ITEM_H) {
        return;   /* 布局未就绪 */
    }
    int32_t y = lv_obj_get_scroll_y(root);
    int32_t nr = (y + (vh - ITEM_H) / 2 + ITEM_H / 2) / ITEM_H;   /* 最接近视口中心的行 */
    if (nr < 0) {
        nr = 0;
    }
    if (nr >= ROWS_N) {
        nr = ROWS_N - 1;
    }
    int idx = nr % (int)MENU_COUNT;
    if (idx != d->focus) {
        menu_set_focus_visual(d, idx);
    }
}

/* 滚动停止后归位到中间副本: 以"首行聚焦居中"的目标 y 为基准带,
 * 越界一副本平移 COPY_H(像素相同, 无感)。基准带与聚焦目标一致,
 * 归位一次后必稳定 —— 否则会 501<->1101 来回平移, 同步 SCROLL_END
 * 无限递归, LVGL 任务栈耗尽 (已踩坑) */
static void menu_scroll_wrap_cb(lv_event_t *e)
{
    menu_data_t *d = lv_event_get_user_data(e);
    d->anim_lock = false;   /* 焦点滚动动画结束, 恢复触摸跟随 */
    lv_obj_t *root = lv_event_get_target(e);
    int32_t vh = lv_obj_get_height(root);
    if (vh < ITEM_H) {
        vh = 3 * ITEM_H;
    }
    int32_t base = (int32_t)MENU_COUNT * ITEM_H - (vh - ITEM_H) / 2;   /* = 聚焦首行的目标 y */
    int32_t y = lv_obj_get_scroll_y(root);
    int32_t ny = y;
    if (ny >= base + COPY_H) {
        ny -= COPY_H;
    } else if (ny < base) {
        ny += COPY_H;
    }
    d->cur_row = (int)MENU_COUNT + d->focus;   /* 基准回到中间副本 */
    if (ny != y) {
        lv_obj_scroll_to_y(root, ny, LV_ANIM_OFF);
    }
}

/* 点击列表项 → 进入 (按下记录起点, 滑动超过阈值不算点击) */
static lv_point_t press_pt;

static void menu_row_press_cb(lv_event_t *e)
{
    lv_indev_get_point(lv_indev_active(), &press_pt);
}

static void menu_enter(menu_data_t *d, int idx)
{
    if (pm_busy() || !d || idx < 0 || idx >= (int)MENU_COUNT) return;
    if (idx != d->focus) menu_set_focus_visual(d, idx);
    pm_push(items[idx].page);
    if (pm_busy()) pm_shake();
}

static void pg_menu_on_press(page_t *p)
{
    menu_data_t *d = p->data;
    menu_enter(d, d->focus);
}

static void menu_row_cb(lv_event_t *e)
{
    lv_point_t now;
    lv_indev_get_point(lv_indev_active(), &now);
    int dx = now.x - press_pt.x;
    int dy = now.y - press_pt.y;
    if (dx * dx + dy * dy > SWIPE_PX * SWIPE_PX) {
        return;   /* 滑动, 不是点击 */
    }
    int idx = (int)(intptr_t)lv_event_get_user_data(e) % (int)MENU_COUNT;
    menu_enter(s_menu, idx);
}

static void pg_menu_create(page_t *p)
{
    menu_data_t *d = p->data;
    s_menu = d;
    d->focus = 0;
    p->title = "SmartKnob";

#if CONFIG_KNOB_PRESS_ENABLE
    lv_obj_t *list = ui_list_create(p->root, "旋转选择 · 按下进入");
#else
    lv_obj_t *list = ui_list_create(p->root, "旋转选择 · 点屏进入");
#endif
    lv_obj_add_event_cb(list, menu_scroll_follow_cb, LV_EVENT_SCROLL, d);
    lv_obj_add_event_cb(list, menu_scroll_wrap_cb, LV_EVENT_SCROLL_END, d);

    for (int i = 0; i < ROWS_N; i++) {
        const menu_item_t *it = &items[i % (int)MENU_COUNT];

        /* 行容器 */
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 220, ITEM_H);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, menu_row_press_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(row, menu_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        d->rows[i] = row;
        ui_row_content(row, it->page, it->icon, it->name, it->desc);
    }

    menu_set_focus(d, 0, 0);
    motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
}

static void pg_menu_destroy(page_t *p)
{
    s_menu = NULL;
    free(p->data);
    p->data = NULL;
}

static void pg_menu_on_rotate(page_t *p, int32_t steps)
{
    menu_data_t *d = p->data;
    int n = (int)MENU_COUNT;
    /* 无级循环: 1-2-3-4-5-6-1-2-3 连续旋转 */
    d->focus = ((d->focus + steps) % n + n) % n;
    menu_set_focus(d, d->focus, (int)steps);
}

static void pg_menu_on_back(page_t *p)
{
    /* root page, nothing to pop */
}

static void pg_menu_on_resume(page_t *p)
{
    /* 从子页返回: 恢复菜单浏览手感 + 滚动回焦点行 */
    menu_data_t *d = p->data;
    motor_set_mode(MOTOR_MODE_UNBOUNDED_DETENTS, 0, 0);
    menu_set_focus(d, d->focus, 0);
}

static void pg_menu_on_tick(page_t *p)
{
}

const page_ops_t pg_menu_ops = {
    .data_size = sizeof(menu_data_t),
    .create = pg_menu_create,
    .destroy = pg_menu_destroy,
    .on_rotate = pg_menu_on_rotate,
    .on_press = pg_menu_on_press,
    .on_back = pg_menu_on_back,
    .on_tick = pg_menu_on_tick,
    .on_resume = pg_menu_on_resume,
};
