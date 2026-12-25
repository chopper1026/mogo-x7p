"""Exercise the real formatter and CSV decoder across a tick wrap and replay."""
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'tools'))
from tab_trace import samples

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / 'rtthread.h').write_text('''#include <stdio.h>
#define RT_TICK_PER_SECOND 1000
#define rt_kprintf printf
extern uint32_t now;
static inline uint32_t rt_tick_get(void) { return now; }
''')
    (work / 'main.c').write_text('''#include "tab_trace.h"
uint32_t now;
int main(void) {
    now=0xffffff00;
    tab_mark(TT_SUBMIT);
    now=5;
    tab_stats(4,29,0,340,4,10,5);
    tab_frame_rect(684,1216,0);
    tab_finish(0,1);
    now=8;
    tab_begin(0,1,0xffffff90,0xfffffff0,1);
    now=11; tab_mark(TT_PAINT);
    { uint32_t t0=tab_sub_start(); now+=4; tab_sub_stop(CLEAR,t0); }
    { uint32_t t0=tab_sub_start(); now+=5; tab_sub_stop(THEME,t0); }
    tab_font(7,0); tab_font(3,1);
    tab_meta(5120,1,1,1,120);
    tab_full_reason(2);
    now=30; tab_mark(TT_SUBMIT); tab_mark(TT_PACK);
    now=40; tab_mark(TT_SEND); tab_mark(TT_COPY);
    now=50; tab_mark(TT_COPIED); tab_mark(TT_BUILD);
    now=60; tab_mark(TT_BUILT);
    now=70; tab_mark(TT_SCAN);
    now=504; tab_stats(32,36,0,424,494,10,10);
    tab_finish(1,1);
    tab_begin(1,2,510,520,0);
    tab_finish(2,0);
    now=600;
    tab_begin(3,-1,540,595,0);
    tab_finish(3,1); /* an item tap is not a tab switch */
    for (int swipe=0;swipe<3;swipe++) {
        now+=100;
        tab_begin(3,-1,now-90,now-2,swipe==1);
        tab_settings_switch(0,1,swipe);
        now+=6; tab_mark(TT_CONTENT);
        now+=20; tab_mark(TT_PAINTED); tab_mark(TT_SUBMIT); tab_mark(TT_PACK);
        now+=4; tab_mark(TT_SEND); tab_mark(TT_COPY);
        now+=5; tab_mark(TT_COPIED); tab_mark(TT_BUILD);
        now+=10; tab_mark(TT_BUILT); tab_mark(TT_SCAN);
        now+=380; tab_stats(32,30,0,375,now-5,10,5);
        tab_finish(swipe==2?1:3,1);
    }
    return 0;
}
''')
    src = root / 'src/ui/native'
    subprocess.run(['cc', '-Wall', '-Werror', '-std=c11', '-DMOGO_TAB_TRACE=1',
                    '-I', work, '-I', src, src/'tab_trace.c', work/'main.c',
                    '-o', work/'test'], check=True)
    lines = subprocess.check_output([work/'test'], text=True).splitlines()
    assert len(lines) == 28 and all(len(x) < 127 for x in lines)
    frame, = samples(lines, 'FRAME')
    assert (frame['tab'], frame['ok'], frame['mode'], frame['frames'], frame['w'], frame['h']) == (0, 1, 4, 29, 684, 1216)
    for tag in ('PREF', 'SWIPE'):
        s, = samples(lines, tag)
        assert s['replay'] == int(tag == 'SWIPE')
        assert (s['src'], s['dst'], s['hold'], s['queue']) == (0, 1, 88, 2)
        assert (s['prep'], s['body'], s['pack'], s['up_start'], s['up_done']) == (6, 20, 4, 47, 427)
    assert not list(samples(lines[:-1], 'SWIPE'))
    row, = samples(['unrelated'] + lines)
    assert (row['hold'], row['queue'], row['busy'], row['dispatch']) == (96, 24, 21, 3)
    assert (row['paint'], row['start'], row['up_start'], row['tail']) == (19, 182, 86, 10)
    assert (row['clear'], row['theme'], row['miss'], row['resolve'], row['fontio'], row['freads']) == (4, 5, 1, 7, 3, 1)
    assert (row['extfont'], row['zoom'], row['free'], row['col'], row['rip'], row['full']) == (1, 120, 5120, 1, 1, 2)
    assert (row['stall'], row['scause'], row['sspan']) == (21, 10, 261)
    legacy_lines = [x for x in lines if not any(k in x for k in (' filter=', ' miss=', ' stall='))]
    legacy, = samples(legacy_lines)
    assert 'clear' not in legacy and legacy['paint'] == 19
    assert not list(samples([x.replace('scause=10', 'scause=11') for x in lines]))
    tab_lines = [x for x in lines if x.startswith('TAB ')]
    assert not list(samples(tab_lines[:2] + tab_lines[3:]))
    assert not list(samples(tab_lines[:2] + tab_lines[1:]))
    assert not list(samples([x.replace('pack=10', 'pack=11') for x in tab_lines]))
