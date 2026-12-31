#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>
#include <stdatomic.h>
#include "../components/wifi/wifi.h"
typedef int esp_err_t, nvs_handle_t, EventGroupHandle_t, EventBits_t, esp_netif_t, esp_event_base_t;
typedef struct {uint32_t addr;} esp_ip4_addr_t;
typedef struct {struct {esp_ip4_addr_t ip;} ip_info;} ip_event_got_ip_t;
typedef struct {
    struct {char ssid[32], password[64]; struct {int authmode;} threshold;} sta;
    struct {char ssid[32], password[64]; int channel,max_connection,authmode,ssid_len;} ap;
} wifi_config_t;
enum {WIFI_EVENT, IP_EVENT, WIFI_EVENT_STA_START, WIFI_EVENT_STA_DISCONNECTED, IP_EVENT_STA_GOT_IP,
      WIFI_AUTH_OPEN,WIFI_AUTH_WPA2_PSK,WIFI_MODE_STA,WIFI_MODE_APSTA,WIFI_IF_STA,WIFI_IF_AP};
#define BIT0 1
#define BIT1 2
#define ESP_OK 0
#define ESP_LOGI(tag,...) do { (void)(tag); if(0) printf(__VA_ARGS__); } while(0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define CONFIG_ESP_WIFI_SSID "12345678901234567890123456789012"
#define CONFIG_ESP_WIFI_PASS "testpass"
#define CONFIG_WIFI_AP_FALLBACK_ENABLE 1
#define CONFIG_WIFI_AP_PASSWORD ""
#define IPSTR "%u"
#define IP2STR(p) ((p)->addr)
static int group_bits, connects, fail_mode, fail_config, mem=33000, config_count;
static bool wifi_on, ap_on;
#define xEventGroupSetBits(e,mask) (group_bits|=(mask))
#define xEventGroupClearBits(e,mask) (group_bits&=~(mask))
#define xEventGroupGetBits(e) group_bits
#define xEventGroupWaitBits(...) group_bits
#define app_state_set_wifi(b) (wifi_on=(b))
#define app_state_set_ap(b,s,i) (ap_on=(b))
#define esp_wifi_connect() (++connects)
#define esp_wifi_disconnect() ((void)0)
#define esp_wifi_set_ps(p) 0
#define esp_read_mac(m,t) memset(m,0xaa,6)
#define esp_wifi_set_mode(m) ((m)==fail_mode)
#define heap_caps_get_largest_free_block(c) mem
#define nvs_open(n,m,h) (*(h)=1,-1)
#define nvs_get_str(h,k,b,n) ((void)(n))
#define nvs_close(h) ((void)(h))
#define vTaskDelay(n) ((void)0)
static int esp_wifi_set_config(int iface,wifi_config_t *cfg) {
    config_count++;
    if (iface==WIFI_IF_STA) assert(!memcmp(cfg->sta.ssid,CONFIG_ESP_WIFI_SSID,32));
    else assert(!strcmp(cfg->ap.ssid,"SmartKnob-AAAA"));
    return fail_config;
}
#include "wifi_logic.h"
int main(void) {
    (void)s_ap_netif;
    s_wifi_event=1;
    ip_event_got_ip_t ip={.ip_info.ip.addr=12};
    event_handler(NULL,WIFI_EVENT,WIFI_EVENT_STA_START,NULL); assert(connects==1);
    event_handler(NULL,IP_EVENT,IP_EVENT_STA_GOT_IP,&ip);
    assert(wifi_wait_connected(0) && wifi_on && wifi_ever_connected());
    wifi_ap_fallback_start();assert(!ap_on);
    event_handler(NULL,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,NULL);
    assert(!wifi_is_connected() && !wifi_on && connects==2);
    char buf[16];wifi_get_ip_str(buf,sizeof(buf));assert(!strcmp(buf,"0.0.0.0"));
    s_ap_switching=true;
    event_handler(NULL,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,NULL);
    event_handler(NULL,WIFI_EVENT,WIFI_EVENT_STA_START,NULL);
    assert(connects==2);s_ap_switching=false;
    wifi_reconnect_with_config();assert(config_count==1 && connects==3);
    mem=16000;wifi_ap_fallback_start();assert(!ap_on && !s_ap_switching);
    mem=33000;fail_mode=WIFI_MODE_APSTA;wifi_ap_fallback_start();
    assert(!ap_on && !s_ap_switching);
    fail_mode=0;fail_config=1;wifi_ap_fallback_start();assert(!ap_on && !s_ap_switching);
    fail_config=0;wifi_ap_fallback_start();assert(ap_on && wifi_ap_is_active());
    fail_mode=WIFI_MODE_STA;event_handler(NULL,IP_EVENT,IP_EVENT_STA_GOT_IP,&ip);
    assert(wifi_on && ap_on && wifi_ap_is_active());
    fail_mode=0;wifi_ap_fallback_stop();assert(!ap_on && !wifi_ap_is_active());
    puts("WiFi events, reconnect, 32-byte SSID, AP rollback and retry passed");
}
