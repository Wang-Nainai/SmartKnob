/* Run the real storage and report parsers against a RAM-backed NVS. */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
static char blob[256];
static int64_t fake_now;
static unsigned random_id;
static int lock;
typedef int portMUX_TYPE, nvs_handle_t, esp_err_t;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) assert(!lock++)
#define portEXIT_CRITICAL(p) assert(--lock==0)
#define ESP_OK 0
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define esp_timer_get_time() fake_now
#define esp_random() (++random_id)
#define nvs_open(ns,m,h) (*(h)=1,0)
#define nvs_close(h) ((void)(h))
#define nvs_commit(h) 0
#define nvs_set_str(h,k,s) (strcpy(blob,s),0)
#define nvs_get_str(h,k,s,len) (strlen(blob)<*(len)?(strcpy(s,blob),0):-1)
#include "../components/hass_cfg/hass_cfg.c"

static bool report(const char *topic,const char *value)
{
    return hass_state_receive(topic,strlen(topic),value,strlen(value));
}
int main(void)
{
    hass_device_cfg_t list[6];
    assert(hass_cfg_load(list,6)==4 && list[3].id==4);
    strcpy(blob,"Bed,light\nOffice,ac\n");
    assert(hass_cfg_load(list,6)==2 && list[1].id==2);
    hass_state_reset();
    const char *topic="smartknob/state/dev2";
    assert(hass_state_get(2).power==-2);
    assert(report(topic,"1|26|0|123456"));
    hass_state_t s=hass_state_get(2);
    assert(s.seq && s.power==1 && s.temp==26 && s.fan==0 && s.probe==123456);
    assert(!report(topic,"2|26|1") && !report(topic,"1|15|1") && !report(topic,"1|26|4"));
    assert(!report(topic,"1|26|1|-1") && !report(topic,"1|26|1|1234abc"));
    assert(!report("smartknob/state/dev3","1|26|0"));
    assert(!report("smartknob/state/dev2a","1|26|0"));
    assert(report(topic,"-1|-1|-1|0") && hass_state_get(2).power==-1);
    assert(hass_state_get(2).probe==123456);
    fake_now+=75000000;
    assert(hass_state_get(2).power==-2);
    assert(hass_cfg_save("AC,ac,2\nBed,light,1\nHall,light,0"));
    assert(hass_cfg_load(list,6)==3 && list[0].id==2 && list[1].id==1 && list[2].id==100000001);
    assert(report(topic,"0|24|2") && hass_state_get(list[0].id).temp==24);
    assert(!hass_cfg_save("X,light,1\nY,light,1"));
    assert(!hass_cfg_save("X,light,1\nX,light,0"));
    assert(!hass_cfg_save("X,light,2"));
    assert(!hass_cfg_save("X,light,1\nbad"));
    assert(hass_cfg_save("Hall,light,100000001\nExtra,ac,0"));
    assert(!report(topic,"1|26|0") && hass_cfg_generation()==2);
    assert(hass_cfg_load(list,6)==2 && list[1].id==100000002);
    assert(hass_cfg_save("A,ac,0\nB,ac,0\nC,ac,0\nD,ac,0\nE,ac,0\nF,ac,0"));
    assert(hass_cfg_load(list,6)==6);
    assert(!hass_cfg_save("A,ac,0\nB,ac,0\nC,ac,0\nD,ac,0\nE,ac,0\nF,ac,0\nG,ac,0"));
    puts("HA: migration, identity, reorder, deletion, reports, probes and expiry passed");
}
