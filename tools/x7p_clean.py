"""Build a clean-install-only volume. Never consume a workstation's disk/backup."""
from hashlib import sha256
from pathlib import Path
import struct
import tempfile
import zlib

from lfs_image import build_image, flash_region

ROOT = Path(__file__).resolve().parents[1]
PTAB = ROOT/'project/sf32lb57-epd-gyd7n6_hcpu/ptab.json'
VOLUME = (0x12B60000, 0x460000)
MARKER = 'x7p-clean-v1.bin'


def first_boot_record(code):
    if not 0 < code < 0xffffffff:
        raise ValueError('Bad clean-install version')
    payload = struct.pack('<II', code, code ^ 0xffffffff)
    return struct.pack('<4sIII', b'X7CI', 1, len(payload), zlib.crc32(payload)) + payload


def clean_volume(code):
    if (flash_region(PTAB, 'fs_root') != VOLUME or
            flash_region(PTAB, 'ble_store') != (0x12b1c000, 0x4000) or
            flash_region(PTAB, 'dfu') != (0x12fc0000, 0x40000)):
        raise ValueError('Requalify clean-install layout')
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp)
        system = path/'seed'/'system'
        system.mkdir(parents=True)
        (system/MARKER).write_bytes(first_boot_record(code))
        build_image(path/'seed', path/'fs_root.bin', ROOT/'SiFli-SDK/tools/mklfsimg/mklfsimg.exe', PTAB)
        image = (path/'fs_root.bin').read_bytes()
    return image, dict(format=1, operation='clean-only', file='fs_root.bin',
                       address=hex(VOLUME[0]), bytes=VOLUME[1], sha256=sha256(image).hexdigest(),
                       flash_bytes=0x1000000, version_code=code, sector_bytes=4096)
