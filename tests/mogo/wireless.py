"""Exercise the real WLAN policy and portal worker with a virtual radio and clock."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
net = (root/'src/services/net/wlan_service.c').read_text()
portal = (root/'src/services/portal/portal.c').read_text()


def section(source, start, end):
    pos = source.index(start)
    return source[pos:source.index(end, pos)]


with tempfile.TemporaryDirectory(prefix='x7p-wlan-') as tmp:
    out = Path(tmp)
    (out/'rtthread.h').write_text('''#pragma once
#include <stdint.h>
typedef int rt_err_t,rt_base_t;
typedef uint32_t rt_tick_t;
enum {RT_EOK,RT_ERROR,RT_ETIMEOUT,RT_EBUSY,RT_ENOSYS,RT_EIO,RT_ENOMEM};
''')
    # Compile private functions without linking the RTOS, native driver or sockets.
    (out/'commands.inc').write_text(section(net, 'typedef enum { CMD_NONE', 'typedef struct\n{\n    rt_tick_t since'))
    (out/'policy.inc').write_text(''.join(section(net, a, b) for a,b in [
        ('static struct\n{\n    wlan_network_id_t id;', 'static void wake('),
        ('static bool channel_allowed', 'static rt_err_t apply_band'),
        ('static wlan_operation_t operation_for', 'static rt_err_t stop_hotspot'),
        ('static rt_err_t submit(', 'rt_err_t wlan_service_enable(bool on)'),
        ('static wlan_network_t network_from_info', 'static void merge_row'),
        ('static bool same_saved_network', 'static void auto_after_scan'),
        ('rt_err_t wlan_service_ap_acquire(void)', 'rt_err_t wlan_service_snapshot(')]))
    (out/'retry.inc').write_text(section(net,'#define OPEN_RETRY_LIMIT', 'typedef enum { CMD_NONE')+
                                 section(net,'typedef struct\n{\n    rt_tick_t since','static struct rt_mutex lock;')+
                                 section(net,'static bool can_retry_join','static rt_err_t perform_reset'))
    (out/'worker.inc').write_text(''.join(section(portal, a, b) for a,b in [
        ('static portal_snapshot_t published;', 'static bool accepting_work'),
        ('static bool hotspot_requested', 'void portal_power_prepare'),
        ('static void publish(', 'static bool interface_ready'),
        ('static portal_web_t web_mode;', 'static bool http_current'),
        ('static rt_err_t wait_wlan', 'static bool ui_process')]))
    exe=out/'wireless'
    subprocess.run(['cc','-std=c11','-fsanitize=undefined','-fno-sanitize-recover=all',
                    '-I'+tmp,'-Isrc/services/net','-Isrc/services/portal','-Isrc/platform',
                    'tests/mogo/wireless.c','-o',exe],cwd=root,check=True)
    subprocess.run([exe],cwd=out,check=True,timeout=10)
    adapter=(root/'components/wlan/src/wlan_rt_adapter.c').read_text()
    (out/'join.inc').write_text(section(adapter,'static rt_bool_t mac_is_zero','static rt_err_t cancel_operation')+
                                section(adapter,'static void refresh_stack_mac(struct rt_wlan_device *wlan);',
                                        'static rt_err_t adapter_disconnect').split(';',1)[1])
    exe=out/'join'
    subprocess.run(['cc','-std=c11','-fsanitize=undefined','-fno-sanitize-recover=all',
                    '-I'+tmp,'tests/mogo/wlan_join.c','-o',exe],cwd=root,check=True)
    subprocess.run([exe],cwd=out,check=True,timeout=10)
