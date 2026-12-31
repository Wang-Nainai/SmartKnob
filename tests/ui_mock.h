#pragma once
#define CONFIG_KNOB_PRESS_ENABLE 1
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef int esp_err_t, nvs_handle_t;
#define ESP_OK 0
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
#define NVS_READONLY 0
#define NVS_READWRITE 1
#define nvs_open(ns, mode, handle) (*(handle)=1, 0)
#define nvs_close(h) ((void)(h))
int nvs_commit(int h);
int nvs_get_i32(int h, const char *key, int32_t *value);
int nvs_set_i32(int h, const char *key, int32_t value);
typedef struct { char version[16], date[16], time[16]; } esp_app_desc_t;
const esp_app_desc_t *esp_app_get_description(void);
int64_t esp_timer_get_time(void);
void esp_restart(void);
#define localtime_r(clock, out) localtime_s(out, clock)
