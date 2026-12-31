/* Actual LVGL, pages, font and input dispatcher. Only hardware/services are virtual. */
#include <assert.h>
#include <stdio.h>
#include "smartknob_ui.h"
#include "page_mgr.h"
#include "input.h"
#include "display.h"
#include "motor.h"
#include "mqtt.h"
#include "blehid.h"
#include "hass_cfg.h"
#include "env_hist.h"
#include "app_state.h"
#include "wifi.h"
#include "led.h"

static int failed_save, sample_count, not_ready;
static int applied, fail_publish;
static int pos, brightness, timeout, saved, cleared, restarted, unpaired;
static int media_count, stored_mode=-1;
static int usage, wheel, dial, pressed, actions, level_count, level, rgb, shakes, frames;
static bool ap, touch, cal, pending, connected = true;
static int x, y, rx, ry;
static knob_event_t event;
static motor_mode_t mode;
static unsigned seen_modes;
static int history_reads;
static const esp_app_desc_t app = {"1.0", "Dec 30 2026", "11:11:40"};
const esp_app_desc_t *esp_app_get_description(void) { return &app; }
int64_t esp_timer_get_time(void) { return (lv_tick_get() + 8000000U) * 1000LL; }
void esp_restart(void) { restarted++; }
int nvs_get_i32(int h, const char *key, int32_t *v) {
    if(strcmp(key,"pcdial_mode2") || stored_mode<0) return -1;
    *v=stored_mode; return 0;
}
int nvs_set_i32(int h, const char *key, int32_t v) {
    if(!strcmp(key,"pcdial_mode2")) stored_mode=v;
    return 0;
}
int nvs_commit(int h) { if (failed_save) return -1; saved++; return 0; }
void display_lvgl_lock(void) {}
void display_lvgl_unlock(void) {}
void display_notify_activity(void) {}
void display_set_brightness(int v) { brightness = applied = v; }
void display_preview_brightness(int v) { brightness = v < 0 ? applied : v; }
int display_get_brightness(void) { return applied; }
void display_set_screen_timeout(int v) { timeout = v; }
int display_get_screen_timeout(void) { return timeout; }
bool display_touch_get_raw(uint16_t *a, uint16_t *b, uint16_t *c, uint16_t *d) {
    *a = *b = 100; *c = rx; *d = ry; return touch;
}
bool display_touch_cal_active(void) { return cal; }
void display_touch_cal_set(const float m[6]) { cal = true; }
int display_touch_cal_save(const float m[6]) { return 0; }
bool knob_input_get_event(knob_event_t *e) {
    if (!pending) return false;
    *e = event; pending = false; return true;
}
void knob_input_reset(void) { pending = false; }
bool motor_is_ready(void) { return !not_ready; }
void motor_set_mode(motor_mode_t m, int32_t n, int32_t initial) {
    assert(m >= 0 && m < MOTOR_MODE_COUNT);
    mode = m; seen_modes |= 1U << m; pos = initial;
}
void motor_set_mode_range(motor_mode_t m, int32_t lo, int32_t hi, int32_t initial) {
    assert(initial >= lo && initial <= hi); motor_set_mode(m, 0, initial);
}
motor_mode_t motor_get_mode(void) { return mode; }
int32_t motor_get_position(void) { return pos; }
void motor_set_position(int32_t v) { pos = v; }
int motor_get_mode_count(void) { return MOTOR_MODE_COUNT; }
const char *motor_mode_name(int m) {
    static const char *names[]={"无边界和制动","有边界无制动","多圈无制动","开关模式","自动回中",
        "精细无制动","精细有制动","粗略强制动","粗略弱制动","磁性制动","回中带制动","无边界棘轮","调节模式"};
    return names[m];
}
static float offset;
float motor_get_angle_offset_deg(void) { return offset; }
float motor_mode_step_deg(int m) { return m==MOTOR_MODE_UNBOUNDED_DETENTS ? 255.f/31 : 10; }
void motor_shake(int a, int b) { shakes++; }
bool motor_clear_calibration(void) { if (failed_save) return false; cleared++; return true; }
void led_set_color(uint8_t r, uint8_t g, uint8_t b) { rgb = (r << 16) | (g << 8) | b; }
void led_off(void) { rgb = 0; }
bool blehid_is_connected(void) { return connected; }
void blehid_dial_rotate(int n) { dial += n; }
void blehid_dial_button(bool down) { pressed = down; }
void blehid_consumer_send(uint16_t v) { media_count++; usage = v; }
void blehid_mouse_scroll(int8_t v) { wheel += v; }
void blehid_unpair_all(void) { unpaired++; }
bool wifi_is_connected(void) { return !ap; }
bool wifi_ap_is_active(void) { return ap; }
const char *wifi_ap_get_ssid(void) { return "SmartKnob-5A28"; }
void wifi_ap_get_ip_str(char *s, int n) { snprintf(s,n,"192.168.4.1"); }
void wifi_get_ip_str(char *s, size_t n) { snprintf(s,n,"192.168.1.2"); }
bool mqtt_ha_is_connected(void) { return connected; }
bool mqtt_ha_is_configured(void) { return true; }
void mqtt_ha_publish_cmd(const char *name, const char *cmd) {}
bool mqtt_ha_publish_action(int i, const char *act) { actions++; return true; }
bool mqtt_ha_publish_level(const char *key, int v) { level_count++; level = v; return !fail_publish; }
static int devices=2;
static bool unusual;
static hass_state_t reports[HASS_MAX_DEVICES]={{-2,-1,-1,0},{-2,-1,-1,0}};
static unsigned cfg_generation;
unsigned hass_cfg_generation(void){ return cfg_generation; }
hass_state_t hass_state_get(int id){return reports[id-1];}
int hass_cfg_load(hass_device_cfg_t *out, int max) {
    out[0] = (hass_device_cfg_t){"卧室灯", HASS_TYPE_LIGHT,1};
    out[1] = (hass_device_cfg_t){"客厅空调", HASS_TYPE_AC,2};
    if (unusual) {
        strcpy(out[0].name, "WWWWWWWWWWWWWWWWWW");
        strcpy(out[1].name, "榕树🌿");
    }
    assert(max >= devices);
    for (int i=2; i<devices; i++) {
        out[i]=(hass_device_cfg_t){"客厅落地台灯", HASS_TYPE_LIGHT, i+1};
        reports[i]=(hass_state_t){0,-1,-1,1};
    }
    return devices;
}
static app_env_t indoor = {700,-0.5f,50,true};
void app_state_get_env(app_env_t *v) { *v = indoor; }
static int gap;
uint32_t env_hist_sequence(void) { return sample_count + gap; }
int env_hist_snapshot(env_sample_t *v, bool day, uint32_t *seq) {
    history_reads++;
    *seq = env_hist_sequence();
    uint32_t now = esp_timer_get_time()/1000000;
    for (int k=0;k<sample_count;k++)
        v[k]=(env_sample_t){700+k,-5+k,500+k,now-(sample_count-1-k)*60-(k<60?gap:0)};
    return sample_count;
}
static void read_touch(lv_indev_t *i, lv_indev_data_t *d) {
    d->point = (lv_point_t){x,y};
    d->state = touch ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
/* Capture the actual partial RGB565 flushes, before the SPI byte swap. */
static uint16_t screen[320][240];
static void check_labels(lv_obj_t *obj,const char *frame) {
    if (lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN) || !lv_obj_is_visible(obj)) return;
    if (lv_obj_check_type(obj,&lv_label_class) && lv_obj_get_style_text_opa(obj,0)>0) {
        lv_area_t box;
        lv_obj_get_coords(obj,&box);
        if (box.y1>=24 && box.y2<=319 && (box.x1<0 || box.x2>=240)) {
            fprintf(stderr,"%s: label crosses edge %d..%d %s\n",frame,box.x1,box.x2,lv_label_get_text(obj));
            assert(0);
        }
    }
    for (uint32_t i=0;i<lv_obj_get_child_count(obj);++i) check_labels(lv_obj_get_child(obj,i),frame);
}
static void capture(const char *name) {
    lv_refr_now(NULL);
    check_labels(pm_top()->root,name);
    FILE *file = fopen(name, "wb");
    assert(file && fwrite(screen, 1, sizeof screen, file) == sizeof screen);
    fclose(file);
}
static void flush(lv_display_t *d, const lv_area_t *area, uint8_t *buf) {
    int bytes = (area->x2 - area->x1 + 1) * 2;
    assert(area->x1 >= 0 && area->y1 >= 0 && area->x2 < 240 && area->y2 < 320);
    for (int row=area->y1; row<=area->y2; ++row, buf+=bytes)
        memcpy(&screen[row][area->x1], buf, bytes);
    frames++; lv_display_flush_ready(d);
}
static int plot_pixels(int first, int last) {
    uint16_t ink = lv_color_to_u16(lv_color_hex(XK_COLOR_HOME));
    int pixels = 0;
    for (int row=228; row<310; ++row)
        for (int col=first; col<=last; ++col) pixels += screen[row][col]==ink;
    return pixels;
}
static void advance(int ms) {
    for (int i=0; i<ms; i+=5) { lv_tick_inc(5); lv_timer_handler(); }
}
static void tap(int a, int b) {
    x = a; y = b; touch = true; advance(80); touch = false; advance(80);
}
static void swipe(int dx, int dy) {
    touch=true; x=120; y=160; advance(75);
    for(int i=0;i<20;i++) {x+=dx/4;y+=dy/4;advance(10);}
    touch=false;advance(350);
}
static void input(int steps, int delay) {
    event = (knob_event_t){steps ? KNOB_EVENT_ROTATE : KNOB_EVENT_PRESS, steps, (uint32_t)(esp_timer_get_time()/1000)};
    pending = true; pos += steps; advance(delay);
}
static void press(void) { input(0,350); }
static void finish_press(knob_event_type_t type) {
    event = (knob_event_t){type, 0, lv_tick_get()}; pending=true; advance(60);
}
static void click(bool held) {
    input(0,held ? 650 : 80);
    finish_press(held ? KNOB_EVENT_LONG : KNOB_EVENT_SHORT);
}
static void flick(void) {
    for(int k=0;k<10;k++) input(-1,30);
    advance(350);
}
static void rotate(int n) { input(n,450); }
#define PAGE(name) do { extern const page_ops_t pg_##name##_ops; \
    assert(!pm_busy() && pm_top()->ops == &pg_##name##_ops); } while(0)

int main(void) {
    setbuf(stdout,NULL);
    lv_init();
    lv_display_t *display = lv_display_create(240,320);
    static uint16_t buf[240*32];
    lv_display_set_buffers(display,buf,NULL,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display,flush);
    lv_indev_t *i = lv_indev_create();
    lv_indev_set_type(i,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(i,read_touch);
    smartknob_ui_init();
    PAGE(startup); press(); PAGE(startup); advance(350); capture("boot.rgb565");
    advance(1750); PAGE(tcal); press(); PAGE(tcal); capture("touch.rgb565");
    assert(mode==MOTOR_MODE_UNBOUND_NO_DETENTS);
    rx=ry=1500;
    for(int k=0;k<4;k++) tap(120,120);
    assert(!cal); PAGE(tcal);
    for (int k=0;k<4;k++) {
        rx = (k==0 || k==3) ? 3500 : 500; ry = k<2 ? 600 : 3400;
        tap(110,120);
    }
    advance(1300);
    printf("Four 80 ms calibration taps accepted = %d\n",cal);
    assert(cal);
    PAGE(menu); capture("menu.rgb565");
    pm_replace(PAGE_TCAL); advance(350); rotate(11); PAGE(tcal);
    rotate(1); PAGE(menu);
    input(0,125); tap(120,183); advance(100);
    PAGE(pcdial); assert(!media_count);
    finish_press(KNOB_EVENT_LONG); assert(!media_count && stored_mode==-1); capture("dial.rgb565");
    lv_obj_t *hint=lv_obj_get_child(pm_top()->root,-1);
    lv_area_t rect; lv_obj_get_coords(hint,&rect);
    assert(rect.x1>=0 && rect.x2<240 && rect.y1>=264 && rect.y2<320);
    rotate(1); assert(usage==HID_CONSUMER_VOLUME_UP);
    rotate(-1); assert(usage==HID_CONSUMER_VOLUME_DOWN);
    click(false); PAGE(pcdial); assert(usage==HID_CONSUMER_PLAY_PAUSE && media_count==3);
    click(true); assert(stored_mode==2 && media_count==3);
    rotate(3); assert(wheel==-3);
    click(true); assert(stored_mode==3);
    rotate(45); assert(dial==45); capture("dial-hold.rgb565");
    tap(120,175); assert(usage==HID_CONSUMER_PLAY_PAUSE);
    touch=true; advance(700); assert(pressed); click(false); PAGE(pcdial);
    input(-12,150); PAGE(pcdial); assert(dial==33);
    touch=false; advance(80); assert(!pressed);
    swipe(-16,0); PAGE(pcdial); assert(usage==HID_CONSUMER_VOLUME_DOWN);
    swipe(0,-16); PAGE(pcdial); assert(wheel==-1);
    tap(110,70); assert(stored_mode==0);
    rotate(1); assert(usage==HID_CONSUMER_SCAN_NEXT);
    tap(40,95); assert(usage==HID_CONSUMER_SCAN_PREV && stored_mode==0);
    tap(199,95); assert(usage==HID_CONSUMER_SCAN_NEXT && stored_mode==0);
    tap(41,185); assert(usage==HID_CONSUMER_SCAN_PREV);
    tap(199,185); assert(usage==HID_CONSUMER_SCAN_NEXT);
    int n=media_count;
    flick(); PAGE(menu); assert(media_count==n);
    press(); PAGE(pcdial); rotate(-1);
    assert(media_count==n+1 && usage==HID_CONSUMER_SCAN_PREV);
    n=media_count; connected=false; click(false); assert(media_count==n); advance(550); capture("offline.rgb565");
    click(true); assert(stored_mode==1); flick(); PAGE(menu);
    connected=true; press(); PAGE(pcdial);
    input(-4,50);input(-6,400); PAGE(menu); assert(media_count==n);
    for(int k=0;k<2;k++) {
        press(); PAGE(pcdial); click(true); flick(); PAGE(menu);
        assert(dial==33 && wheel==-1 && media_count==n);
    }
    tap(110,160); advance(350); PAGE(pcdial);
    input(-9,60); PAGE(pcdial); assert(dial==33);
    advance(170); PAGE(pcdial); assert(dial==24);
    /* 连续慢转：第 10 格距第一格 450 ms，不应退出，所有格数最终交付。 */
    for (int k=0;k<10;k++) input(-1,50);
    advance(180); PAGE(pcdial); assert(dial==14);
    input(-3,40);connected=false;advance(60);connected=true;advance(150);assert(dial==14);
    tap(12,10); advance(350); PAGE(menu);
    puts("Knob confirm, S-Dial short/hold, persistent mode, offline and four clean exits passed");
    input(1,30); press(); PAGE(playground); capture("feel.rgb565");
    seen_modes=0;
    for (int k=0;k<13;k++) {
        tap(120,160);
        if (mode==MOTOR_MODE_AUTO_RETURN_CENTER) {
            offset=-30; advance(100); capture("return.rgb565");
            assert(screen[85][168]==lv_color_to_u16(lv_color_hex(XK_COLOR_MEDIA)));
            offset=0;
        } else if (mode==MOTOR_MODE_UNBOUND_NO_DETENTS) {
            rotate(9); capture("free.rgb565");
            assert(screen[168][216]==lv_color_to_u16(lv_color_hex(XK_COLOR_MEDIA)));
        } else if (mode==MOTOR_MODE_UNBOUNDED_DETENTS) {
            pos=INT32_MIN; advance(100); capture("minpos.rgb565"); pos=0;
        } else if (mode==MOTOR_MODE_ADJUSTER) {
            pos=14; offset=-5; advance(100); capture("limit.rgb565"); offset=0;
        }
        input(-11,50);
    }
    assert(seen_modes==0x1fff); press(); PAGE(menu); puts("13 modes passed");
    rotate(1); capture("selected.rgb565"); press(); PAGE(hass); capture("home.rgb565");
    tap(110,160); assert(mode==MOTOR_MODE_ON_OFF);
    reports[0]=(hass_state_t){1,-1,-1,1}; advance(550);assert(pos==1 && !actions); capture("light.rgb565");
    reports[0]=(hass_state_t){0,-1,-1,2}; advance(550);assert(pos==0 && !actions);
    capture("light-off.rgb565");
    tap(120,124); assert(actions==0);
    rotate(1); assert(actions==1); press(); PAGE(hass);
    rotate(1); tap(110,160); assert(mode==MOTOR_MODE_ADJUSTER);
    capture("unsynced.rgb565");
    reports[1]=(hass_state_t){1,24,2,3};advance(550);assert(pos==8 && !level); capture("climate.rgb565");
    rotate(8); assert(level==30);
    int previous_pos = pos; tap(120,165); assert(actions==1 && pos==previous_pos); /* Temperature area never toggles power. */
    tap(120,226); assert(pos==2); rotate(5); assert(level==3);
    tap(120,100); assert(pos==14);
    tap(99,258); advance(300); assert(pos==1 && level==1 && actions==1);
    reports[1]=(hass_state_t){1,30,1,4}; advance(550); capture("fan.rgb565");
    tap(202,54); assert(actions==2);
    tap(120,289); assert(actions==2);
    press(); cfg_generation++; advance(900); PAGE(hass);
    tap(110,160); assert(mode==MOTOR_MODE_ON_OFF);
    tap(120,220); assert(actions==3);
    press();
    devices=1; cfg_generation++; advance(950);
    rotate(4); tap(120,160); assert(mode==MOTOR_MODE_ON_OFF);
    connected=false; advance(600); tap(120,220); assert(actions==3);
    press(); connected=true;
    devices=6; cfg_generation++; advance(950); capture("devices.rgb565");
    rotate(-1); tap(120,160); assert(mode==MOTOR_MODE_ON_OFF);
    press(); rotate(2); tap(120,160); assert(mode==MOTOR_MODE_ADJUSTER);
    connected=false; advance(550); tap(200,54); tap(180,260); advance(500);
    assert(level==1 && actions==3);
    connected=true; advance(550);
    reports[1]=(hass_state_t){1,24,0,5}; advance(550);
    reports[1]=(hass_state_t){1,24,-1,6}; advance(550);
    int prior_levels=level_count;
    tap(40,255); advance(300); assert(level_count==prior_levels+1 && level==0);
    /* A rejected MQTT publish must not reappear on every timer tick or exit. */
    fail_publish=1;
    tap(190,255); advance(950);
    capture("rejected.rgb565");
    lv_obj_t *ctrl=lv_obj_get_child(pm_top()->root,-1);
    assert(!strcmp(lv_label_get_text(lv_obj_get_child(ctrl,1)), "发送失败"));
    assert(level_count==prior_levels+2 && pos==0);
    fail_publish=0;
    tap(120,105); assert(pos==8);
    connected=false; advance(550); rotate(4);
    connected=true; advance(550); assert(pos==8);
    rotate(1); assert(level==25 && level_count==prior_levels+3);
    advance(6600); assert(pos==8);
    capture("unconfirmed.rgb565");
    assert(!strcmp(lv_label_get_text(lv_obj_get_child(ctrl,1)), "未确认"));
    press(); unusual=true; cfg_generation++; advance(950);
    capture("long-devices.rgb565");
    rotate(1); tap(110,160); advance(400); capture("fallback.rgb565");
    ctrl=lv_obj_get_child(pm_top()->root,-1);
    assert(!strcmp(lv_label_get_text(lv_obj_get_child(ctrl,0)), "空调 · 02"));
    press(); press(); PAGE(menu); puts("HA 1/2/6, power isolation, direct fan, offline and remote sync passed");
    rotate(1); press(); PAGE(env);
    for (int n=0;n<=120;n+=n<2?1:59) {
        sample_count=n; advance(1350);
        if (!n) {capture("empty-history.rgb565"); assert(!plot_pixels(51,223));}
        if (n==1) {capture("first-sample.rgb565"); assert(plot_pixels(210,223)>5);}
        tap(110,260); rotate(1);
    }
    assert(history_reads>=5); capture("env.rgb565");
    gap=1200; advance(1200); capture("gap.rgb565");
    assert(plot_pixels(60,109)>0 && !plot_pixels(114,129) && plot_pixels(140,220)>0);
    gap=0; advance(1200);
    /* Sample an interior point of the badge, outside the text and rounded edge. */
    const uint16_t levels[] = {999, 1000, 2499, 2500, 5000, 0, 700};
    const uint32_t colors[] = {XK_COLOR_OK, XK_COLOR_AMBER, XK_COLOR_AMBER,
                               XK_COLOR_ALERT, XK_COLOR_ALERT, XK_COLOR_FAINT, XK_COLOR_OK};
    for (unsigned sample=0; sample<sizeof levels / sizeof levels[0]; ++sample) {
        indoor.co2_ppm = levels[sample];
        indoor.has_data = levels[sample] != 0;
        advance(1350);
        assert(screen[35][172] == lv_color_to_u16(lv_color_hex(colors[sample])));
        if (sample == 1) capture("caution.rgb565");
        if (sample == 3) capture("alert.rgb565");
        if (sample == 5) capture("no-data.rgb565");
    }
    puts("RGB565 environment badge thresholds and recovery passed");
    for (int k=0;k<10;k++) input(-1,150);
    advance(300); printf("Slow rotation depth = %d\n",pm_depth());
    PAGE(env);
    rotate(1);
    for (int k=0;k<10;k++) input(-1,30);
    advance(350);
    PAGE(menu); puts("Environment passed");
    rotate(1); capture("system-focus.rgb565"); press(); PAGE(setting); capture("settings.rgb565");
    int before=saved;
    display_set_brightness(83); advance(650);
    tap(110,160); assert(pos==83);
    rotate(-5); assert(brightness==78 && applied==83);
    display_set_brightness(60); press(); assert(brightness==60 && applied==60);
    tap(110,160); rotate(-5); display_set_brightness(72);
    tap(110,160); assert(saved==before && pos==72);
    capture("settings-changed.rgb565"); press();
    display_set_brightness(100);
    tap(110,160);
    not_ready=1; input(-90,300); assert(brightness==100);
    not_ready=0; pos=100; rotate(-36); assert(brightness==64); capture("brightness.rgb565");
    failed_save=1; tap(110,160); assert(saved==before);
    failed_save=0;
    press(); assert(brightness==100 && saved==before);
    tap(110,160); rotate(-25); tap(110,160); assert(brightness==75 && saved==before+1);
    rotate(1); tap(110,160); rotate(2); capture("timeout.rgb565"); tap(110,160); assert(timeout==240);
    rotate(1); tap(110,160); rotate(1); rotate(-1); tap(110,160); assert(!unpaired);
    advance(4050); tap(110,160); assert(!unpaired);
    tap(110,160); assert(unpaired==1);
    rotate(1); tap(110,160); assert(!cleared);
    failed_save=1; tap(110,160); advance(700); assert(!cleared && !restarted);
    failed_save=0; tap(110,160); tap(110,160); advance(700);
    assert(cleared==1 && restarted==1);
    press(); PAGE(menu); puts("Settings passed");
    rotate(1); press(); PAGE(sysinfo); capture("info.rgb565");
    tap(110,270); advance(350); PAGE(factory); capture("factory.rgb565");
    tap(110,50); tap(110,150); advance(550); capture("diagnostic.rgb565"); press(); PAGE(factory);
    tap(110,95); assert(rgb==0xff0000);
    tap(110,95); assert(rgb==0x00ff00);
    tap(110,95); assert(rgb==0x0000ff);
    int old=shakes; tap(110,138); assert(shakes>old);
    indoor=(app_env_t){12345,-12.5f,100,true};
    for (int k=3;k<6;k++) {
        tap(110,50+44*k); advance(600);
        if(k==4) capture("factory-env.rgb565");
    }
    press(); PAGE(sysinfo); assert(rgb==0);
    press(); PAGE(menu); puts("Factory passed");
    ap=true; advance(850); PAGE(apcfg); capture("wifi.rgb565");
    ap=false; advance(850); PAGE(menu);
    ap=true; advance(850); PAGE(apcfg); press(); advance(900); PAGE(menu);
    assert(ap); pm_push(PAGE_SYSINFO); advance(850); PAGE(sysinfo); capture("ap-address.rgb565");
    press(); PAGE(menu); ap=false; advance(800);
    ap=true; advance(900); PAGE(apcfg);
    ap=false; advance(900); PAGE(menu);
    for (int k=0;k<10;k++) {
        pm_push(PAGE_ENV); advance(350); PAGE(env);
        input(0,40); input(0,350); PAGE(menu);
    }
    pm_push(PAGE_ENV); advance(350); swipe(16,0); PAGE(menu);
    pm_push(PAGE_ENV); advance(350); tap(12,10); advance(350); PAGE(menu);
    rotate(1); press(); PAGE(pcdial); tap(12,10); advance(350); PAGE(menu);
    rotate(-1); press(); PAGE(sysinfo); press(); PAGE(menu);
    swipe(0,-16); advance(600); PAGE(menu);
    press(); assert(pm_depth()==2);
    if (pm_top()->ops->on_click) flick(); else press();
    PAGE(menu);
    for(int i=0; i<6; ++i) {
        rotate(1);
        lv_obj_t *list=lv_obj_get_child(pm_top()->root,-1);
        int row=lv_obj_get_scroll_y(list) / UI_ROW_H + 1;
        lv_obj_t *current=lv_obj_get_child(list,row);
        assert(lv_obj_has_state(lv_obj_get_child(current,0),LV_STATE_CHECKED));
        assert(lv_obj_get_y(current) - lv_obj_get_scroll_y(list) == UI_ROW_H);
        const uint32_t accent[] = {XK_COLOR_MEDIA, XK_COLOR_MEDIA, XK_COLOR_HOME,
                                   XK_COLOR_HOME, XK_COLOR_SYSTEM, XK_COLOR_SYSTEM};
        /* Sample inside the selected icon tile, away from the line-art glyph. */
        assert(screen[160][25] == lv_color_to_u16(lv_color_hex(accent[row % 6])));
    }
    puts("Swipe, menu rollover, centered focus and six menu colors passed");
    /* Repeat all six menu routes, including dynamically rebuilt lists. */
    lv_mem_monitor_t baseline, end;
    int commands=media_count+actions+level_count;
    const page_id_t paths[]={PAGE_PCDIAL,PAGE_PLAYGROUND,PAGE_HASS,PAGE_ENV,PAGE_SETTING,PAGE_SYSINFO};
    for (int pass=0;pass<11;pass++) {
        for (unsigned j=0;j<6;j++) {
            pm_push(paths[j]); advance(300);
            assert(!pm_busy() && pm_top()->id==paths[j]);
            if (paths[j]==PAGE_HASS) {
                devices=1+pass%6; cfg_generation++; advance(900); PAGE(hass);
                tap(110,160); press(); PAGE(hass);
            }
            if (paths[j]==PAGE_SYSINFO) {
                tap(110,270); advance(300); PAGE(factory); press(); PAGE(sysinfo);
            }
            tap(12,10); advance(360); PAGE(menu);
            assert(lv_mem_test()==LV_RESULT_OK);
        }
        if(!pass) lv_mem_monitor(&baseline);
    }
    lv_mem_monitor(&end);
    printf("UI stress: 66 routes, LVGL free bytes after warmup %zu, final %zu\n",baseline.free_size,end.free_size);
    assert(end.free_size+1024 >= baseline.free_size);
    assert(commands==media_count+actions+level_count);
    assert(frames>0);
    printf("11 LVGL pages, %d flushes\n",frames);
    lv_deinit();
    return 0;
}
