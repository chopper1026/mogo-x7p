"""Regenerate the X7P outline subset from the same Medium master used by mogo."""
import argparse
import hashlib
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont

FONT = Path(__file__).resolve().parents[1] / 'font'
MASTER = 'baaa7039af5a882b5eece42f9dc3f60e200b76c3eb75e1615fd6589f70d646c2'


def generate(master, output):
    if hashlib.sha256(master.read_bytes()).hexdigest() != MASTER:
        raise ValueError('Expected the pinned Noto Sans SC Medium 500 master')
    chars = (FONT / 'charset.txt').read_text(encoding='utf-8').rstrip('\n')
    options = subset.Options()
    options.layout_features = []
    options.drop_tables += ['GPOS', 'GSUB', 'BASE', 'STAT', 'vhea', 'vmtx', 'gasp', 'prep']
    options.notdef_outline = True
    options.hinting = False
    options.name_IDs = [0, 1, 2, 4, 6, 13, 14]
    worker = subset.Subsetter(options)
    worker.populate(text=chars)
    with TTFont(master, recalcTimestamp=False) as face:
        worker.subset(face)
        if set(face.getBestCmap()) != set(map(ord, chars)):
            raise ValueError('Incomplete cmap for the X7P character set')
        names = {1:'Mogo SC', 2:'Medium', 4:'Mogo SC Medium', 6:'MogoSC-Medium'}
        for key, name in names.items():
            face['name'].setName(name, key, 3, 1, 0x409)
        face.save(output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('master', type=Path)
    parser.add_argument('--output', type=Path, default=FONT / 'MogoSC-Medium.ttf')
    args = parser.parse_args()
    generate(args.master, args.output)
