// SPDX-License-Identifier: GPL-3.0-only
/* SDK event fixtures for the central-role state machine. No radio access. */
#include <assert.h>
#include <stdio.h>
#include "turner.h"
#include "rtthread.h"
enum { BLE_GAP_EXT_ADV_REPORT_IND=1,BLE_GAP_SCAN_START_CNF,BLE_GAP_SCAN_STOPPED_IND,
       BLE_GAP_CREATE_CONNECTION_CNF,BLE_GAP_CREATE_CONNECTION_STOP_IND,BLE_GAP_CONNECTED_IND,
       BLE_GAP_DISCONNECTED_IND,SIBLES_REGISTER_REMOTE_SVC_RSP,SIBLES_REMOTE_EVENT_IND,
       SIBLES_SEARCH_SVC_RSP,SIBLES_WRITE_REMOTE_VALUE_RSP };
enum { GAPM_STATIC_ADDR,GAPM_SCAN_TYPE_OBSERVER,GAPM_INIT_TYPE_DIRECT_CONN_EST,CM_STATUS_OK,
       CM_FLASH_PEDING,CM_ADDR_ERROR,SIBLES_WRITE,SIBLES_WRITE_NO_ERR,BOND_STATE_BONDED,ENC_STATE_ON,
       SIBLES_ERROR_REMOTE_HANDLE=65535 };
