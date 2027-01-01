// SPDX-License-Identifier: GPL-3.0-only
#include "wlan_service.h"
#include "portal.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>

enum { RT_WLAN_CFG_INFO_MAX=4, RT_WLAN_SCAN_CACHE_NUM=16, SECURITY_UNKNOWN=0,
       SECURITY_OPEN=1, SECURITY_WPA2_AES_PSK=2, WLAN_CANCEL_SCAN=1, WLAN_CANCEL_JOIN=2,
       WLAN_CANCEL_ALL=3, WAKE_COMMAND=1, RT_WAITING_FOREVER=-1 };
static uint32_t now,operation_epoch,auto_scan_at;
static unsigned auto_scan_delay,lease_count,cancel_mask;
static int worker=1,credentials_result,policy_result,band_result;
static bool enabled=true,automatic=true,sleep_reconnect,manual_disconnect,reset_paused,
    sleep_hold,reset_pending,policy_dirty,ap_hold,resetting,config_retry_requested,background_work;
static wlan_capabilities_t capabilities={.hotspot=true};
static wlan_hotspot_t hotspot;
static wlan_snapshot_t wlan_state;
static wlan_band_t sta_band=WLAN_BAND_2_4_GHZ;
struct rt_wlan_info {
    struct {int len; char val[33];} ssid;
    unsigned char bssid[6];
    int security,channel,rssi;
};
struct rt_wlan_cfg_info {
    struct rt_wlan_info info;
    struct {unsigned len; char val[65];} key;
};
static struct rt_wlan_info saved={.ssid={4,"demo"},.security=2,.channel=6,.rssi=-45};
static int rt_wlan_cfg_read_index(struct rt_wlan_cfg_info *cfg,int i) {
    *cfg=(struct rt_wlan_cfg_info){.info=saved};
    return !i;
}
static bool radio_enabled(void) { return enabled || lease_count || ap_hold; }
static void cancel_radio(unsigned mask) { cancel_mask=mask; }
#define take() ((void)0)
#define give() ((void)0)
#define wake(x) assert((x)==WAKE_COMMAND)
#define reset_held() false
#define system_reset_blocks_apps() false
#define update_power_permission() ((void)0)
#define ui_app_status_changed() ((void)0)
#define rt_tick_get() now
#define rt_tick_from_millisecond(x) (x)
#define published wlan_state
#include "commands.inc"
static command_t pending;
static bool working,auto_reset_requested;
static wlan_operation_t active_operation;
static wlan_network_id_t sleep_network;
static int connection_error;
#include "policy.inc"

typedef int rt_int32_t,rt_bool_t;
enum { RT_FALSE=0, WLAN_CTRL_POWER_ON=1, RT_WLAN_STATION=2, RT_WLAN_NONE=0,
       WLAN_CTRL_GET_STATE=3, WLAN_ROLE_STA=1 };
#define RT_WLAN_DEVICE_AP_NAME "wlan1"
struct wlan_control_state {int radio_enabled,active_roles,busy;};
static int reopens,station_stop_rc,low_latency_saved;
static bool low_latency_active;
static int low_latency_refs_get(void) {return 0;}
static int rt_wlan_get_mode(const char *name) {return RT_WLAN_NONE;}
static int finish_cfg_jobs(void) {return 0;}
#define RT_WLAN_DEVICE_STA_NAME "wlan0"
static bool linked,power_ready=true,interrupt_retry;
static int join_calls,busy_joins,join_result;
static bool physical_radio_ready(void) {return power_ready;}
static bool rt_wlan_is_connected(void) {return linked;}
static bool rt_wlan_ap_is_active(void) {return hotspot.active;}
static int radio_control(int op,void *arg) {
    if (op==WLAN_CTRL_GET_STATE) {
        *(struct wlan_control_state*)arg=(struct wlan_control_state){1,WLAN_ROLE_STA,0};
        return 0;
    }
    assert(op==WLAN_CTRL_POWER_ON);
    return -RT_EBUSY;
}
static int rt_wlan_set_mode(const char *name,int mode) {
    if (mode==RT_WLAN_NONE) {reopens++;return station_stop_rc;}
    return 0;
}
static bool driver_ready(void) {return true;}
static void restore_sleep_powersave(void) {}
static int run_command(command_t *c) {
    ++join_calls;
    return join_calls<=busy_joins ? -RT_EBUSY : join_result;
}
static void wait_join(unsigned ms) {
    now+=ms;
    if (interrupt_retry) ++operation_epoch;
}
#define rt_thread_mdelay(ms) wait_join(ms)
#include "retry.inc"
#undef rt_thread_mdelay
#undef published

