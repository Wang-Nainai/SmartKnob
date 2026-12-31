#pragma once

#include <stdbool.h>
#include <stdint.h>

/* R4.6 三颗并联开关共用一个状态。上电/切页后从未解锁开始，
 * 必须全部稳定松开才能接受下一次按压，避免长按和偏按连退。 */
typedef struct {
    bool armed;
    bool timing;
    uint32_t since_ms;
} knob_press_t;

static inline bool knob_press_sample(knob_press_t *key, bool down, uint32_t now_ms)
{
    /* 已解锁时等按下，未解锁时等松开。反向毛刺重新计时。 */
    if (down != key->armed) {
        key->timing = false;
        return false;
    }
    if (!key->timing) {
        key->timing = true;
        key->since_ms = now_ms;
        return false;
    }
    const uint32_t stable_ms = down ? 20 : 40;
    if (now_ms - key->since_ms < stable_ms) {
        return false;
    }
    key->timing = false;
    key->armed = !down;
    return down;
}