#define BLE_EVENT_REGISTER_LOW(cb,ctx)
typedef struct { uint8_t addr[6]; } bd_addr_t;
typedef struct { bd_addr_t addr; uint8_t addr_type; } ble_gap_addr_t;
typedef struct { ble_gap_addr_t addr; int8_t rssi; uint16_t length; uint8_t data[]; } ble_gap_ext_adv_report_ind_t;
typedef struct { int own_addr_type,type,dup_filt_pol,duration; struct { int scan_intv,scan_wd; } scan_param_1m; } ble_gap_scan_start_t;
typedef struct { int own_addr_type,type,conn_to; ble_gap_addr_t peer_addr;
    struct { int scan_intv,scan_wd,conn_intv_min,conn_intv_max,supervision_to,ce_len_max; } conn_param_1m;
} ble_gap_connection_create_param_t;
typedef struct { uint8_t conn_idx,role; bd_addr_t peer_addr; } ble_gap_connect_ind_t;
typedef struct { uint8_t conn_idx,reason; } ble_gap_disconnected_ind_t,ble_gap_create_connection_stop_ind_t;
typedef struct { uint16_t pointer_hdl; uint8_t prop,uuid_len,uuid[16],desc_count; uint16_t desc[]; } sibles_svc_search_char_t;
typedef struct { uint16_t hdl_start,hdl_end; uint8_t char_count; void *att_db; } sibles_svc_remote_svc_t;
typedef struct { uint8_t conn_idx,result,search_svc_len,search_uuid[16]; sibles_svc_remote_svc_t *svc; } sibles_svc_search_rsp_t;
typedef struct { uint8_t conn_idx,status; } sibles_register_remote_svc_rsp_t;
typedef struct { uint8_t result,conn_idx; } sibles_write_remote_value_rsp_t;
typedef struct { int write_type,handle,len; uint8_t *value; } sibles_write_remote_value_t;
typedef struct { uint8_t conn_idx; uint16_t handle,length; uint8_t *value; } sibles_remote_event_ind_t;
typedef int (*callback_t)(uint16_t,uint8_t *,uint16_t);
static bool bonded,encrypted,allowed=true;
static unsigned scans,starts,pairs,discovery,writes,released,drops,now;
static rt_tick_t rt_tick_get(void) { return now; }
static rt_tick_t rt_tick_from_millisecond(unsigned i) { return i; }
bool btpan_is_bluetooth_allowed(void) { return allowed; }
static int ble_gap_scan_start(ble_gap_scan_start_t *s) { assert(s->duration); scans++; return 0; }
static void ble_gap_scan_stop(void) {}
static int ble_gap_create_connection(ble_gap_connection_create_param_t *p) { assert(p->peer_addr.addr.addr[0]==23); starts++; return 0; }
static void ble_gap_cancel_create_connection(void) {}
static void connection_manager_disconnect(int i) { assert(i==2); drops++; }
static int connection_manager_delete_bond(ble_gap_addr_t addr) { return CM_STATUS_OK; }
static int connection_manager_get_bond_state(int i) { return bonded?BOND_STATE_BONDED:0; }
static int connection_manager_get_enc_state(int i) { return encrypted?ENC_STATE_ON:0; }
static void start_enc(int i) {}
static void connection_manager_create_bond(int i) { pairs++; }
static int sibles_search_service(int i,int n,uint8_t *id) { assert(n==2 && id[0]==0x12 && id[1]==0x18); discovery++; return 0; }
static int sibles_descriptor_handle_find(sibles_svc_search_char_t *ch,int id) { assert(id==0x2902); return 9; }
static int sibles_register_remote_svc(int i,int lo,int hi,callback_t cb) { return 1; }
static void sibles_unregister_remote_svc(int i,int lo,int hi,callback_t cb) { assert(lo==4 && hi==14); released++; }
static int sibles_write_remote_value(int h,int conn,sibles_write_remote_value_t *v) {
    assert(v->handle==9 && v->len==2 && v->value[0]==1 && !v->value[1]); writes++; return SIBLES_WRITE_NO_ERR;
}
#include "turner.c"
#define EVENT(id,x) turner_event(id,(uint8_t *)&(x),sizeof(x),0)
int main(void) {
    turner_state_t snapshot;
    assert(turner_scan() && !turner_scan() && scans==1);
    union { ble_gap_ext_adv_report_ind_t ad; uint8_t bytes[64]; } adv={0};
    adv.ad.addr.addr.addr[0]=23;
    adv.ad.length=5;
    memcpy(adv.ad.data,"\x04\x09" "ABC",5);
    EVENT(BLE_GAP_EXT_ADV_REPORT_IND,adv);
    EVENT(BLE_GAP_EXT_ADV_REPORT_IND,adv);
    adv.ad.length=80;
    EVENT(BLE_GAP_EXT_ADV_REPORT_IND,adv);
    turner_snapshot(&snapshot);
    assert(snapshot.count==1 && !strcmp(snapshot.peers[0].name,"ABC"));
    assert(turner_connect(snapshot.peers) && !starts);
    uint8_t ok=0;
    EVENT(BLE_GAP_SCAN_STOPPED_IND,ok);
    assert(starts==1);
    ble_gap_connect_ind_t conn={.conn_idx=2,.role=1,.peer_addr={{23}}};
    EVENT(BLE_GAP_CONNECTED_IND,conn);
    assert(!pairs);
    conn.role=0;
    EVENT(BLE_GAP_CONNECTED_IND,conn);
    assert(pairs==1);
    bonded=true;
    assert(!turner_poll() && !discovery);
    encrypted=true;
    assert(!turner_poll() && discovery==1);
    sibles_svc_search_char_t ch={.pointer_hdl=8,.prop=16,.uuid_len=2,.uuid={0x4d,0x2a}};
    sibles_svc_remote_svc_t svc={.hdl_start=4,.hdl_end=14,.char_count=1,.att_db=&ch};
    sibles_svc_search_rsp_t rsp={.conn_idx=2,.search_svc_len=2,.search_uuid={0x12,0x18},.svc=&svc};
    EVENT(SIBLES_SEARCH_SVC_RSP,rsp);
    sibles_register_remote_svc_rsp_t reg={.conn_idx=2};
    notify(SIBLES_REGISTER_REMOTE_SVC_RSP,(void *)&reg,sizeof reg);
    turner_snapshot(&snapshot);
    assert(writes==1 && !snapshot.connected);
    sibles_write_remote_value_rsp_t written={.conn_idx=2};
    EVENT(SIBLES_WRITE_REMOTE_VALUE_RSP,written);
    turner_snapshot(&snapshot);
    assert(snapshot.connected);
    uint8_t packet[8]={0,0,0x4e};
    sibles_remote_event_ind_t report={.conn_idx=1,.handle=8,.length=8,.value=packet};
    notify(SIBLES_REMOTE_EVENT_IND,(void *)&report,sizeof report);
    assert(!turner_poll());
    report.conn_idx=2;
    for (int i=0;i<2;i++) notify(SIBLES_REMOTE_EVENT_IND,(void *)&report,sizeof report);
    assert(turner_poll()==0x4e && !turner_poll());
    packet[2]=0;
    notify(SIBLES_REMOTE_EVENT_IND,(void *)&report,sizeof report);
    packet[2]=0x4e;
    notify(SIBLES_REMOTE_EVENT_IND,(void *)&report,sizeof report);
    turner_stop();
    assert(!turner_poll() && drops==1);
    ble_gap_disconnected_ind_t dis={.conn_idx=2};
    EVENT(BLE_GAP_DISCONNECTED_IND,dis);
    assert(released==1 && turner_scan());
    turner_stop();
    EVENT(BLE_GAP_SCAN_STOPPED_IND,ok);
    allowed=false;
    assert(!turner_scan() && !turner_connect(snapshot.peers));
    puts("PASS BLE scan, role isolation, encrypted HID discovery, subscriptions, key debounce and disconnect cleanup");
}
