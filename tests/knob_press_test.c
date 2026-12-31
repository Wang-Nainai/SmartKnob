/* Host test: cc -std=c11 tests/knob_press_test.c -o knob_press_test */
#include <assert.h>
#include <stdio.h>
#include "../components/input/knob_press.h"

static void test_sequence(uint32_t start)
{
    knob_press_t key = {0};
    /* 上电按住，短暂松开再压下，均不得触发。 */
    assert(!knob_press_sample(&key, true, start));
    assert(!knob_press_sample(&key, true, start + 500));
    assert(!knob_press_sample(&key, false, start + 505));
    assert(!knob_press_sample(&key, true, start + 540));
    assert(!knob_press_sample(&key, false, start + 550));
    assert(!knob_press_sample(&key, false, start + 590));

    /* 短毛刺，随后稳定按压。 */
    assert(!knob_press_sample(&key, true, start + 600));
    assert(!knob_press_sample(&key, true, start + 619));
    assert(!knob_press_sample(&key, false, start + 620));
    assert(!knob_press_sample(&key, true, start + 625));
    assert(!knob_press_sample(&key, true, start + 644));
    assert(knob_press_sample(&key, true, start + 645));

    /* 三点偏载轮流接触，间隙小于 40ms，长按不连发。 */
    assert(!knob_press_sample(&key, false, start + 660));
    assert(!knob_press_sample(&key, false, start + 699));
    assert(!knob_press_sample(&key, true, start + 700));
    assert(!knob_press_sample(&key, true, start + 5000));
    assert(!knob_press_sample(&key, false, start + 5010));
    assert(!knob_press_sample(&key, false, start + 5050));
    assert(!knob_press_sample(&key, true, start + 5060));
    assert(knob_press_sample(&key, true, start + 5080));

    /* 切页清空状态，即使继续按住也不能再触发。 */
    key = (knob_press_t){0};
    assert(!knob_press_sample(&key, true, start + 5100));
    assert(!knob_press_sample(&key, true, start + 5500));
}

static void sweep(void) {
    unsigned presses=0;
    for (unsigned mask=0; mask<(1u<<20); ++mask) {
        knob_press_t key={0};
        unsigned lows=0, highs=0;
        bool locked=true;
        for (unsigned i=0; i<20; ++i) {
            bool down=(mask>>i)&1;
            lows=down?lows+1:0;
            highs=down?0:highs+1;
            if(highs>=9)locked=false;
            bool expected=!locked&&lows>=5;
            if(expected){locked=true; presses++;}
            assert(knob_press_sample(&key,down,5*i)==expected);
        }
    }
    printf("PASS: 1048576 binary sequences, %u valid presses\n",presses);

}

int main(void)
{
    sweep();
    test_sequence(0);
    test_sequence(UINT32_MAX - 635);  /* 按下计时跨过毫秒回绕 */
    test_sequence(UINT32_MAX - 5020); /* 松开计时跨过毫秒回绕 */
    puts("knob press tests passed");
    return 0;
}