print('PASS tab timing, queue overlap, tick wrap, incomplete and inconsistent lines')

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work/'rtthread.h').write_text('''#include <stdio.h>
#define RT_TICK_PER_SECOND 1000
#define rt_kprintf printf
extern uint32_t now;
static inline uint32_t rt_tick_get(void) { return now; }
''')
    (work/'turn.c').write_text('''#include "tab_trace.h"
uint32_t now;
int main(void) {
    now=3;
    turn_input(TURN_TAP,0xffffff90,0xfffffff0);
    now=5; turn_begin(1,0,1);
    now=6; turn_mark(TT_LOCK); turn_mark(TT_READY); turn_mark(TT_DATA);
    now=26; turn_mark(TT_OPEN); turn_mark(TT_FONTS); turn_mark(TT_LAYOUT); turn_mark(TT_PAGE);
    now=29; turn_mark(TT_IMAGES); turn_mark(TT_CLOSE); turn_target(1,0);
    now=30; tab_mark(TT_PAINT);
    now=36; turn_mark(TT_BODY);
    now=96; turn_preview(2); turn_font(6,0); turn_font(3,1); turn_neighbor(2); turn_mark(TT_CONTENT);
    now=116; turn_mark(TT_PAPER);
    now=120; turn_submit(1,0,234); tab_mark(TT_SUBMIT); tab_mark(TT_PACK);
    tab_mark(TT_SEND); tab_mark(TT_COPY);
    now=142; tab_mark(TT_COPIED); tab_mark(TT_BUILD);
    now=232; tab_mark(TT_BUILT);
    now=260; tab_mark(TT_SCAN);
    edge_frame_t frame={.before=4915200,.after=4850000,.current=524288,
        .scan={.reason=EDGE_LOW_ZIP,.need=4194304,.gate=4194303,.other=262144,.returning=1},
        .idle={.reason=EDGE_LOW_MAP,.gate=4388160,.mapfree=3145727}};
    turn_memory(&frame);
    now=695; turn_worker(40,2,175,4); turn_font(15,0); tab_stats(32,36,0,425,685,22,7); tab_finish(-1,1);
    turn_begin(0,0,0); turn_target(0,0); tab_finish(-1,1);
    return 0;
}''')
    subprocess.run(['cc','-Wall','-Werror','-std=c11','-DMOGO_TAB_TRACE=1','-DMOGO_TURN_TRACE=1',
                    '-I',work,'-I',src,src/'tab_trace.c',work/'turn.c','-o',work/'turn'],check=True)
    lines = subprocess.check_output([work/'turn'],text=True).splitlines()
    assert len(lines)==13 and all(len(x)<127 for x in lines)
    row, = samples(lines,'TURN')
    assert (row['src'],row['hold'],row['queue'],row['open'],row['page'])==(1,96,19,20,3)
    assert [row[k] for k in ('why','gate','current','other','returning','before','after')]==[6,4194303,524288,262144,1,4915200,4850000]
    assert (row['idlewhy'],row['idlegate'],row['idlemap'])==(11,4388160,3145727)
    assert not list(samples([l for l in lines if ' why=' not in l],'TURN'))
    assert not list(samples([l.replace('why=6','why=17') for l in lines],'TURN'))
    old, = samples([l for l in lines if ' why=' not in l and ' before=' not in l and ' need=' not in l],'TURN')
    assert 'why' not in old
    assert row['need']==4194304 and not row['cached']
    assert not list(samples([l.replace('cached=0','cached=2') for l in lines],'TURN'))
    previous, = samples([l for l in lines if ' need=' not in l],'TURN')
    assert previous['why']==6 and 'need' not in previous
    assert row['preview']==2 and row['warmio']==175 and row['warm']==4
    assert not list(samples([l.replace('warm=4','warm=6') for l in lines],'TURN'))
    assert [row[k] for k in ('steps','join','neighbor','miss','resolve','fontio')]==[40,2,2,1,6,3]
    legacy, = samples([l.replace(' preview=2','') for l in lines if ' steps=' not in l],'TURN')
    assert not list(samples([l.replace('neighbor=2','neighbor=3') for l in lines],'TURN'))
    assert list(samples([l.replace('neighbor=2','neighbor=1') for l in lines],'TURN'))[0]['neighbor']==1
    assert 'preview' not in legacy
    assert list(samples([l.replace('preview=2','preview=3') for l in lines],'TURN'))[0]['preview']==3
    assert not list(samples([l.replace('preview=2','preview=4') for l in lines],'TURN'))
    assert (row['header'],row['prep'],row['paper'],row['finish'])==(6,60,20,4)
    assert (row['up_start'],row['up_done'],row['mode'])==(276,711,32)
    assert not list(samples([l for l in lines if ' fmt=' not in l],'TURN'))
    assert not list(samples([l.replace('paper=20','paper=21') for l in lines],'TURN'))
