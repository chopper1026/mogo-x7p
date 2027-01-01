// SPDX-License-Identifier: GPL-3.0-only
// Exercise the RT adapter with a scripted D40-N. No network or SDK required.
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
typedef int rt_err_t,rt_bool_t,rt_base_t,rt_wlan_dev_event_t;
typedef uint32_t rt_uint32_t;
typedef uint8_t rt_uint8_t;
enum {RT_EOK,RT_ERROR,RT_EIO,RT_EBUSY,RT_EINVAL,RT_TRUE,RT_FALSE=0,
      RT_WLAN_DEV_EVT_CONNECT=10,RT_WLAN_DEV_EVT_CONNECT_FAIL,RT_WLAN_DEV_EVT_DISCONNECT,
      SECURITY_WEP_PSK,SECURITY_WEP_SHARED, WIFI_MODE_STA, WIFI_STA_STATUS_CONNECTED,
      WLAN_CANCEL_JOIN=2,WLAN_ROLE_STA=1,AIC_MAX_SSID_LEN=32,AIC_MAX_PASSWD_LEN=64};
struct rt_wlan_device {int unused;};
struct rt_sta_info {
    struct {int len; char val[65];} ssid,key;
    uint8_t bssid[6];
    int security;
};
static unsigned enabled_roles=WLAN_ROLE_STA, busy_operations,cancelled_operations,operation_owner;
static int starts,stops,events,last_event,stop_rc,callback,mode;
static bool suppress_disconnect,ap_started,cancel,drop_link;
static int powersave_level[2];
static int results[2];
static uint8_t filter[6];
static struct rt_sta_info sta={.ssid={4,"demo"},.key={8,"test-key"},.bssid={2,0,0,0,0,1}};
#define rt_hw_interrupt_disable() 0
#define rt_hw_interrupt_enable(x) ((void)(x))
#define rt_thread_self() 1
#define adapter_index(wlan) 0
#define validate_key(s,k) 0
#define refresh_stack_mac(wlan) ((void)0)
#define adapter_sta_status 1
#define RT_NULL 0
static void rt_wlan_dev_indicate_event_handle(struct rt_wlan_device *dev,int event,int data) {
    events++;
    last_event=event;
}
static int wifi_switch_mode(int m) {mode=m;return 0;}
static void aic_wifi_sta_status_cb_set(int cb) {callback=cb;}
static void aci_wifi_set_sta_connect_bssid(uint8_t *mac) {memcpy(filter,mac,6);}
static int aic_wifi_start_sta(uint8_t *ssid,uint8_t *key,int timeout) {
    assert(starts<2 && callback && mode==WIFI_MODE_STA && busy_operations==WLAN_CANCEL_JOIN);
    assert(!memcmp(filter,sta.bssid,6) && !strcmp((char*)ssid,"demo") && !strcmp((char*)key,"test-key"));
    if (cancel) cancelled_operations|=WLAN_CANCEL_JOIN;
    return results[starts++];
}
static int aic_wifi_stop_sta(void) {
    assert(suppress_disconnect && !memcmp(filter,(uint8_t[6]){0},6));
    callback=mode=0;
    stops++;
    return stop_rc;
}
static int aic_wifi_get_sta_status(void) { return drop_link?0:WIFI_STA_STATUS_CONNECTED; }
#include "join.inc"
static int run(int first,int second) {
    starts=stops=events=0;
    results[0]=first;
    results[1]=second;
    struct rt_wlan_device wlan={0};
    int rc=adapter_join(&wlan,&sta);
    assert(!busy_operations && !suppress_disconnect && mac_is_zero(filter));
    assert(events==1 && last_event==(rc?RT_WLAN_DEV_EVT_CONNECT_FAIL:RT_WLAN_DEV_EVT_CONNECT));
    return rc;
}
int main(void) {
    assert(!run(0,0) && starts==1 && !stops);
    assert(!run(-9,0) && starts==2 && stops==1);
    assert(run(-9,-9) && starts==2 && stops==2);
    assert(run(-7,0) && starts==1 && stops==1);
    assert(run(-12,0) && starts==1 && !stops);
    stop_rc=-1;
    assert(run(-9,0) && starts==1 && stops==1);
    stop_rc=0;
    drop_link=true;
    assert(run(0,0) && starts==1 && stops==1);
    drop_link=false;
    cancel=true;
    assert(run(-9,0)==-RT_EBUSY && starts==1 && stops==1);
    assert(run(0,0)==-RT_EBUSY && starts==1 && stops==1);
}
