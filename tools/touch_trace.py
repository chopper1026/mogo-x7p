"""Decode one X7pro TOUCH TRACE v1 boot. Keep unsuccessful/incomplete contacts."""
import csv
import re
import sys

FIELDS = ('id down x y irq irq_ms up end_x end_y points hold rx_down rx_up '
          'src dst tab decision selected finish rx_delay up_to_request down_to_finish '
          'reader batch window_dir samples cutoff down_cut up_cut moved hit action panel '
          'turn direction replay cross result events press_dir').split()
LINE = re.compile(r'\bTP (\d+) (\d+) (\d+) ([a-z_]+) (-?\d+) (-?\d+) (\d+)\s*$')
FRAMES = {'shown', 'other_frame', 'no_scan', 'display_error', 'replaced'}


def contacts(lines):
    rows = {}
    last = None
    for line in lines:
        if 'TP LOST ' in line:
            raise ValueError('diagnostic buffer overflow: ' + line.strip())
        m = LINE.search(line)
        if not m:
            if re.search(r'\bTP \d+', line):
                raise ValueError('truncated touch record')
            continue
        seq, number, ms, a, b, value = (int(m[i]) for i in (1, 2, 3, 5, 6, 7))
        event = m[4]
        if last is not None and seq != (last + 1) & 0xffffffff:
            raise ValueError(f'trace sequence interrupted at {last} -> {seq}')
        last = seq
        if not number:
            if event in ('empty', 'read_error'):
                print(f'{ms} {event} irq={value}', file=sys.stderr)
            continue
        row = rows.setdefault(number, dict(id=number, events=[], result='incomplete'))
        row['events'].append(event)
        if event == 'down':
            row.update(down=ms, x=a, y=b, irq=value)
        elif event == 'irq':
            row['irq_ms'] = value
        elif event == 'up':
            row.update(up=ms, end_x=a, end_y=b, points=value)
            if 'down' in row:
                row['hold'] = (ms - row['down']) & 0xffffffff
        elif event in ('rx_down', 'rx_up'):
            row[event] = ms
        elif event == 'turn_wait':
            row.update(reader=1, window_dir=a, cutoff=value, result='wait_lift')
            # Older firmware left the second field at zero.
            if b in (-1, 1):
                row['press_dir'] = b
        elif event == 'turn_lift':
            row.update(moved=0, decision=ms, result='delivered')
        elif event == 'reader':
            row['reader'] = 1
            if b:
                row['cutoff'] = value
        elif event.startswith('batch_'):
            # The batch can fail replay and still pass ordinary admission.
            row.update(reader=1, batch=event, window_dir=a, samples=b, cutoff=value)
            if event == 'batch_merged':
                row.update(decision=ms, result=event)
        elif event == 'delivered':
            row.update(reader=1, moved=a, decision=ms, result='delivered')
        elif event in ('turn_hit', 'no_hit', 'no_swipe', 'other_action'):
            row.update(hit=event, action=a, panel=b, moved=value, decision=ms, result=event)
        elif event in ('different_hit', 'link', 'return_link'):
            row.update(hit=event, decision=ms, result=event)
        elif event == 'turn_request':
            row.update(reader=1, turn=value, direction=a, replay=b, decision=ms, result='no_frame')
        elif event == 'book_edge':
            row['hit'] = event
        elif event in ('turn_target', 'no_move'):
            if event == 'turn_target':
                row['cross'] = a
            else:
                row['result'] = 'book_edge' if row.get('hit') == 'book_edge' else 'no_move'
        elif event in ('admit', 'wait_lift', 'swipe_wait', 'request', 'replay'):
            row.update(src=a, dst=b)
            if event in ('request', 'replay'):
                row.update(tab=value, decision=ms, result='no_frame')
        elif event == 'selected':
            row['selected'] = ms
        elif event in FRAMES:
            row.update(finish=ms, result=event)
        elif event not in ('pending', 'read_error'):
            row.update(src=a, dst=b, decision=ms, result=event)
    for row in rows.values():
        for name, start, end in [('rx_delay', 'down', 'rx_down'),
                                 ('down_to_finish', 'down', 'finish')]:
            if start in row and end in row:
                row[name] = (row[end] - row[start]) & 0xffffffff
        if row.get('reader'):
            # src and dst describe navigation tabs only.
            row.pop('src', None)
            row.pop('dst', None)
            for name in ('down', 'up'):
                if name in row and 'cutoff' in row:
                    delta = row[name] - row['cutoff']
                    row[name + '_cut'] = ((delta + 2**31) & 0xffffffff) - 2**31
        if ('tab' in row or 'turn' in row) and 'up' in row:
            row['up_to_request'] = (row['decision'] - row['up']) & 0xffffffff
        row['events'] = '|'.join(row['events'])
        yield row


if __name__ == '__main__':
    out = csv.DictWriter(sys.stdout, FIELDS, lineterminator='\n')
    out.writeheader()
    out.writerows(contacts(sys.stdin))
