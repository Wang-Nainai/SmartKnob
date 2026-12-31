#include "input.h"
#include <stdatomic.h>
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "knob_press.h"
#include "motor.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

static const char *TAG = "input";

#ifndef CONFIG_KNOB_INPUT_POLL_MS
#define CONFIG_KNOB_INPUT_POLL_MS 5
#endif

#ifndef CONFIG_KNOB_INPUT_QUEUE_LEN
#define CONFIG_KNOB_INPUT_QUEUE_LEN 16
#endif

static QueueHandle_t s_evt_queue = NULL;
#if CONFIG_KNOB_PRESS_ENABLE
/* 按下与短/长按结果独立排队，切换电机模式只清旋转。 */
#define KNOB_LONG_MS 650U
static QueueHandle_t s_press_queue = NULL;
#endif

/* 需要重新同步基准位置(页面/模式切换后调用 knob_input_reset 置位) */
static atomic_bool s_resync = false;

static void knob_input_task(void *arg)
{
    int32_t last_pos = 0;
    uint32_t last_seq = 0;
    bool have_position = false;
    const TickType_t interval = pdMS_TO_TICKS(CONFIG_KNOB_INPUT_POLL_MS);
#if CONFIG_KNOB_PRESS_ENABLE
    knob_press_t key = {0};
    bool deciding = false;
    uint32_t start_ms = 0;
#endif

    while (1) {
        vTaskDelay(interval ? interval : 1);

        if (s_resync) {
            xQueueReset(s_evt_queue);
            have_position = false;
#if CONFIG_KNOB_PRESS_ENABLE
            xQueueReset(s_press_queue);
            key = (knob_press_t){0};
            deciding = false;
#endif
            s_resync = false;
        }

#if CONFIG_KNOB_PRESS_ENABLE
        bool down = gpio_get_level(GPIO_NUM_42) == 0;
        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000ULL);
        knob_event_t press = { .timestamp_ms = now_ms };
        if (knob_press_sample(&key, down, now_ms)) {
            press.type = KNOB_EVENT_PRESS;
            start_ms = key.since_ms;  /* 从稳定低电平的首个样本计时 */
            deciding = true;
        } else if (deciding && key.armed) {
            /* 松开去抖的 40 ms 不计入按住时长。 */
            press.type = key.since_ms - start_ms >= KNOB_LONG_MS ? KNOB_EVENT_LONG : KNOB_EVENT_SHORT;
            deciding = false;
        } else if (deciding && down && now_ms - start_ms >= KNOB_LONG_MS) {
            press.type = KNOB_EVENT_LONG;
            deciding = false;
        }
        if (press.type != KNOB_EVENT_ROTATE && xQueueSend(s_press_queue, &press, 0) != pdTRUE) {
            /* 过载时整组作废，不能把前一次按下和下一次松开拼在一起。 */
            knob_input_reset();
            continue;
        }
#endif
        if (!motor_is_ready()) {
            have_position = false;
            continue;
        }

        /* seqlock 式三读: 电机任务应用新模式/位置会递增 seq,
         * 检测到变更即静默重同步 —— 页面切换的异步模式应用
         * 不会产生幽灵旋转事件 */
        uint32_t seq1 = motor_get_mode_seq();
        int32_t pos = motor_get_position();
        uint32_t seq2 = motor_get_mode_seq();
        if (!have_position || seq1 != seq2 || seq1 != last_seq) {
            have_position = seq1 == seq2;
            last_seq = seq2;
            last_pos = pos;
            xQueueReset(s_evt_queue);
            continue;
        }

        int32_t d = pos - last_pos;
        if (d == 0) {
            continue;
        }
        last_pos = pos;

        knob_event_t evt = {
            .type = KNOB_EVENT_ROTATE,
            .steps = d,
            .timestamp_ms = (uint32_t)(esp_timer_get_time() / 1000ULL),
        };
        if (xQueueSend(s_evt_queue, &evt, 0) != pdTRUE) {
            /* 队列满: 丢最旧保最新, 保证 UI 不滞后于手 */
            knob_event_t drop;
            xQueueReceive(s_evt_queue, &drop, 0);
            xQueueSend(s_evt_queue, &evt, 0);
            ESP_LOGW(TAG, "event queue overflow, dropped oldest");
        }
    }
}

esp_err_t knob_input_init(void)
{
    if (s_evt_queue) {
        return ESP_OK;
    }
#if CONFIG_KNOB_PRESS_ENABLE
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << GPIO_NUM_42,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,  /* R24 外拉 10k, 旧板悬空时也保持高 */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&cfg);
    if (err != ESP_OK) {
        return err;
    }
    s_press_queue = xQueueCreate(4, sizeof(knob_event_t));
    if (!s_press_queue) {
        return ESP_ERR_NO_MEM;
    }
#endif
    s_evt_queue = xQueueCreate(CONFIG_KNOB_INPUT_QUEUE_LEN, sizeof(knob_event_t));
    if (!s_evt_queue) {
        ESP_LOGE(TAG, "failed to create event queue");
        goto fail;
    }
    /* 钉 core0: motor 独占 core1, input 不与电机抢核 */
    if (xTaskCreatePinnedToCore(knob_input_task, "knob_input", 2048, NULL, 1, NULL, 0) != pdPASS) {
        vQueueDelete(s_evt_queue);
        s_evt_queue = NULL;
        goto fail;
    }
    ESP_LOGI(TAG, "knob input task started (poll=%dms)", CONFIG_KNOB_INPUT_POLL_MS);
    return ESP_OK;

fail:
#if CONFIG_KNOB_PRESS_ENABLE
    vQueueDelete(s_press_queue);
    s_press_queue = NULL;
#endif
    return ESP_ERR_NO_MEM;
}

bool knob_input_get_event(knob_event_t *evt)
{
    if (!s_evt_queue || s_resync) {
        return false;
    }
#if CONFIG_KNOB_PRESS_ENABLE
    knob_event_t key, turn;
    /* 用户刚转完就按下时，先应用此前的旋转，避免进入上一个菜单项。 */
    if (xQueuePeek(s_press_queue, &key, 0) == pdTRUE &&
        (xQueuePeek(s_evt_queue, &turn, 0) != pdTRUE ||
         (int32_t)(turn.timestamp_ms - key.timestamp_ms) >= 0)) {
        return xQueueReceive(s_press_queue, evt, 0) == pdTRUE;
    }
#endif
    return xQueueReceive(s_evt_queue, evt, 0) == pdTRUE;
}

void knob_input_reset(void)
{
    s_resync = true;
}