print('PASS reader turn stages, tick wrap, no-op turns and truncated records')

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work/'rtthread.h').write_text('''#include <stdio.h>
#define RT_TICK_PER_SECOND 1000
#define rt_kprintf printf
extern uint32_t now;
static inline uint32_t rt_tick_get(void) { return now; }
''')
    (work/'book.c').write_text('''#include "tab_trace.h"
uint32_t now;
static void checkpoint(void) {
    book_start(CHECKPOINT);
    book_start(FLUSH);
    now+=32;
    book_stop(FLUSH);
    book_stop(CHECKPOINT);
    book_saved(1,0,0);
}
static void transition(int opening) {
    now=0xfffffff0;
    turn_input(TURN_TAP,now-74,now-4);
    now+=3;
    book_begin(opening,1,1);
    if (opening) {
        turn_mark(TT_LOCK); turn_mark(TT_READY);
        book_font_index(72); book_font_read(); book_font_read();
        book_start(SOURCE);
        book_start(ZIP); now+=20; book_stop(ZIP);
        book_retry();
        { book_start(ZIP); now+=12; book_stop(ZIP); }
        book_stop(SOURCE);
        turn_mark(TT_DATA); turn_mark(TT_OPEN); turn_mark(TT_FONTS);
        now+=44; turn_mark(TT_LAYOUT);
        book_loaded(1,1,1,1);
    } else {
        checkpoint();
        book_start(RELEASE); now+=15; book_stop(RELEASE);
        turn_mark(TT_RESCAN); tab_mark(TT_FETCH); now+=3; tab_mark(TT_LOCK);
        tab_mark(TT_READY); now+=17; tab_mark(TT_DATA); tab_mark(TT_FETCHED);
    }
    tab_mark(TT_PAINT); tab_mark(TT_BODY); now+=51; tab_mark(TT_CONTENT);
    now+=11; turn_mark(TT_PAPER); now+=6; turn_submit(0,0,150);
    tab_mark(TT_SUBMIT); tab_mark(TT_PACK); tab_mark(TT_SEND); tab_mark(TT_COPY);
    now+=15; tab_mark(TT_COPIED); tab_mark(TT_BUILD);
    now+=40; tab_mark(TT_BUILT); now+=40; tab_mark(TT_SCAN);
    if (opening) {
        edge_frame_t frame={.before=5000000,.after=4133333,
            .scan={.reason=EDGE_STAGED,.gate=4567890,.mapfree=3500000}};
        turn_memory(&frame);
        turn_worker(8,7,225,4);
    }
    now+=400; tab_stats(4,29,0,390,now-10,35,8); tab_finish(-1,1);
    if (opening) checkpoint();
    book_end(1,0);
    book_end(1,0);
}
int main(void) {
    transition(1); transition(0);
    book_begin(1,0,0); book_loaded(0,0,0,0);
    book_begin(0,0,0); tab_finish(-1,0); book_end(0,0);
    turn_begin(1,0,1); turn_target(0,0);
    return 0;
}''')
    subprocess.run(['cc','-Wall','-Werror','-std=c11','-DMOGO_TAB_TRACE=1','-DMOGO_TURN_TRACE=1',
                    '-DMOGO_BOOK_TRACE=1','-I',work,'-I',src,src/'tab_trace.c',work/'book.c',
                    '-o',work/'book'],check=True)
    lines = subprocess.check_output([work/'book'],text=True).splitlines()
    assert all(len(line)<127 for line in lines)
    assert sum('incomplete=' in line for line in lines)==2
    assert not list(samples(lines,'TURN'))
    op, = samples(lines,'OPEN')
    cl, = samples(lines,'CLOSE')
    assert (op['why'],op['gate'],op['mapfree'],op['join'],op['warm'])==(13,4567890,3500000,7,4)
    assert 'why' not in cl and 'join' not in cl
    assert (op['fontindex'],op['fontreads'])==(72,2)
    legacy, = samples([x for x in lines if ' fontindex=' not in x],'OPEN')
    assert 'fontindex' not in legacy and 'fontreads' not in legacy
    assert not list(samples([x.replace('fontindex=72','fontindex=101') for x in lines],'OPEN'))
    assert (op['hold'],op['queue'],op['fetch'],op['source'],op['zip'],op['layout'])==(70,4,76,32,32,44)
    assert (op['retry'],op['resumed'],op['post'],op['up_done'],op['up_ready'])==(1,1,32,646,678)
    assert (cl['fetch'],cl['lock'],cl['rescan'],cl['release'],cl['post'])==(67,3,20,15,0)
    assert cl['up_done']==cl['up_ready'] and cl['flush']==op['flush']==32
    for tag in ('OPEN','CLOSE'):
        assert not list(samples([x for x in lines if ' flush=' not in x],tag))
        assert not list(samples([x.replace(' ready=', ' ready=9') for x in lines],tag))
print('PASS book transitions, retry, rescan, post-display saves, failure and tick wrap')