static void test_join_busy(void) {
    command_t join={.kind=CMD_CONNECT,.reuse_password=true,.epoch=operation_epoch};
    wlan_state.available=true;
    working=true;
    const wlan_operation_t ops[]={WLAN_OP_SCAN,WLAN_OP_ENABLE,WLAN_OP_DISCONNECT};
    for (unsigned i=0;i<sizeof ops/sizeof *ops;i++) {
        active_operation=ops[i];
        assert(submit(&join)==RT_EOK && pending.kind==CMD_CONNECT && pending.reuse_password);
        assert(wlan_state.operation==WLAN_OP_CONNECT && !wlan_state.scanning);
        assert(!cancel_mask && pending.epoch==operation_epoch && !wlan_state.error);
        pending=(command_t){.kind=CMD_FORGET};
        assert(submit(&join)==-RT_EBUSY && pending.kind==CMD_FORGET);
        pending=(command_t){0};
    }
    /* Both taps during the field test landed in the automatic scan.
     * Keep that scan valid and reserve the next turn for the user. */
    active_operation=WLAN_OP_SCAN;
    background_work=true;
    uint32_t epoch=operation_epoch;
    assert(submit(&join)==RT_EOK && pending.kind==CMD_CONNECT && !pending.background);
    assert(!cancel_mask && operation_epoch==epoch && pending.epoch==epoch);
    assert(wlan_state.operation==WLAN_OP_CONNECT && !wlan_state.scanning);
    assert(submit(&join)==-RT_EBUSY && !cancel_mask && pending.reuse_password);
    pending=(command_t){.kind=CMD_CONNECT,.background=true};
    assert(submit(&join)==RT_EOK && pending.reuse_password && !pending.background);
    assert(!cancel_mask && operation_epoch==epoch);
    pending=(command_t){0};
    background_work=false;
    ap_hold=true;
    assert(submit(&join)==-RT_EBUSY && !pending.kind);
    ap_hold=false;
    active_operation=WLAN_OP_NONE;
    working=false;
    auto_reset_requested=false;
    open_retry_t retry={.epoch=operation_epoch};
    now=UINT32_MAX-200;
    open_retry_result(&retry,-RT_EBUSY,false);
    assert(retry.pending && open_retry_wait(&retry,now)==750);
    now+=750;
    assert(open_retry_due(&retry,operation_epoch,true));
    open_retry_result(&retry,-RT_EBUSY,false);
    assert(open_retry_wait(&retry,now)==1500);
    now+=1500;
    assert(open_retry_due(&retry,operation_epoch,true));
    open_retry_result(&retry,-RT_EBUSY,false);
    assert(!retry.pending);
    open_retry_result(&retry,RT_EOK,false);
    assert(!retry.attempts);
    now=0;
    busy_joins=2;
    assert(!start_and_run(&join,&retry) && now==1000 && join_calls==3);
    assert(reopens==1);
    lease_count=1;
    busy_joins=10;
    join_calls=0;
    assert(start_and_run(&join,&retry)==-RT_EBUSY && now==2000 && join_calls==3);
    assert(reopens==1);
    lease_count=0;
    station_stop_rc=-RT_EBUSY;
    assert(start_and_run(&join,&retry)==-RT_EBUSY && reopens==2 && join_calls==5);
    station_stop_rc=0;
    now=2000;
    auto_scan_delay=0;
    manual_disconnect=true;
    record_join_failure(&join,-RT_EBUSY);
    assert(auto_allowed() && !manual_disconnect && auto_scan_delay==15000 && connection_error==-RT_EBUSY);
    record_join_failure(&join,-RT_ERROR);
    assert(!auto_allowed() && manual_disconnect);
    manual_disconnect=false;
    linked=true;
    join_calls=0;
    assert(start_and_run(&join,&retry)==-RT_EBUSY && join_calls==1);
    linked=false;
    join.background=true;
    assert(start_and_run(&join,&retry)==-RT_EBUSY && join_calls==2);
    join.background=false;
    ap_hold=true;
    assert(start_and_run(&join,&retry)==-RT_EBUSY && join_calls==3);
    ap_hold=false;
    busy_joins=0;
    join_result=-RT_ERROR;
    assert(start_and_run(&join,&retry)==-RT_ERROR && join_calls==4 && now==2000);
    interrupt_retry=true;
    busy_joins=10;
    assert(start_and_run(&join,&retry)==-RT_EBUSY && join_calls==5 && now==2250);
    record_join_failure(&join,-RT_ERROR);
    assert(!manual_disconnect);
    wlan_state=(wlan_snapshot_t){0};
}

