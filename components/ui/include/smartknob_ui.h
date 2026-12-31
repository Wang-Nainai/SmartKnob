#pragma once

#include <stdint.h>
#include "lvgl.h"

void smartknob_ui_init(void);
bool ui_nvs_load_i32(const char *key, int32_t *out);
bool ui_nvs_save_i32(const char *key, int32_t value);
/* 环境数据来自 app_state */
void ui_env_get(uint16_t *co2, float *temp, float *rh, uint8_t *has_data);
/* 数值滚动更新: 文本变化时旧值原位淡出 (文本未变则无操作) */
void ui_label_roll(lv_obj_t *label, const char *text);