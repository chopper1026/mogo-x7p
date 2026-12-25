"""Offline clean-install seed, isolation and signed candidate checks."""
from pathlib import Path
import sys
import tempfile
import subprocess
import struct
import json
import zlib
import zipfile
import hashlib
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root/'tools'))
from x7p_clean import clean_volume, first_boot_record
from version_info import parse_semver


def check_seed(code):
    image, spec = clean_volume(code)
    assert len(image) == 0x460000 and spec['address'] == '0x12b60000'
    assert spec['sha256'] == hashlib.sha256(image).hexdigest()
    marker = first_boot_record(code)
    assert marker in image
    assert struct.unpack('<4I', marker[:16]) == (0x49433758, 1, 8, zlib.crc32(marker[16:]))
    assert struct.unpack('<2I', marker[16:]) == (code, ~code & 0xffffffff)
    assert b'factory_reset.bin' not in image and b'ota-v2.bin' not in image
    for bad in (0, -1, 0xffffffff):
        try:
            first_boot_record(bad)
        except ValueError:
            continue
        raise AssertionError(bad)
    return image, spec


def check_release(folder, version, code, image, spec):
    feed = json.loads((folder/'update.json').read_bytes())
    public = Ed25519PublicKey.from_public_bytes(bytes.fromhex((root/'tools/x7p_beta.pub').read_text().strip()))
    public.verify(bytes.fromhex(feed['signature']), json.dumps(feed['signed'], separators=(',', ':')).encode())
    offer = feed['signed']['ota']
    assert offer['version_code'] == code and offer['version_name'] == version
    usb, ota = folder/f'mogo-x7p-{version}-usb.zip', folder/f'{code}.zip'
    for file, key in [(usb, 'usb'), (ota, 'package')]:
        assert file.stat().st_size == offer[key+'_size']
        assert hashlib.sha256(file.read_bytes()).hexdigest() == offer[key+'_sha256']
    with zipfile.ZipFile(usb) as z:
        assert z.namelist().count('fs_root.bin') == 1 and z.read('fs_root.bin') == image
        assert json.loads(z.read('inventory.json'))['clean_install'] == spec
        cfg = json.loads(z.read('sftool.json'))['write_flash']
        assert not cfg.get('erase_all') and len(cfg['files']) == 7
        assert all(f['path'] != 'fs_root.bin' for f in cfg['files'])
    with zipfile.ZipFile(ota) as z:
        assert 'fs_root.bin' not in z.namelist()
        assert len(json.loads(z.read('manifest.json'))['images']) == 4
        public.verify(z.read('manifest.sig'), z.read('manifest.json'))


if __name__ == '__main__':
    version = (root/'VERSION').read_text().strip()
    code = parse_semver(version)['version_code']
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp)/'dfs_posix.h').touch()
        binary = Path(tmp)/'boot'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Werror', '-I'+tmp, '-I'+str(root/'src/services/net'),
                        root/'tests/x7p_clean_boot.c', '-o', binary], check=True)
        subprocess.run([binary], check=True)
    image, spec = check_seed(code)
    if len(sys.argv) > 1:
        check_release(Path(sys.argv[1]), version, code, image, spec)