static void test_policy(void) {
    struct rt_wlan_info scan=saved;
    command_t cmd={0};
    now=UINT32_MAX-500;
    assert(auto_pick(&scan,1,NULL,true,&cmd));
    auto_connect_failed(&cmd.id);
    scan.bssid[5]=1;
    now+=14999;
    assert(!auto_pick(&scan,1,NULL,true,&cmd));
    now++;
    assert(auto_pick(&scan,1,NULL,true,&cmd));
    auto_connect_failed(&cmd.id);
    assert(!auto_pick(NULL,0,NULL,true,&cmd));
    assert(!auto_pick(NULL,0,NULL,true,&cmd));
    assert(auto_pick(&scan,1,NULL,true,&cmd));
    for (int i=0;i<5;i++) {
        auto_scan_finished();
        assert(auto_scan_delay==(i==0?15000:i==1?30000:60000));
    }
    assert(auto_allowed());
    background_work=true;
    pending=(command_t){.kind=CMD_CONNECT,.background=true};
    assert(!wlan_service_ap_acquire());
    assert(cancel_mask==3 && operation_epoch==1 && !pending.kind && !auto_allowed());
    wlan_service_ap_release();
    assert(auto_allowed());
    cancel_mask=0;
    pending=(command_t){.kind=CMD_CONNECT};
    assert(!wlan_service_ap_acquire());
    assert(!cancel_mask && operation_epoch==1 && pending.kind==CMD_CONNECT);
    wlan_service_ap_release();
    background_work=false;
    pending=(command_t){0};
    sleep_hold=true;
    assert(wlan_service_ap_acquire()==-RT_EBUSY && !ap_hold);
    sleep_hold=false;
}

