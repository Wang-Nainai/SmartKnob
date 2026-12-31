#define CONFIG_KNOB_PRESS_ENABLE 1
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <assert.h>
typedef int esp_err_t;
typedef int TickType_t;
#define CONFIG_KNOB_INPUT_POLL_MS 5
#define ESP_OK 0
#define ESP_ERR_NO_MEM 1
#define ESP_LOGI(...) ((void)TAG)
#define ESP_LOGW(...) ((void)TAG)
#define ESP_LOGE(...) ((void)TAG)
#define pdMS_TO_TICKS(t) (t)
#define pdPASS 1
#define pdTRUE 1
#define GPIO_MODE_INPUT 1
#define GPIO_PULLUP_ENABLE 1
#define GPIO_PULLDOWN_DISABLE 0
#define GPIO_INTR_DISABLE 0
#define GPIO_NUM_42 42
#include "input.h"
typedef struct {uint64_t pin_bit_mask; int mode,pull_up_en,pull_down_en,intr_type;} gpio_config_t;
typedef struct {knob_event_t buf[16]; int n,cap;} *QueueHandle_t;
static int live,fail_n,fail_task,configured;
static QueueHandle_t xQueueCreate(int n, int s){
    assert(s==sizeof(knob_event_t)&&n<=16);
    if(--fail_n==0)return NULL;
    QueueHandle_t q=calloc(1,sizeof *q); live++; q->cap=n;return q;
}
static void vQueueDelete(QueueHandle_t q){free(q);live--;}
static void xQueueReset(QueueHandle_t q){q->n=0;}
static int xQueueSend(QueueHandle_t q,knob_event_t* e,int wait){
    if(q->n==q->cap)return 0;
    q->buf[q->n++]=*e;return 1;
}
static int xQueueReceive(QueueHandle_t q,knob_event_t* e,int wait){
    if(!q->n)return 0;
    *e=q->buf[0];
    q->n--;memmove(q->buf,q->buf+1,q->n*sizeof *e);return 1;
}
static int xQueuePeek(QueueHandle_t q,knob_event_t* e,int wait){
    if(!q->n) return 0;
    *e=q->buf[0];return 1;
}
static uint32_t ms,seq;
static int ready,down,position;
static int gpio_config(const gpio_config_t*c){
    assert(c->pin_bit_mask==(1ULL<<42)&&c->mode==1&&c->pull_up_en&&!c->pull_down_en&&!c->intr_type);
    configured++; return ESP_OK;
}
static int gpio_get_level(int pin){assert(pin==42);return !down;}
static int64_t esp_timer_get_time(void){return ms*1000LL;}
static void vTaskDelay(int t);
#define xTaskCreatePinnedToCore(...) (!fail_task)
#include "../components/input/input.c"
bool motor_is_ready(void){return ready;}
int32_t motor_get_position(void){assert(ready);return position;}
uint32_t motor_get_mode_seq(void){assert(ready);return seq;}

static void vTaskDelay(int t){
    assert(t==5);ms+=t;
    knob_event_t e;
    if(ms==5){down=1;}
    if(ms==150){assert(!knob_input_get_event(&e));down=0;}
    if(ms==210) down=1;
    if(ms==235){
        assert(!ready);assert(knob_input_get_event(&e)&&e.type==KNOB_EVENT_PRESS);
        knob_input_reset();
    }
    if(ms==400){assert(!knob_input_get_event(&e));down=0; ready=1;position=244;}
    if(ms==410){assert(!knob_input_get_event(&e));position+=3;}
    if(ms==415){assert(knob_input_get_event(&e)&&e.type==KNOB_EVENT_ROTATE&&e.steps==3);}
    if(ms>=420&&ms<600)position++;
    if(ms==450)down=1;
    if(ms==550){assert(s_evt_queue->n==16);seq++;position=0;}
    if(ms==555){assert(knob_input_get_event(&e)&&e.type==KNOB_EVENT_PRESS&&e.steps==0&&e.timestamp_ms==470);assert(!knob_input_get_event(&e));}
    if(ms==600){down=0;knob_input_reset();assert(!knob_input_get_event(&e));}
    if(ms==680)down=1;
    if(ms==690)knob_input_reset();
    if(ms==810){assert(!knob_input_get_event(&e));down=0;}
    if(ms==900)down=1;
    if(ms==915)position++;
    if(ms==940)down=0;
    if(ms==990){
        assert(knob_input_get_event(&e)&&e.type==KNOB_EVENT_ROTATE&&e.timestamp_ms==915);
        assert(knob_input_get_event(&e)&&e.type==KNOB_EVENT_PRESS&&e.timestamp_ms==920);
        assert(knob_input_get_event(&e)&&e.type==KNOB_EVENT_SHORT&&e.timestamp_ms==980);
        assert(!knob_input_get_event(&e));
    }
    if(ms==1000)down=1;
    if(ms==1650){
        assert(knob_input_get_event(&e)&&e.type==KNOB_EVENT_PRESS);
        assert(!knob_input_get_event(&e));
    }
    if(ms==1655)assert(knob_input_get_event(&e)&&e.type==KNOB_EVENT_LONG);
    if(ms==2350)down=0;
    if(ms==2450){assert(!knob_input_get_event(&e));down=1;}
    if(ms==3095)down=0; /* 645 ms，松开去抖不算长按 */
    if(ms==3140){
        assert(knob_input_get_event(&e)&&e.type==KNOB_EVENT_PRESS);
        assert(knob_input_get_event(&e)&&e.type==KNOB_EVENT_SHORT);
        assert(!knob_input_get_event(&e));
        puts("input task: boot, queues, turn before press, short, long and held release passed");
        exit(0);
    }
}
int main(void){
    fail_n=1;assert(knob_input_init()!=ESP_OK&&!live);
    fail_n=2;assert(knob_input_init()!=ESP_OK&&!live);
    fail_task=1;assert(knob_input_init()!=ESP_OK&&!live);
    fail_task=0;assert(knob_input_init()==ESP_OK&&live==2&&configured==4);
    assert(knob_input_init()==ESP_OK&&live==2);
    knob_input_task(NULL);return 1;
}
