#pragma once

#include "lvgl.h"
#include <stdint.h>
#include <stddef.h>

typedef enum {
    PAGE_STARTUP = 0,
    PAGE_MENU,
    PAGE_PCDIAL,
    PAGE_PLAYGROUND,
    PAGE_HASS,
    PAGE_ENV,
    PAGE_SETTING,
    PAGE_SYSINFO,
    PAGE_FACTORY,
    PAGE_APCFG,
    PAGE_TCAL,
    PAGE_COUNT,
} page_id_t;

typedef struct page page_t;

/* 页面生命周期与输入回调。
 * 输入模型(见 docs/ARCHITECTURE.md §7-8):
 *   - 旋钮旋转 → on_rotate(steps): 浏览/调节 (steps>0 顺时针)
 *   - on_press 立即确认，on_click 区分短/长按。未定义两者的页面保持按下返回。
 *   - 状态栏返回、普通页横滑、白名单甩动 → on_back
 *   - 页面内控件触摸 → 页面自行注册 LVGL 事件 (进入/确认/切换)
 * on_resume: 从子页面返回、本页重新成为栈顶时调用
 * (用于重新声明电机手感模式等"页面可见状态")。 */
typedef struct {
    size_t data_size;    /* 创建前由 page_mgr 分配，仍由页面 destroy 释放 */
    void (*create)(page_t *p);
    void (*destroy)(page_t *p);
    void (*on_rotate)(page_t *p, int32_t steps);
    void (*on_press)(page_t *p);
    void (*on_click)(page_t *p, bool held);
    void (*on_back)(page_t *p);
    void (*on_tick)(page_t *p);
    void (*on_resume)(page_t *p);
    /* 返回 true 时禁用"快速逆时针甩动返回"手势
     * (编辑/控制子模式下快转是合法的值输入, 如亮度调节/音量) */
    bool (*flick_block)(page_t *p);
} page_ops_t;

typedef struct page {
    page_id_t id;
    const page_ops_t *ops;
    lv_obj_t *root;        /* 页面根容器(由框架创建) */
    const char *title;     /* 顶部状态栏显示的标题 */
    void *data;            /* 页面私有数据 */
} page_t;

/* Page stack */
void pm_init(void);
void pm_push(page_id_t id);
void pm_replace(page_id_t id);
void pm_pop(void);
page_t *pm_top(void);
bool pm_busy(void);
void pm_shake(void);
int pm_depth(void);

/* 240 × 320 · 列表中点保持在 y=160，标题和操作提示不随列表滚动。 */
#define UI_ROW_H          86
/* ST7789 RGB565。底色和字色跨页共用，功能色沿用到该功能的控件。
 * 选中面板、细边和按压态由同一功能色与底色混合。 */
#define XK_COLOR_BG       0x080C10
#define XK_COLOR_PANEL    0x181C21
#define XK_COLOR_BORDER   0x393F49
#define XK_COLOR_TEXT     0xF7F7FF
#define XK_COLOR_GRAY     0xBDC7D6
#define XK_COLOR_FAINT    0x949EAD
#define XK_COLOR_SYSTEM   0x8CCAFF
#define XK_COLOR_MEDIA    0xC1ADFF
#define XK_COLOR_HOME     0x7BDFCE
#define XK_COLOR_SWITCH   0x218678  /* 深色轨道与白色滑块保持明暗反差 */
#define XK_COLOR_OK       0x91DEAA
#define XK_COLOR_AMBER    0xFFCA84
#define XK_COLOR_ALERT    0xFF797B

static inline lv_color_t ui_tint(uint32_t accent, lv_opa_t weight)
{
    return lv_color_mix(lv_color_hex(accent), lv_color_hex(XK_COLOR_BG), weight);
}

lv_obj_t *ui_list_create(lv_obj_t *root, const char *hint);
/* 返回可更新的第二行说明。行本身处理触摸，子对象不截获点击。 */
lv_obj_t *ui_row_content(lv_obj_t *row, page_id_t section, const char *symbol, const char *title, const char *detail);
void ui_row_focus(lv_obj_t *row, bool focused);

lv_obj_t *ui_text(lv_obj_t *parent, const lv_font_t *font, uint32_t color,
                  const char *text, lv_align_t align, int x, int y);
lv_obj_t *ui_block(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t color);