typedef int epd_service_t;
typedef enum { NETWORK_WIFI,NETWORK_WIFI_AP } network_source_t;
typedef struct {unsigned address,netmask;} network_interface_snapshot_t;
typedef struct {
    char *address;
    unsigned netmask;
    epd_service_t *service;
    void (*ready)(void);
    bool (*keep_running)(void),(*accepting)(void);
    bool keep_awake;
} portal_http_config_t;
static unsigned busy_until,starts,stops,listens;
static bool active,cancelled,stop_on_delay,fail_address,reenter;
static int failures,http_failures;
static bool hotspot_requested(void);
static void request_hotspot(bool);
static void delay(unsigned ms) {
    now+=ms;
    assert(now<150000);
    if (stop_on_delay && ms==500) {
        request_hotspot(false);
        if (reenter) {
            request_hotspot(true);
            reenter=stop_on_delay=false;
        }
    }
}
#define rt_thread_mdelay(ms) delay(ms)
#define rt_hw_interrupt_disable() 0
#define rt_hw_interrupt_enable(x) ((void)(x))
#define rt_kprintf(...) ((void)0)
#define epd_service_cancelled(s) cancelled
#define epd_service_sleep_release(s) ((void)0)
#define epd_service_wait(s,t) assert(false)
#define board_power_pending() false
#define system_reset_busy() false
#define begin_work(s) true
#define credentials(ssid,password) true
#define address_text(v,s,n) strcpy(s,"local")
static bool accepting_work(void) {return true;}
static bool http_current(void) {return true;}
static bool interface_ready(network_source_t source,network_interface_snapshot_t *s) {
    *s=(network_interface_snapshot_t){1,1};
    return active && !fail_address;
}
rt_err_t wlan_service_snapshot(wlan_snapshot_t *s) {
    *s=(wlan_snapshot_t){.available=true,.enabled=enabled,.busy=now<busy_until,.hotspot.active=active};
    return 0;
}
void wlan_service_snapshot_free(wlan_snapshot_t *s) {}
rt_err_t wlan_service_radio_status(wlan_radio_status_t *r) {r->enabled=radio_enabled();return 0;}
rt_err_t wlan_service_capabilities(wlan_capabilities_t *c) {*c=capabilities;return 0;}
rt_err_t wlan_service_hotspot_start_security(const char *ssid,const char *pw,unsigned channel,bool hidden,uint32_t security) {
    assert(ap_hold && !auto_allowed() && channel==6 && !active);
    ++starts;
    if (failures-->0) return -RT_EIO;
    active=true;
    return 0;
}
#define wlan_service_concurrent_start(...) (-RT_ENOSYS)
#define wlan_service_connect(...) (-RT_EIO)
rt_err_t wlan_service_concurrent_stop(void) {++stops;active=false;return 0;}
static int portal_http_run(portal_http_config_t *config) {
    assert(config->keep_awake && active && hotspot_requested());
    ++listens;
    if (http_failures-->0) return -RT_EIO;
    config->ready();
    request_hotspot(false);
    return 0;
}
#include "worker.inc"

static void scenario(unsigned busy,int failed_ap,int failed_http,bool stop) {
    now=starts=stops=listens=0;
    busy_until=busy;
    failures=failed_ap;
    http_failures=failed_http;
    stop_on_delay=stop;
    portal_web_select(PORTAL_WEB_AP);
    request_hotspot(true);
    epd_service_t task=1;
    run(&task);
    assert(!hotspot_requested() && !ap_hold && !active && !published.url[0] && !worker_active);
    assert(auto_allowed());
}
int main(void) {
    test_policy();
    test_join_busy();
    scenario(30100,0,0,false);
    assert(starts==1 && listens==1 && now==30600);
    scenario(41000,0,0,false);
    assert(starts==1 && listens==1 && now==41500);
    scenario(0,1,0,false);
    assert(starts==2 && listens==1 && published.phase==PORTAL_OFF);
    scenario(0,3,0,false);
    assert(starts==2 && !listens && published.phase==PORTAL_ERROR && published.error==-RT_EIO);
    assert(published.failure==PORTAL_FAIL_AP);
    scenario(0,0,1,false);
    assert(starts==1 && stops==1 && listens==2 && published.phase==PORTAL_OFF);
    scenario(0,0,2,false);
    assert(starts==1 && stops==1 && listens==2 && published.phase==PORTAL_ERROR);
    assert(published.failure==PORTAL_FAIL_HTTP);
    scenario(0,1,0,true);
    assert(starts==1 && !listens && published.phase==PORTAL_OFF);
    reenter=true;
    scenario(0,2,0,true);
    assert(starts==3 && listens==1 && published.phase==PORTAL_OFF);
    fail_address=true;
    scenario(0,0,0,false);
    assert(starts==2 && stops==2 && !listens && published.failure==PORTAL_FAIL_ADDRESS);
    fail_address=false;
    scenario(90000,0,0,false);
    assert(!starts && published.error==-RT_ETIMEOUT && published.failure==PORTAL_FAIL_RADIO);
    puts("PASS Wi-Fi cooldown, AP priority, delayed join, bounded radio/HTTP retries and cancellation");
}
