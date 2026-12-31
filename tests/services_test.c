/* Exercise actual service handlers and drivers against deterministic host interfaces. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "../components/webcfg/form.h"
#include "../components/hass_cfg/include/hass_cfg.h"
typedef int esp_err_t;
#include "../components/blehid/include/blehid.h"
#include "../components/motor/include/motor.h"
#include "../components/scd40/include/scd40.h"
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_CRC -2
#define ESP_LOGI(...) ((void)TAG)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define CONFIG_SCD40_POLL_INTERVAL_MS 2000
typedef int portMUX_TYPE, _lock_t;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) assert(!(*(m))++)
#define portEXIT_CRITICAL(m) assert(--(*(m))==0)
#define _lock_acquire portENTER_CRITICAL
#define _lock_release portEXIT_CRITICAL
static int64_t now;
static int64_t esp_timer_get_time(void) {return now;}
#include "../components/app_state/app_state.c"

static unsigned pwm_duty, flushes, lcd_fail;
#define ledc_set_duty(m,c,v) (pwm_duty=(v))
#define ledc_update_duty(...) ((void)0)
typedef int lv_display_t, esp_lcd_panel_handle_t;
typedef struct {int x1,x2,y1,y2;} lv_area_t;
#define lv_display_get_user_data(d) (*(d))
#define lv_draw_sw_rgb565_swap(p,n) assert((n)==4 && (p))
#define esp_lcd_panel_draw_bitmap(h,...) ((void)(h), lcd_fail)
#define lv_display_flush_ready(d) (++flushes)
#define pdMS_TO_TICKS(n) (n)
#define vTaskDelay(n) ((void)(n))
static bool s_connected=true, s_dial_down;
static int proto_mode_val=1;
enum {h_dial_report=1,h_mouse_report,h_consumer_report};
static uint8_t reports[64][4];
static int sent;
static void notify(int handle, const uint8_t *data, size_t len) {
    assert(sent<64 && len<=4 && handle>0);
    memcpy(reports[sent++], data, len);
}
bool blehid_is_connected(void) { return s_connected; }
void blehid_disconnect(void) { s_connected=false; }
typedef struct { int loop_count; } rmt_transmit_config_t;
static int s_led_mux=1;
static uint8_t grb[3];
#define xSemaphoreTake(m,t) assert((m)--==1)
#define xSemaphoreGive(m) assert(++(m)==1)
#define rmt_transmit(c,e,p,n,t) ((void)(t),memcpy(grb,p,n),ESP_OK)
#define rmt_tx_wait_all_done(...) ((void)0)
#define SCD40_CMD_READ_MEAS 0xEC05
static uint8_t sensor[9];
#define i2c_master_transmit_receive(d,c,n,b,l,t) (assert((c)[0]==0xec),memcpy(b,sensor,l),0)

static int saved_fail, reset, mode, shakes, stops;
static bool ready=true, feedback=true;
bool motor_is_ready(void) { return ready; }
bool motor_feedback_enabled(void) { return ready && feedback; }
int motor_get_mode_count(void) { return MOTOR_MODE_COUNT; }
motor_mode_t motor_get_mode(void) { return (motor_mode_t)mode; }
int32_t motor_get_position(void) { return 3; }
void motor_set_mode(motor_mode_t m, int32_t count, int32_t initial) { mode=m; }
void motor_shake(int strength, int d) { shakes++; }
void motor_disable(void) { stops++; }
#define esp_restart() (++reset)
typedef int nvs_handle_t;
#define nvs_open(ns,m,h) (*(h)=1,0)
#define nvs_commit(h) ((void)(h),saved_fail)
#define nvs_close(h) ((void)(h))
#define nvs_erase_all(h) (0)
#define nvs_set_i32(h,k,v) (0)
#define webcfg_get_str(k,b,n,def) snprintf(b,n,"%s", "demo")
int hass_cfg_load(hass_device_cfg_t *b,int n) {
    b[0]=(hass_device_cfg_t){"light",HASS_TYPE_LIGHT,1};
    b[1]=(hass_device_cfg_t){"ac",HASS_TYPE_AC,2};
    return 2;
}
hass_state_t hass_state_get(int id){return (hass_state_t){1,24,0,1};}
static bool home_mock(int idx,const char *cmd) {return idx==0?!strcmp(cmd,"on"):!strcmp(cmd,"t26");}
static bool (*s_home_cb)(int,const char*)=home_mock;
static bool guard_ok=true;
#define httpd_req_get_hdr_value_str(req,key,dst,size) (strcpy(dst,guard_ok?"home":""),0)
typedef struct {char version[16];} esp_app_desc_t;
static const esp_app_desc_t app_desc={"test"};
#define esp_app_get_description() (&app_desc)
typedef struct {int rssi;} wifi_ap_record_t;
#define esp_wifi_sta_get_ap_info(p) ((p)->rssi=-50,0)
#define esp_get_free_heap_size() 65536
static bool s_mqtt;
static char s_ip[]="0.0.0.0";
typedef struct {size_t content_len; const char *body;} httpd_req_t;
static int httpd_req_recv(httpd_req_t *req,char *dst,size_t n) {
    if(n>3)n=3;
    if(n>strlen(req->body))n=strlen(req->body);
    memcpy(dst,req->body,n); req->body+=n; return (int)n;
}
static char reply[2048];
#define HTTPD_RESP_USE_STRLEN -1
#define httpd_resp_set_hdr(...) ((void)0)
#define httpd_resp_set_type(...) ((void)0)
#define httpd_resp_send_err(r,c,t) (-1)
static int httpd_resp_send(httpd_req_t *r,const char *s,int n) {
    if(n>=2 && (unsigned char)s[0]==0x1f && (unsigned char)s[1]==0x8b) {
        FILE *f=fopen("page.gz","wb"); assert(f);
        assert(fwrite(s,1,n,f)==(size_t)n); fclose(f);
    } else {
        assert(n>=0 && n<(int)sizeof(reply));
        memcpy(reply,s,n);reply[n]=0;
    }
    return 0;
}
static int httpd_resp_sendstr(httpd_req_t *r,const char *s) {return httpd_resp_send(r,s,strlen(s));}
typedef int esp_ota_handle_t;
typedef struct {size_t size;} esp_partition_t;
static const esp_partition_t partition={16};
static int stage, aborted, writes, boot;
#define esp_ota_get_next_update_partition(p) (stage==1 ? NULL : &partition)
#define esp_ota_begin(p,n,h) (*(h)=1,stage==2)
#define esp_ota_abort(h) ((void)(h),++aborted)
#define esp_ota_write(h,b,n) (writes+=(n),stage==3)
#define esp_ota_end(h) (stage==4)
#define esp_ota_set_boot_partition(p) (++boot,stage==5)
#include "services.h"

static int api(const char *form) {
    httpd_req_t req={strlen(form),form};
    return handler_api_set(&req);
}
static void test_ota(void) {
    for(stage=1;stage<=5;stage++) {
        httpd_req_t req={8,"12345678"};
        aborted=boot=writes=0;
        assert(handler_ota(&req)!=0 && !reset);
        assert(aborted==(stage==3) && boot==(stage==5));
    }
    stage=0; aborted=boot=writes=0;
    httpd_req_t empty={0,""}, large={17,""}, cut={8,"1234"}, full={16,"1234567890abcdef"};
    assert(handler_ota(&empty)!=0 && handler_ota(&large)!=0);
    assert(handler_ota(&cut)!=0 && aborted==1 && !reset && !boot);
    writes=0;
    assert(handler_ota(&full)==0 && reset==1 && boot==1 && writes==16);
    saved_fail=1; assert(handler_factory_reset(NULL)!=0 && reset==1);
    saved_fail=0; assert(handler_factory_reset(NULL)==0 && reset==2);
    assert(handler_restart(NULL)==0 && reset==3);
}
static void test_screen(void) {
    display_set_brightness(80); assert(pwm_duty==204);
    display_preview_brightness(40); assert(pwm_duty==102 && display_get_brightness()==80);
    display_set_brightness(60); display_preview_brightness(-1); assert(pwm_duty==153);
    display_set_brightness(80);
    display_set_screen_timeout(60);
    now+=60000000; display_notify_activity(); check_backlight_timeout(); assert(pwm_duty==204);
    now+=60000000; check_backlight_timeout(); assert(pwm_duty==0);
    display_set_brightness(40); assert(pwm_duty==0);
    display_set_screen_timeout(0); assert(pwm_duty==102);
    now+=3600000000LL; check_backlight_timeout(); assert(pwm_duty==102);
    display_set_screen_timeout(1); now+=1000000; check_backlight_timeout(); assert(pwm_duty==0);
    display_notify_activity(); assert(pwm_duty==102 && !s_bl_lock);
    lv_area_t a={0,1,0,1}; lv_display_t d=0; uint8_t pixels[8]={0};
    lvgl_flush_cb(&d,&a,pixels); assert(!flushes);
    lcd_fail=1; lvgl_flush_cb(&d,&a,pixels); assert(flushes==1);
}
static void test_sensor(void) {
    app_env_t data;
    app_state_init(); app_state_get_env(&data); assert(!data.has_data);
    assert(handler_root(NULL)==0);
    assert(handler_status(NULL)==0 && strstr(reply,"\"has_data\":false"));
    sensor[0]=2;sensor[1]=188;sensor[3]=sensor[6]=128;
    for(int k=0;k<9;k+=3) sensor[k+2]=scd40_crc8(sensor+k,2);
    scd40_data_t v={0}; assert(scd40_read(&v)==0);
    assert(v.co2_ppm==700 && v.temperature_c>42.49 && v.temperature_c<42.51);
    assert(v.humidity_pct>49.99 && v.humidity_pct<50.01);
    for(int k=2;k<9;k+=3) {
        sensor[k]^=1;assert(scd40_read(&v)==ESP_ERR_INVALID_CRC);sensor[k]^=1;
    }
    app_state_set_env(700,-1.5f,45);
    now+=29999999; app_state_get_env(&data); assert(data.has_data);
    assert(handler_status(NULL)==0 && strstr(reply,"\"has_data\":true") && strstr(reply,"\"temp\":-1.5"));
    FILE *f=fopen("status.json","wb"); assert(f);
    assert(fwrite(reply,1,strlen(reply),f)==strlen(reply)); fclose(f);
    now++;app_state_get_env(&data); assert(!data.has_data);
    app_state_set_env(755,20,50);app_state_get_env(&data);assert(data.has_data && data.co2_ppm==755);
}
static void test_controls(void) {
    assert(api("action=home&value=1:L:on:light")!=0);
    s_mqtt=true;
    assert(!api("action=home&value=1:L:on:light") && !api("action=home&value=2:A:t26:ac"));
    assert(api("action=home&value=1:A:on:light")!=0 && api("action=home&value=1:L:t26:light")!=0);
    assert(api("action=home&value=3:L:on:light")!=0 && api("action=home&value=1:L:on:stale")!=0);
    guard_ok=false; assert(api("action=home&value=1:L:on:light")!=0);
    assert(!api("action=brightness&value=999") && display_get_brightness()==100);
    saved_fail=1;
    assert(api("action=brightness&value=50")!=0 && display_get_brightness()==100);
    saved_fail=0;
    assert(!api("action=timeout&value=88") && display_get_screen_timeout()==1800);
    assert(api("action=timeout&value=-1")!=0);
    assert(!api("action=motor_mode&value=12") && mode==12);
    assert(api("action=motor_mode&value=13")!=0 && mode==12);
    assert(!api("action=shake") && shakes==1);
    assert(!api("action=estop") && stops==1);
    assert(!api("action=led&value=FA190b") && grb[0]==25 && grb[1]==250 && grb[2]==11);
    assert(api("action=led&value=FA19ZZ")!=0);
    led_set_hsv(360,255,255);assert(!grb[0] && grb[1]==255 && !grb[2]);
    led_set_hsv(120,100,100);assert(grb[0]==255 && !grb[1] && !grb[2]);
    led_set_hsv(240,100,100);assert(!grb[0] && !grb[1] && grb[2]==255);
    led_off();assert(!grb[0] && !grb[1] && !grb[2]);
    assert(!api("action=hid&value=next") && sent==2 && reports[0][0]==1 && !reports[1][0]);
    assert(!api("action=hid&value=prev") && reports[2][0]==2);
    assert(!api("action=hid&value=scr_dn") && reports[4][3]==254);
    blehid_dial_button(true);blehid_dial_rotate(-1);blehid_dial_button(false);
    assert(reports[5][0]==3 && reports[6][0]==3 && reports[6][1]==156 && reports[6][2]==127);
    assert(reports[7][0]==2);
    blehid_dial_rotate(1000);assert(reports[8][1]==16 && reports[8][2]==14);
    proto_mode_val=0;blehid_dial_rotate(1);blehid_mouse_scroll(-1);assert(sent==9);
    blehid_mouse_move(2,-3);assert(reports[9][2]==253);
    assert(!api("action=ble_disc") && !s_connected);
    assert(api("action=hid&value=next")!=0 && api("action=unknown")!=0);
    ready=false;
    assert(api("action=motor_mode&value=1")!=0 && api("action=shake")!=0);
    ready=true;feedback=false;
    assert(api("action=shake")!=0);
    feedback=true;
}
int main(void) {
    test_screen(); test_sensor(); test_controls(); test_ota();
    puts("Display, sensor, freshness, LEDs, HID, HTTP, OTA and reset tests passed");
    return 0;
}
