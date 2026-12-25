// SPDX-License-Identifier: GPL-3.0-only
/* Central role for BLE HID page turners. The platform HID peripheral owns
 * its own links. Only the address selected in the UI can feed this client. */
#include <rtthread.h>
#include "turner.h"
#include "bt_hid_internal.h"
#include "att.h"
#include "bf0_ble_common.h"
#include "bf0_ble_gap.h"
#include "bf0_sibles.h"
#include "ble_connection_manager.h"
#include <stddef.h>

enum { INVALID_LINK=255, MAX_REPORTS=8 };
static turner_state_t state;
static uint8_t link=INVALID_LINK;
static enum { IDLE, SCAN, STOP_SCAN, DIAL, PAIR, DISCOVER, REGISTER, SUBSCRIBE, LIVE, CLOSING } phase;
static bool after_scan;
static rt_tick_t started;
static uint16_t service=SIBLES_ERROR_REMOTE_HANDLE,service_start,service_end;
static uint16_t handles[MAX_REPORTS],cccd[MAX_REPORTS];
static unsigned reports,writing,subscribed;
static uint32_t queue[8],held[MAX_REPORTS];
static unsigned head,tail;
static int notify(uint16_t event,uint8_t *data,uint16_t len);

static ble_gap_addr_t address(const turner_peer_t *p) {
    ble_gap_addr_t addr={.addr_type=p->type};
    memcpy(addr.addr.addr,p->addr,6);
    return addr;
}
/* The BLE callback and UI task only exchange bounded snapshots under the
 * scheduler lock. SDK calls and persistent writes run outside that lock. */
