"""Run the production touch queue and trace decoder with a fake FT5446U feed."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root/'tools'))
from touch_trace import contacts
from tab_trace import samples

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    for name in ('rthw', 'rtdevice', 'drv_touch', 'bf0_hal'):
        (work/(name+'.h')).write_text('')
    (work/'rtthread.h').write_text('''#include <stdio.h>
#define RT_TICK_PER_SECOND 1000
#define rt_kprintf printf
extern uint32_t native_ms(void);
#define rt_tick_get native_ms
''')
    command = ['cc', '-Wall', '-Wextra', '-Werror', '-std=c11', '-DMOGO_HOST',
                    '-DMOGO_TAB_TRACE=1', '-DMOGO_TOUCH_TRACE=1', '-I',work,
                    '-Isrc', '-Isrc/ui/native', '-Isrc/ui', '-Isrc/mogo', '-Isrc/port',
                    '-Isrc/mogo/reader_engine', '-Isrc/mogo/book', '-Isrc/services',
                    '-Isrc/boards/epd_e0470a03_57x', '-ffunction-sections',
                    '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections',
                    'tests/mogo/touch_trace_cases.c', 'src/ui/native/tab_trace.c',
                    'src/mogo/app/nav_theme.c', 'src/mogo/app/reader_input.c',
                    '-o',work/'test']
    subprocess.run(command, cwd=root, check=True)
    lines = subprocess.check_output([work/'test'], text=True).splitlines()
    assert lines[-1] == 'TP LOST 1'
    clean = [line for line in lines[:-129] if line.startswith('TP ')]
    rows = list(contacts(clean))
    assert [r['result'] for r in rows] == [
        'shown','superseded','display_error','shown','expired','replaced','same','no_scan','cutoff','incomplete'], rows
    assert rows[0]['hold']==70 and rows[0]['points']==2 and rows[0]['tab']==1
    assert rows[0]['down_to_finish']==470 and rows[0]['up_to_request']==0
    assert rows[3]['hold']==120 and rows[3]['decision']==rows[3]['up']
    assert rows[3]['events']=='down|irq|rx_down|wait_lift|up|rx_up|replay|selected|shown'
    assert rows[3]['down_to_finish']==543 and rows[3]['tab']==3
    assert rows[7]['hold']==120 and rows[7]['up_to_request']==0 and 'replay' in rows[7]['events']
    assert rows[2]['tab']==2 and rows[2]['dst']==2 and 'replay' in rows[2]['events']
    pending = list(contacts(clean[:next(i for i,s in enumerate(clean) if ' pending ' in s)+1]))
    assert pending[-1]['result']=='no_frame'
    for bad in (clean + [lines[-1]], clean[:3]+clean[4:]):
        try:
            list(contacts(bad))
        except ValueError:
            continue
        raise AssertionError('missing log entry went undetected')
    subprocess.run([command[0], '-DMOGO_TURN_TRACE=1', *command[1:]], cwd=root, check=True)
    lines = subprocess.check_output([work/'test'], text=True).splitlines()
    start = lines.index('READER CASES')
    log = lines[start+1:-129]
    rows = list(contacts(log))
    assert [r['result'] for r in rows] == [
        'shown', 'shown', 'cutoff', 'cutoff', 'batch_merged', 'shown',
        'display_error', 'no_move', 'no_scan', 'shown',
        'shown', 'shown', 'cutoff', 'cutoff', 'cancel',
        'cancel', 'cutoff', 'cutoff', 'cutoff', 'shown', 'cancel', 'shown',
        'shown','shown','cutoff','batch_merged','shown','cutoff','cutoff','cutoff','cutoff',
        'shown','cutoff','cutoff','batch_merged','shown','batch_merged','shown'], rows
    assert rows[31]['up_to_request']==41 and rows[31]['replay']==1
    assert rows[32]['batch']==rows[33]['batch']=='batch_reverse'
    assert rows[26]['replay']==1 and rows[26]['up_to_request']==388
    assert rows[27]['batch']=='batch_multi' and rows[29]['batch']=='batch_expired'
    assert all(r['reader'] and r['x']==r['y']==-1 for r in rows)
    assert 'turn_wait|up|rx_up|turn_lift' in rows[0]['events'] and rows[0]['down_cut']==-50 and rows[0]['up_cut']==70
    assert rows[0]['hold']==rows[1]['hold']==120 and rows[1]['up_cut']==-10
    assert rows[1]['batch']=='batch_replay' and rows[1]['up_to_request']==18
    assert rows[2]['batch']=='batch_expired' and rows[3]['batch']=='batch_reverse'
    assert rows[4]['samples']==4 and 'turn' not in rows[4] and rows[5]['turn']==3
    assert rows[7]['direction']==-1 and rows[7]['events'].count('turn_request')==1
    assert rows[8]['cross']==1 and rows[9]['replay']==0
    assert rows[10]['batch']=='batch_replay' and rows[10]['up_to_request']==228 and rows[10]['replay']==1
    assert rows[11]['hold']==121 and rows[11]['replay']==1
    assert rows[12]['batch']==rows[13]['batch']=='batch_multi'
    assert rows[12]['up_cut']==-503 and rows[13]['up_cut']==-223
    assert 'turn_wait|cancel' in rows[14]['events']
    assert rows[15]['press_dir']==-1 and rows[15]['window_dir']==1 and rows[15]['up_cut']==92
    assert 'turn_wait' in rows[15]['events'] and 'turn' not in rows[15]  # missing previous page
    assert rows[16]['batch']==rows[17]['batch']=='batch_expired'
    assert rows[18]['batch']=='batch_swipe'
    reverse=rows[19]
    assert reverse['down_cut']==-21 and reverse['up_cut']==154 and reverse['hold']==175
    assert reverse['window_dir']==-1 and reverse['press_dir']==reverse['direction']==1
    assert 'turn_wait|up|rx_up|turn_lift' in reverse['events'] and reverse['replay']==1
    assert rows[20]['up_cut']==0 and 'turn' not in rows[20]
    assert rows[21]['up_cut']==1 and rows[21]['direction']==1 and rows[21]['window_dir']==-1
    assert [r['up_cut'] for r in rows[22:25]]==[-265,-310,-321]
    assert rows[24]['batch']=='batch_expired' and 'turn_lift' in rows[-1]['events']
    assert [r['id'] for r in samples(log, 'TURN')]==[r['turn'] for r in rows if r['result']=='shown']
    print('PASS reader touch cutoff across wrap, replay, expiry, reverse, merge, no move and display outcomes')
print('PASS touch trace, cross-frame tap, session cutoff, failed display, missing up, sequence loss')
