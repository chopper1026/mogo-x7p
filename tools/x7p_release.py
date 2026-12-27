"""Build public X7pro artifacts. Never publish, flash or read a LAN profile."""
import argparse
from hashlib import sha256
import io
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


def release_notes(version):
    # Bind the reviewed, version-specific text to the same commit as the images.
    path = ROOT/'docs/ota'/f'{version}.txt'
    notes = path.read_text(encoding='utf-8').strip()
    if not notes or len(notes.encode('utf-8')) > 383 or any(
            not ch.isprintable() and ch != '\n' for ch in notes):
        raise ValueError(f'{path}: expected 1–383 UTF-8 bytes of release notes')
    return notes


def signed_feed(key, version, images, package, usb, source, notes, compact=None):
    code = parse_semver(version)['version_code']
    digest = sha256(package).hexdigest()
    offer = dict(product='mogo-x7p', board=dfu.BOARD, layout=dfu.LAYOUT,
                 pair_version=dfu.PAIR_VERSION, version_name=version, version_code=code,
                 release_id=code, changelog=notes, package_size=len(package), image_sizes=images,
                 package_sha256=digest, package_sig=key.sign(digest.encode()).hex(),
                 usb_sha256=sha256(usb).hexdigest(), usb_size=len(usb), source=source)
    if compact:
        offer['compact'] = compact
    payload = encode({'ota': offer})
    wire = b'{"signed":' + payload + b',"signature":"' + key.sign(payload).hex().encode() + b'"}\n'
    if len(wire) > 8192:
        raise ValueError('OTA feed exceeds device limit')
    return wire


USB_NAMES = dict(main='main:1', resources='main:2', acpu='acpu', waveform='wave_table',
                 dfu='dfu', ftab='ftab', bootloader='bootloader')


def previous_images(directory, public_key, next_code):
    """Authenticate the previous public USB archive before comparing any image."""
    wire = json.loads((directory/'update.json').read_bytes())
    public_key.verify(bytes.fromhex(wire['signature']), encode(wire['signed']))
    offer = wire['signed']['ota']
    version = offer['version_name']
    if (offer['product'], offer['board'], offer['layout'], offer['pair_version']) != (
            'mogo-x7p', dfu.BOARD, dfu.LAYOUT, dfu.PAIR_VERSION) or '-beta.' not in version or not (
            0 < parse_semver(version)['version_code'] == offer['version_code'] < next_code):
        raise ValueError('Expected an earlier X7P beta release')
    data = (directory/f'mogo-x7p-{version}-usb.zip').read_bytes()
    if len(data) != offer['usb_size'] or sha256(data).hexdigest() != offer['usb_sha256']:
        raise ValueError('Previous USB digest mismatch')
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        return {name: z.read(Path(check.TARGETS[target]).name) for name, target in USB_NAMES.items()}


def build_ota(ota, paths, previous, key_file, key, refresh_loader=False):
    """One legacy-compatible ZIP per version. A second signed ZIP shares its prefix."""
    if paths['bootloader'].read_bytes() != previous['bootloader']:
        raise ValueError('Bootloader changed: review USB migration before publishing')
    changed = {name for name in dfu.TARGETS if paths[name].read_bytes() != previous[name]}
    loader = refresh_loader or bool(changed & {'dfu', 'ftab'})
    selected = {n: paths[n] for n in dfu.TARGETS if loader or n not in ('dfu', 'ftab')}
    prefix = {'main', *changed} if not loader else set()
    ptab = dfu.BOARD_PROJECT/'ptab.json'

    def create(path, images, **kwargs):
        manifest = dfu.package_dfu(path, ptab, images, sign_key=key_file, **kwargs)
        with zipfile.ZipFile(path) as z:
            payload = z.read('manifest.json')
            key.public_key().verify(z.read('manifest.sig'), payload)
            if (json.loads(payload) != manifest or len(z.namelist()) != len(images) + 2 or
                    {i['target'] for i in manifest['images']} != images.keys()):
                raise ValueError('Unexpected OTA payload')
            for image in manifest['images']:
                if z.read(image['file']) != images[image['target']].read_bytes():
                    raise ValueError('USB and OTA differ')
        return {i['target']: i['size'] for i in manifest['images']}

    sizes = create(ota, selected, prefix=prefix)
    compact = None
    if prefix and len(prefix) < 4:
        with tempfile.TemporaryDirectory(dir=ota.parent) as tmp:
            small = Path(tmp)/'compact.zip'
            create(small, {n: paths[n] for n in prefix}, partial=True)
            with zipfile.ZipFile(small) as z:
                split = z.getinfo('manifest.json').header_offset
            data = small.read_bytes()
            if ota.read_bytes()[:split] != data[:split] or len(data) - split > 1024:
                raise ValueError('Invalid compact ZIP prefix or tail')
            if len(data) < ota.stat().st_size:
                digest = sha256(data).hexdigest()
                base = sha256()
                for name in dfu.TARGETS:
                    if name not in prefix:
                        base.update(paths[name].read_bytes())
                compact = dict(mask=sum(1 << i for i, n in enumerate(dfu.TARGETS) if n in prefix),
                               dfu_size=paths['dfu'].stat().st_size, ftab_size=paths['ftab'].stat().st_size,
                               base=base.hexdigest(), prefix=split, tail=data[split:].hex(),
                               sha256=digest, sig=key.sign(digest.encode()).hex())
    return sizes, compact


def build(key_file, target, previous_dir, refresh_loader=False):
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
    previous = previous_images(previous_dir, key.public_key(), info['version_code'])
    if target.exists():
        raise FileExistsError(target)
    git = ['git', '-C', str(ROOT)]
    source = subprocess.check_output(git+['rev-parse', 'HEAD'], text=True).strip()
    def check_tree():
        if subprocess.check_output(git+['status', '--porcelain', '--ignore-submodules=dirty']) or \
                subprocess.check_output(git+['rev-parse', 'HEAD'], text=True).strip() != source:
            raise ValueError('Build from a clean source commit')
    check_tree()
    subprocess.run(git+['ls-files', '--error-unmatch', f'docs/ota/{version}.txt'], check=True)
    notes = release_notes(version)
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
            for name, image in USB_NAMES.items():
                path = Path(tmp)/(name + '.bin')
                path.write_bytes(z.read(rows[image]['file']))
                paths[name] = path
            loader = z.read(rows['dfu']['file'])
            if public.encode() not in loader and bytes.fromhex(public) not in loader:
                raise ValueError('DFU key mismatch')
        sizes, compact = build_ota(ota, paths, previous, key_file, key, refresh_loader)
        print('OTA images:', ', '.join(sizes), 'compact mask:', compact['mask'] if compact else 'none')
        (out/'update.json').write_bytes(signed_feed(key, version, sizes, ota.read_bytes(),
                                                   usb.read_bytes(), source, notes, compact))
        (out/'SHA256SUMS').write_text(''.join(
            f'{sha256(p.read_bytes()).hexdigest()}  {p.name}\n' for p in sorted(out.iterdir())))
        out.rename(target)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--key', required=True, type=Path)
    parser.add_argument('--out', required=True, type=Path)
    parser.add_argument('--previous', required=True, type=Path, help='Previous approved beta release directory')
    parser.add_argument('--refresh-loader', action='store_true', help='Repeat a paired migration for skipped releases')
    args = parser.parse_args()
    build(args.key.resolve(), args.out.resolve(), args.previous.resolve(), args.refresh_loader)
