#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
struct AtomicCounter {
    uint32_t v;
    uint32_t load() {return __atomic_load_n(&v, __ATOMIC_SEQ_CST);}
    void fetch_add(uint32_t n) {__atomic_fetch_add(&v,n,__ATOMIC_SEQ_CST);}
};
#include "motor.h"

#define _PI 3.14159265f
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define pdMS_TO_TICKS(ms) (ms)
#define pdTRUE 1
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) assert(!(*(m))++)
#define portEXIT_CRITICAL(m) assert(--(*(m))==0)
static int64_t clock_us;
#define esp_timer_get_time() clock_us
#define vTaskDelay(ms) do {clock_us+=1000*(ms);return;} while(0)

struct PID {
    float P, D, limit;
    float operator()(float error) { return P * error; } // test command sign only
};
struct Motor {
    float shaft_angle, shaft_velocity, speed, target;
    PID PID_velocity;
    void loopFOC() {}
    void move() { shaft_velocity=speed; }
    void move(float v) { target=v; move(); }
};
static Motor motor;
using QueueHandle_t = void *;
static int count;
static unsigned char entries[8][64];
template<class T> int xQueueSend(void *, T *msg, int) {
    static_assert(sizeof(T)<=64);
    if(count==8)return 0;
    memcpy(entries[count++],msg,sizeof(T));return 1;
}
template<class T> int xQueueReceive(void *, T *msg, int) {
    if(!count)return 0;
    memcpy(msg,entries[0],sizeof(T));
    memmove(entries,entries+1,--count*sizeof(entries[0]));return 1;
}
#include "motor_logic.h"
static void step() { motor_task(nullptr); assert(isfinite(motor.target)); }
int main() {
    s_cmd_queue=&count;
    assert(motor_get_mode_count()==13);
    assert(fabsf(motor_mode_step_deg(MOTOR_MODE_UNBOUND_NO_DETENTS)-10)<0.001f);
    assert(fabsf(motor_mode_step_deg(MOTOR_MODE_UNBOUNDED_DETENTS)-255.f/31)<0.001f);
    assert(motor_mode_step_deg(-1)==0 && motor_mode_step_deg(13)==0);
    for (int i=0;i<13;i++) {
        auto mode=static_cast<motor_mode_t>(i);
        motor.shaft_angle=0;
        motor_set_mode(mode,0,0); step();
        assert(motor_get_mode()==mode && motor_get_position()==0);
        const auto &cfg=knob_configs[i];
        for (int k=0;k<1200;k++) {
            motor.shaft_angle+=(k<300||k>=900?-1:1)*cfg.position_width_radians*0.5f;
            step();
            if(cfg.min_position<=cfg.max_position) {
                assert(motor_get_position()>=cfg.min_position && motor_get_position()<=cfg.max_position);
            }
        }
    }
    motor_set_mode_range(MOTOR_MODE_FINE_DETENTS,10,100,60); step();
    motor_set_position(999); step(); assert(motor_get_position()==100);
    motor_set_position(-20); step(); assert(motor_get_position()==10);
    for(int i=0;i<8;i++) motor_set_mode(MOTOR_MODE_ON_OFF,0,0);
    snap_ready=true; assert(motor_feedback_enabled());
    motor_disable(); step(); assert(!motor_feedback_enabled());
    assert(!count && !motor_control_enabled && motor.target==0 && motor_get_mode()==MOTOR_MODE_FINE_DETENTS);
    motor_shake(3,2); step(); assert(motor.target==0);
    motor_set_mode(MOTOR_MODE_UNBOUND_NO_DETENTS,0,0);step();assert(motor_feedback_enabled());
    motor_shake(1,2);step();assert(motor.target==1);
    step();step();assert(motor.target==-1);
    step();step();step();assert(!shake_active && motor.target==0);
    motor_shake(3,40);motor.speed=20;step();assert(!shake_active && motor.target==0);
    motor_disable();motor_disable();step();assert(!motor_control_enabled);
    puts("Motor: 13 modes, 15600 angle steps, limits, full queue, stop, restart and shake passed");
}
