"""Build public X7pro artifacts. Never publish, flash or read a LAN profile."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

import check_x7p as check
import package_dfu as dfu
from flash_x7p import load_bundle
from version_info import parse_semver
from x7p_clean import clean_volume

ROOT = check.ROOT
ORDER = ('bootloader', 'main:2', 'acpu', 'wave_table', 'main:1', 'dfu', 'ftab')


def encode(value):
    return json.dumps(value, ensure_ascii=False, separators=(',', ':')).encode()


def signed_feed(key, version, images, package, usb, source):
    code = parse_semver(version)['version_code']
    digest = sha256(package).hexdigest()
    offer = dict(product='mogo-x7p', board=dfu.BOARD, layout=dfu.LAYOUT,
                 pair_version=dfu.PAIR_VERSION, version_name=version, version_code=code,
                 release_id=code, package_size=len(package), image_sizes=images,
                 package_sha256=digest, package_sig=key.sign(digest.encode()).hex(),
                 usb_sha256=sha256(usb).hexdigest(), usb_size=len(usb), source=source)
    payload = encode({'ota': offer})
    return b'{"signed":' + payload + b',"signature":"' + key.sign(payload).hex().encode() + b'"}\n'


def build(key_file, target):
    if any(os.getenv(k) for k in ('X7P_LAB_PROFILE', 'EPD_FW_VERSION_CODE', 'EPD_FW_VERSION',
                                   'EPD_OTA_PUBKEY_HEX', 'EPD_CLOUD_ENABLED')):
        raise ValueError('Use a clean build environment without OTA or version overrides')
    if key_file.is_relative_to(ROOT) or key_file.stat().st_mode & 0o077:
        raise ValueError('Use an owner-only Ed25519 key outside the checkout')
    key = serialization.load_pem_private_key(key_file.read_bytes(), password=None)
    if not isinstance(key, Ed25519PrivateKey):
        raise ValueError('Expected Ed25519')
    public = key.public_key().public_bytes_raw().hex()
    version = (ROOT/'VERSION').read_text().strip()
    info = parse_semver(version)
    if public != (ROOT/'tools/x7p_beta.pub').read_text().strip() or '-beta.' not in version:
        raise ValueError('Wrong public key or beta channel')
    if version != info['version'] or not 0 < info['version_code'] <= 0xffffffff or len(version) >= 32:
        raise ValueError('Noncanonical version')
    if target.exists():
        raise FileExistsError(target)
    git = ['git', '-C', str(ROOT)]
    source = subprocess.check_output(git+['rev-parse', 'HEAD'], text=True).strip()
    def check_tree():
        if subprocess.check_output(git+['status', '--porcelain', '--ignore-submodules=dirty']) or \
                subprocess.check_output(git+['rev-parse', 'HEAD'], text=True).strip() != source:
            raise ValueError('Build from a clean source commit')
    check_tree()
    if subprocess.check_output(git+['-C', 'SiFli-SDK', 'status', '--porcelain']):
        raise ValueError('Check SDK changes before building')
    env = dict(os.environ, X7P_PUBLIC_OTA='1', EPD_OTA_PUBKEY_HEX=public, EPD_FW_VERSION=version)
    subprocess.run(['bash', 'tools/build_x7p.sh'], cwd=ROOT, env=env, check=True)
    check_tree()
    bundle = ROOT/'outputs/public-build'/f'mogo-x7p-{version}-engineering.zip'
    main, _, built = load_bundle(bundle)
    if built != version or public.encode() not in main or b'/mogo-x7p/ota/' not in main or b'x7p-lab' in main:
        raise ValueError('Unexpected build channel')
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        out = Path(tmp)/'release'
        out.mkdir()
        usb = out/f'mogo-x7p-{version}-usb.zip'
        ota = out/f"{info['version_code']}.zip"
        with zipfile.ZipFile(bundle) as original, zipfile.ZipFile(usb, 'w', zipfile.ZIP_DEFLATED) as z:
            metadata = json.loads(original.read('inventory.json'))
            rows = {i['target']: i for i in metadata['images']}
            files = []
            for name in ORDER:
                row = rows[name]
                data = original.read(row['file'])
                if sha256(data).hexdigest() != row['sha256']:
                    raise ValueError(name)
                z.writestr(row['file'], data)
                files.append(dict(path=row['file'], address=row['address']))
            # The signed USB digest covers this extra file and its policy. The
            # seven-file default writer and the OTA payload never address it.
            volume, metadata['clean_install'] = clean_volume(info['version_code'])
            z.writestr('fs_root.bin', volume)
            metadata.update(source=source, purpose='X7pro USB installation', public_key=public)
            z.writestr('inventory.json', encode(metadata))
            z.writestr('sftool.json', encode(dict(chip='SF32LB57', memory='NOR',
                         write_flash=dict(verify=True, files=files))))
            z.writestr('README.txt', ('仅限墨云芯 x7pro。请先备份整片 Flash 和 TF 卡，确认无待恢复升级。\n'
                       '使用 Mogo 官网浏览器烧录。fs_root.bin 仅限清装，严禁加入普通安装或 OTA。\n'
                       'Source and licenses: https://github.com/chopper1026/mogo-x7p/tree/'+source+'\n'))
        with zipfile.ZipFile(usb) as z:
            if (z.read('fs_root.bin') != volume or
                    len(files) != 7 or any(i['path'] == 'fs_root.bin' for i in files)):
                raise ValueError('Clean volume isolation failed')
            paths = {}
            targets = dict(main='main:1', resources='main:2', acpu='acpu', waveform='wave_table')
            for name in ('main', *dfu.COMPANIONS):
                path = Path(tmp)/dfu.TARGETS[name][1]
                path.write_bytes(z.read(rows[targets[name]]['file']))
                paths[name] = path
            loader = z.read(rows['dfu']['file'])
            if public.encode() not in loader and bytes.fromhex(public) not in loader:
                raise ValueError('DFU key mismatch')
        manifest = dfu.package_dfu(ota, dfu.BOARD_PROJECT/'ptab.json', paths, sign_key=key_file)
        with zipfile.ZipFile(ota) as z:
            if 'fs_root.bin' in z.namelist() or len(manifest['images']) != 4:
                raise ValueError('Unexpected OTA payload')
            key.public_key().verify(z.read('manifest.sig'), z.read('manifest.json'))
            for image in manifest['images']:
                if z.read(image['file']) != paths[image['target']].read_bytes():
                    raise ValueError('USB and OTA differ')
        sizes = {i['target']: i['size'] for i in manifest['images']}
        (out/'update.json').write_bytes(signed_feed(key, version, sizes, ota.read_bytes(), usb.read_bytes(), source))
        (out/'SHA256SUMS').write_text(''.join(
            f'{sha256(p.read_bytes()).hexdigest()}  {p.name}\n' for p in sorted(out.iterdir())))
        out.rename(target)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--key', required=True, type=Path)
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    build(args.key.resolve(), args.out.resolve())
