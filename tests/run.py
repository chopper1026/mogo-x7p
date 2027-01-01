"""Run the local X7pro host suites. Does not access the device."""
import subprocess
import sys
import tempfile
from pathlib import Path

root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='x7p-refresh-') as out:
    for suite in ('tab_trace','touch_trace','flash_x7p_test','x7p_public_ota','ota_transport','x7p_clean','x7p_lab','tts/run','mogo/run','mogo/calendar_model','mogo/connection_services','mogo/wireless','mogo/platform_io','mogo/response','mogo/native','transfer/run','dfu_host/run','power_lock/run',
                  'battery_full_latch/run','epd_refresh/run'):
        cmd=[sys.executable,root/'tests'/(suite+'.py')]
        if suite=='epd_refresh/run':
            cmd.extend(['--both-drivers','--build-dir',out])
        subprocess.run(cmd,cwd=root,check=True)
