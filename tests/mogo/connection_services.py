"""Run the firmware clock and BLE client against simulated RTC, storage and radio events."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix='x7p-connection-') as name:
    out=Path(name)
    for header in ('ui/ui_app.h','rtdevice.h','rtm.h','dfs_posix.h','att.h','bf0_ble_common.h',
                   'bf0_ble_gap.h','bf0_sibles.h','ble_connection_manager.h','platform/epd_memory_manager.h'):
        p=out/header
        p.parent.mkdir(exist_ok=True)
        p.touch()
    (out/'rtthread.h').write_text('''#pragma once
#include <stdint.h>
typedef int rt_err_t,epd_memory_owner_t;
typedef uint32_t rt_tick_t;
#define rt_enter_critical() ((void)0)
#define rt_exit_critical() ((void)0)
''')
    for test in ('clock_service','turner_service'):
        exe=out/test
        subprocess.run(['cc','-std=c11','-D_DEFAULT_SOURCE','-g','-fsanitize=undefined',
                        '-fno-sanitize-recover=all','-I'+name,'-Isrc/services','-Isrc/services/net',
                        'tests/mogo/'+test+'.c','src/services/device_zone.c','-o',exe],cwd=root,check=True)
        subprocess.run([exe],cwd=out,check=True)
