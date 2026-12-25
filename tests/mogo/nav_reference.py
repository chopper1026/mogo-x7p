"""Independent expansion of all E4P navigation tiles and static tab masks."""
import struct
from mogo_assets import masks, nav_tiles, tab_mask, TABS


def nav_frames():
    raw = nav_tiles()
    offsets = struct.unpack_from('<33H', raw)
    assert offsets[0] == 0 and offsets[-1] == len(raw) - 66
    tiles = []
    for start, stop in zip(offsets, offsets[1:]):
        source = iter(raw[66+start:66+stop])
        tile = []
        for _ in range(104):
            row = bytearray()
            while len(row) < 171:
                token = next(source)
                count = (token & 15) or next(source)
                assert count > 0
                row.extend([token >> 4]*count)
            assert len(row) == 171
            tile.append(row)
        assert next(source, None) is None
        tiles.append(tile)

    icons = dict(masks())
    weights = [[v for b in tab_mask(icons[name]) for v in (b >> 4, b & 15)] for name in TABS]
    # E4P registered sunset with seals before plain seals.
    for number in range(15):
        index = {2: 5, 5: 2}.get(number, number)
        background, theme = divmod(index, 3)
        for active in range(4):
            for y in range(104):
                for tab in range(4):
                    line = bytearray(tiles[(3+background)*4+tab][y]) if background else bytearray([15]*171)
                    if theme != 1 and y < 2:
                        line[:] = [9]*171
                    if theme:
                        art = tiles[8*(theme-1)+4*(tab == active)+tab][y]
                        line[:] = [base if ink == 15 else ink for base, ink in zip(line, art)]
                    elif 3 <= y < 8:
                        line[:] = [15]*171
                        if tab == active:
                            line[57:113] = bytes(56)
                    elif 30 <= y < 74:
                        for i in range(44):
                            remain = weights[tab][44*(y-30)+i]
                            line[i+63] = (16*line[i+63]*remain+7)//240
                    yield line