static void set_phase(int next) {
    phase=next;
    state.scanning=next==SCAN;
    state.connected=next==LIVE;
    state.connecting=(next==STOP_SCAN && after_scan) || (next>=DIAL && next<LIVE);
    ++state.revision;
    if (next!=LIVE) head=tail=0;
}
void turner_snapshot(turner_state_t *out) {
    rt_enter_critical();
    *out=state;
    rt_exit_critical();
    out->ready=btpan_is_bluetooth_allowed();
}
static void stop(bool failure) {
    rt_enter_critical();
    int old=phase;
    uint8_t conn=link;
    after_scan=false;
    if (failure) state.error=true;
    if (old==SCAN || old==STOP_SCAN) set_phase(STOP_SCAN);
    else if (old!=IDLE && old!=CLOSING) set_phase(CLOSING);
    rt_exit_critical();
    if (old==SCAN) ble_gap_scan_stop();
    else if (old==DIAL) ble_gap_cancel_create_connection();
    else if (conn!=INVALID_LINK && old!=CLOSING) connection_manager_disconnect(conn);
}
void turner_stop(void) { stop(false); }
bool turner_forget(const turner_peer_t *p) {
    uint8_t result=connection_manager_delete_bond(address(p));
    return result==CM_STATUS_OK || result==CM_FLASH_PEDING || result==CM_ADDR_ERROR;
}
bool turner_scan(void) {
    if (!btpan_is_bluetooth_allowed()) return false;
    rt_enter_critical();
    if (phase!=IDLE) { rt_exit_critical(); return false; }
    state.count=0;
    state.error=false;
    started=rt_tick_get();
    set_phase(SCAN);
    rt_exit_critical();
    ble_gap_scan_start_t scan={.own_addr_type=GAPM_STATIC_ADDR,.type=GAPM_SCAN_TYPE_OBSERVER,
        .dup_filt_pol=1,.duration=1200,.scan_param_1m={.scan_intv=96,.scan_wd=48}};
    if (!ble_gap_scan_start(&scan)) return true;
    rt_enter_critical();
    state.error=true;
    set_phase(IDLE);
    rt_exit_critical();
    return false;
}
static void receive_ad(const ble_gap_ext_adv_report_ind_t *ad) {
    turner_peer_t peer={.type=ad->addr.addr_type,.rssi=ad->rssi};
    memcpy(peer.addr,ad->addr.addr.addr,6);
    for (unsigned i=0;i<ad->length;) {
        unsigned size=ad->data[i++];
        if (!size || size>ad->length-i) break;
        if ((ad->data[i]==8 || ad->data[i]==9) && size>1) {
            unsigned n=size-1;
            if (n>32) n=32;
            memcpy(peer.name,ad->data+i+1,n);
            break;
        }
        i+=size;
    }
    if (!peer.name[0] || peer.type>1) return;
    rt_enter_critical();
    if (phase==SCAN && state.count<TURNER_FOUND) {
        unsigned i=0;
        while (i<state.count && !turner_same(&state.peers[i],&peer)) i++;
        if (i==state.count) {
            state.peers[state.count++]=peer;
            state.revision++;
        }
    }
    rt_exit_critical();
}
static bool dial(void) {
    rt_enter_critical();
    if (phase!=DIAL) { rt_exit_critical(); return false; }
    ble_gap_connection_create_param_t req={.own_addr_type=GAPM_STATIC_ADDR,
        .type=GAPM_INIT_TYPE_DIRECT_CONN_EST,.peer_addr=address(&state.current),.conn_to=1000,
        .conn_param_1m={.scan_intv=96,.scan_wd=48,.conn_intv_min=12,.conn_intv_max=28,
            .supervision_to=400,.ce_len_max=48}};
    rt_exit_critical();
    if (btpan_is_bluetooth_allowed() && !ble_gap_create_connection(&req)) return true;
    rt_enter_critical();
    state.error=true;
    set_phase(IDLE);
    rt_exit_critical();
    return false;
}
bool turner_connect(const turner_peer_t *peer) {
    if (!btpan_is_bluetooth_allowed()) return false;
    rt_enter_critical();
    if (phase!=IDLE && phase!=SCAN) { rt_exit_critical(); return false; }
    state.current=*peer;
    state.error=false;
    started=rt_tick_get();
    bool scanning=phase==SCAN;
    after_scan=scanning;
    set_phase(scanning?STOP_SCAN:DIAL);
    rt_exit_critical();
    if (!scanning) return dial();
    ble_gap_scan_stop();
    return true;
}
static void listen_next(uint8_t conn) {
    while (writing<reports) {
        uint8_t on[]={1,0};
        sibles_write_remote_value_t value={.write_type=SIBLES_WRITE,.handle=cccd[writing],.len=2,.value=on};
        if (sibles_write_remote_value(service,conn,&value)==SIBLES_WRITE_NO_ERR) return;
        ++writing;
    }
    if (!subscribed) { stop(true); return; }
    rt_enter_critical();
    if (phase==SUBSCRIBE && conn==link) {
        memset(held,0,sizeof held);
        set_phase(LIVE);
    }
    rt_exit_critical();
}
static void found_hid(sibles_svc_search_rsp_t *rsp) {
    sibles_svc_remote_svc_t *svc=rsp->svc;
    if (rsp->result || !svc || !svc->att_db) { stop(true); return; }
    sibles_svc_search_char_t *ch=(void *)svc->att_db;
    reports=writing=subscribed=0;
    for (unsigned i=0;i<svc->char_count && reports<MAX_REPORTS;i++) {
        if (ch->uuid_len==2 && ch->uuid[1]==0x2a && (ch->uuid[0]==0x4d || ch->uuid[0]==0x22) && (ch->prop&16)) {
            uint16_t desc=sibles_descriptor_handle_find(ch,0x2902);
            if (desc && desc<=svc->hdl_end) {
                handles[reports]=ch->pointer_hdl;
                cccd[reports++]=desc;
            }
        }
        ch=(void *)((uint8_t *)ch+sizeof *ch+ch->desc_count*sizeof ch->desc[0]);
    }
    if (!reports) { stop(true); return; }
    rt_enter_critical();
    if (phase!=DISCOVER) { rt_exit_critical(); return; }
    set_phase(REGISTER);
    rt_exit_critical();
    service_start=svc->hdl_start;
    service_end=svc->hdl_end;
    service=sibles_register_remote_svc(rsp->conn_idx,service_start,service_end,notify);
    if (service==SIBLES_ERROR_REMOTE_HANDLE) stop(true);
}
static int notify(uint16_t event,uint8_t *data,uint16_t len) {
    if (event==SIBLES_REGISTER_REMOTE_SVC_RSP && len>=sizeof(sibles_register_remote_svc_rsp_t)) {
        sibles_register_remote_svc_rsp_t *r=(void *)data;
        rt_enter_critical();
        bool ours=phase==REGISTER && link==r->conn_idx;
        if (ours) set_phase(SUBSCRIBE);
        rt_exit_critical();
        if (ours) {
            if (r->status) stop(true);
            else listen_next(r->conn_idx);
        }
    } else if (event==SIBLES_REMOTE_EVENT_IND && len>=sizeof(sibles_remote_event_ind_t)) {
        sibles_remote_event_ind_t *r=(void *)data;
        if (!r->value || !r->length || r->length>32) return 0;
        rt_enter_critical();
        if (phase==LIVE && r->conn_idx==link) for (unsigned i=0;i<reports;i++) {
            if (r->handle!=handles[i] || !(subscribed&(1u<<i))) continue;
            uint32_t code=0;
            if (r->length==8 || r->length==9) code=r->value[r->length-6];
            else for (unsigned j=0;j<r->length;j++) code=code*257+r->value[j];
            if (code && code!=held[i] && head-tail<8) queue[head++%8]=code;
            held[i]=code;
            break;
        }
        rt_exit_critical();
    }
    return 0;
}
static int turner_event(uint16_t event,uint8_t *data,uint16_t len,uint32_t context) {
    (void)context;
    if (!data || !len) return 0;
    if (event==BLE_GAP_EXT_ADV_REPORT_IND) {
        ble_gap_ext_adv_report_ind_t *ad=(void *)data;
        if (len>=sizeof *ad && ad->length<=len-sizeof *ad) receive_ad(ad);
        return 0;
    }
    rt_enter_critical();
    uint8_t conn=link;
    int old=phase;
    bool connect=false,pair=false,drop=false,unregister=false;
    if (event==BLE_GAP_SCAN_START_CNF && data[0] && (old==SCAN || old==STOP_SCAN)) {
        state.error=true;
        set_phase(IDLE);
    } else if (event==BLE_GAP_SCAN_STOPPED_IND && (old==SCAN || old==STOP_SCAN)) {
        connect=after_scan;
        after_scan=false;
        set_phase(connect?DIAL:IDLE);
    } else if (event==BLE_GAP_CREATE_CONNECTION_CNF && data[0] && (old==DIAL || old==CLOSING)) {
        state.error=old==DIAL;
        set_phase(IDLE);
    } else if (event==BLE_GAP_CREATE_CONNECTION_STOP_IND && conn==INVALID_LINK &&
               (old==CLOSING || (old==DIAL && ((ble_gap_create_connection_stop_ind_t *)data)->reason))) {
        if (old==DIAL) state.error=true;
        set_phase(IDLE);
    } else if (event==BLE_GAP_CONNECTED_IND && (old==DIAL || old==CLOSING)) {
        ble_gap_connect_ind_t *ind=(void *)data;
        if (!ind->role && !memcmp(state.current.addr,ind->peer_addr.addr,6)) {
            link=conn=ind->conn_idx;
            drop=old==CLOSING;
            if (!drop) { pair=true; set_phase(PAIR); }
        }
    } else if (event==BLE_GAP_DISCONNECTED_IND && ((ble_gap_disconnected_ind_t *)data)->conn_idx==conn) {
        if (old!=LIVE && old!=CLOSING) state.error=true;
        unregister=service!=SIBLES_ERROR_REMOTE_HANDLE;
        service=SIBLES_ERROR_REMOTE_HANDLE;
        link=INVALID_LINK;
        set_phase(IDLE);
    }
    rt_exit_critical();
    if (unregister) sibles_unregister_remote_svc(conn,service_start,service_end,notify);
    if (event==BLE_GAP_SCAN_START_CNF && !data[0] && old==STOP_SCAN) ble_gap_scan_stop();
    if (event==BLE_GAP_CREATE_CONNECTION_CNF && !data[0] && old==CLOSING) ble_gap_cancel_create_connection();
    if (connect) dial();
    if (drop) connection_manager_disconnect(conn);
    if (pair) {
        if (connection_manager_get_bond_state(conn)==BOND_STATE_BONDED) start_enc(conn);
        else connection_manager_create_bond(conn);
    }
    if (event==SIBLES_SEARCH_SVC_RSP && old==DISCOVER) {
        sibles_svc_search_rsp_t *rsp=(void *)data;
        if (rsp->conn_idx==conn && rsp->search_svc_len==2 && rsp->search_uuid[0]==0x12 && rsp->search_uuid[1]==0x18)
            found_hid(rsp);
    } else if (event==SIBLES_WRITE_REMOTE_VALUE_RSP && old==SUBSCRIBE) {
        sibles_write_remote_value_rsp_t *rsp=(void *)data;
        if (rsp->conn_idx==conn && writing<reports) {
            if (!rsp->result) subscribed|=1u<<writing;
            ++writing;
            listen_next(conn);
        }
    }
    return 0;
}
BLE_EVENT_REGISTER_LOW(turner_event,NULL);

uint32_t turner_poll(void) {
    rt_enter_critical();
    int old=phase;
    uint8_t conn=link;
    bool timed=old!=IDLE && old!=LIVE && (rt_tick_t)(rt_tick_get()-started)>rt_tick_from_millisecond(20000);
    if (timed && conn==INVALID_LINK && (old==CLOSING || old==STOP_SCAN)) set_phase(IDLE);
    uint32_t code=head!=tail?queue[tail++%8]:0;
    rt_exit_critical();
    if (old==IDLE || old==CLOSING) return 0;
    if (timed) { stop(true); return 0; }
    if (old==PAIR && connection_manager_get_enc_state(conn)==ENC_STATE_ON &&
        connection_manager_get_bond_state(conn)==BOND_STATE_BONDED) {
        rt_enter_critical();
        bool active=phase==PAIR && conn==link;
        if (active) set_phase(DISCOVER);
        rt_exit_critical();
        uint8_t uuid[]={0x12,0x18};
        if (active && sibles_search_service(conn,2,uuid)) stop(true);
    }
    return code;
}
