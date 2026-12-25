"""Decode X7pro bottom tabs (TAB), settings switches (SWIPE and PREF) reader turns (TURN), and book transitions (OPEN, CLOSE)."""
import argparse
import csv
import re
import sys

FIELDS = ('src dst replay hold queue busy tick fetch lock init data paint prep body '
          'wait pack lcd copy wave build hist lut group assign map phases launch rail power '
          'mode frames skip commit submit start scan eof done').split()
TAB_SUB = 'filter pause clear status theme nav prime'.split()
TAB_FONT = 'miss resolve fontio freads extfont zoom'.split()
TAB_STALL = 'stall scause sspan free col rip full'.split()
TAB_OPTIONAL = TAB_SUB + TAB_FONT + TAB_STALL
FRAME_FIELDS = 'tab ok full mode frames scan total w h tick'.split()
TURN_FIELDS = 'fmt cross ripple dark cells paper finish open fonts layout locate page images extra'.split()
MEMORY = 'before after current other returning why gate mapfree idlewhy idlegate idlemap'.split()
BUDGET = 'need cached idleneed idlecached'.split()
TURN_OPTIONAL = 'preview steps join neighbor miss resolve fontio warmio warm'.split() + MEMORY + BUDGET
EXTRA = ['dispatch', 'up_start', 'up_done', 'tail', 'scan_gap']


OPEN_OPTIONAL = ['fontindex', 'fontreads', 'warmio', 'warm', 'join'] + MEMORY + BUDGET
BOOK_FIELDS = ('fmt resumed retry engine cells miss resolve fontio recent checkpoint waitlock flush '
               'snippet days journal dirty failed pending unsaved post ready').split()
BOOK_PHASES = {
    'OPEN': ('state identify progress marks source zip spine nav text bind excerpt highlights '
             'load open fonts layout locate page images paper finish').split(),
    'CLOSE': ['release', 'rescan'],
}


def frame_samples(lines):
    pattern = re.compile(r'\bFRAME (\d+)((?: [a-z]+=-?\d+)+)')
    required = set(FRAME_FIELDS)
    for line in lines:
        m = pattern.search(line)
        if not m:
            continue
        parts = dict((k, int(v)) for k, v in re.findall(r'([a-z]+)=(-?\d+)', m[2]))
        if parts.keys() != required or parts['ok'] not in (0, 1) or parts['full'] not in (0, 1):
            continue
        yield {'id': int(m[1]), **parts}


def samples(lines, tag='TAB'):
    if tag == 'FRAME':
        yield from frame_samples(lines)
        return
    required = set(FIELDS + (TURN_FIELDS if tag == "TURN" else []))
    if tag in BOOK_PHASES:
        required.update(BOOK_FIELDS + BOOK_PHASES[tag])
    allowed = required | (set(TURN_OPTIONAL) if tag == "TURN" else set())
    if tag in ('TAB', 'SWIPE', 'PREF'):
        allowed.update(TAB_OPTIONAL)
    if tag == 'OPEN':
        allowed.update(OPEN_OPTIONAL)
    pattern = re.compile(r'\b' + re.escape(tag) + r' (\d+)((?: [a-z]+=\d+)+)')
    current = None
    for line in lines:
        m = pattern.search(line)
        if not m:
            continue
        number = int(m[1])
        parts = dict((k, int(v)) for k, v in re.findall(r'([a-z]+)=(\d+)', m[2]))
        if 'src' in parts:
            current = {'id': number}
        if not current or current['id'] != number:
            continue
        if current.keys() & parts.keys() or not parts.keys() <= allowed:
            current = None
            continue
        current.update(parts)
        if 'done' not in parts:
            continue
        row, current = current, None
        if not required <= row.keys():
            continue
        row['dispatch'] = row['submit'] - sum(row[k] for k in ('hold', 'queue', 'fetch', 'paint'))
        row['up_start'] = row['start'] - row['hold']
        row['up_done'] = row['done'] - row['hold']
        row['tail'] = row['done'] - row['eof']
        row['scan_gap'] = row['eof'] - row['start'] - row['scan']
        if min(row.values()) < 0 or row['busy'] > row['queue'] or not row['frames']:
            continue
        if row['start'] != sum(row[k] for k in 'submit wait pack lcd copy wave build launch'.split()):
            continue
        if tag in ('TAB', 'SWIPE', 'PREF'):
            if any(row.keys() & set(group) and not row.keys() >= set(group)
                   for group in (TAB_SUB, TAB_FONT, TAB_STALL)):
                continue
            if row.get('extfont', 0) > 1 or row.get('col', 0) > 1 or row.get('rip', 0) > 2 or row.get('scause', 0) > 10:
                continue
        # New snapshots span two UART lines. Preserve legacy rows, reject a torn snapshot.
        if row.keys() & set(MEMORY) and (not row.keys() >= set(MEMORY) or row['returning'] > 1
                                       or max(row['why'], row['idlewhy']) > 16):
            continue
        if row.keys() & set(BUDGET) and (not row.keys() >= set(BUDGET + MEMORY)
                                       or max(row['cached'], row['idlecached']) > 1):
            continue
        if row.get('warm', 0) > 5:
            continue
        if tag == 'TURN':
            if row['finish'] + row['paper'] != row['body'] or row['paint'] < row['prep'] + row['body']:
                continue
            if row.get('preview', 0) > 3 or row.get('neighbor', 0) > 2:
                continue
            row['header'] = row['paint'] - row['prep'] - row['body']
        if tag in BOOK_PHASES:
            if row['src'] > 3 or row['dst'] > 2 or row['fmt'] > 2:
                continue
            if any(row[k] > 1 for k in 'resumed retry engine dirty failed pending unsaved'.split()):
                continue
            if row['ready'] != row['done'] + row['post']:
                continue
            if row['paint'] < row['prep'] + row['body']:
                continue
            if tag == 'OPEN' and row['body'] != row['paper'] + row['finish']:
                continue
            if tag == 'CLOSE' and row['rescan'] > row['fetch']:
                continue
            if tag == 'OPEN' and row.get('fontindex', 0) > 100:
                continue
            row['up_ready'] = row['ready'] - row['hold']
        yield row


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tag', choices=['TAB', 'SWIPE', 'PREF', 'FRAME', 'TURN', 'OPEN', 'CLOSE'], default='TAB')
    args = parser.parse_args()
    if args.tag == 'FRAME':
        out = csv.DictWriter(sys.stdout, ['id'] + FRAME_FIELDS, lineterminator='\n')
        out.writeheader()
        out.writerows(samples(sys.stdin, args.tag))
        sys.exit(0)
    more = TAB_OPTIONAL if args.tag in ('TAB', 'SWIPE', 'PREF') else []
    if args.tag == 'TURN':
        more = TURN_FIELDS + ['header'] + TURN_OPTIONAL
    if args.tag in BOOK_PHASES:
        more = BOOK_FIELDS + BOOK_PHASES[args.tag] + ['up_ready']
    if args.tag == 'OPEN':
        more += OPEN_OPTIONAL
    out = csv.DictWriter(sys.stdout, ['id'] + FIELDS + EXTRA + more, lineterminator='\n')
    out.writeheader()
    out.writerows(samples(sys.stdin, args.tag))
