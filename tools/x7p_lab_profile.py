"""Build-side checks shared by the X7P LAN service and HCPU image."""
import hashlib
import ipaddress
import json
import os
from pathlib import Path
import re

PRIVATE = tuple(ipaddress.ip_network(n) for n in ('10.0.0.0/8', '172.16.0.0/12', '192.168.0.0/16'))


def check_endpoint(host, port, *, local_test=False):
    ip = ipaddress.IPv4Address(host)
    if not (any(ip in net for net in PRIVATE) or (local_test and host == '127.0.0.1')):
        raise ValueError('X7P requires a private LAN address')
    if str(ip) != host or type(port) is not int or not 1024 <= port <= 65535:
        raise ValueError('Invalid LAN endpoint')


def read_profile(path=None, *, local_test=False):
    path = path or os.environ.get('X7P_LAB_PROFILE')
    if not path:
        return None
    source = Path(path)
    if not source.is_absolute() or source.stat().st_mode & 0o077:
        raise ValueError('Use an absolute owner-only X7P profile path')
    cfg = json.loads(source.read_text())
    check_endpoint(cfg['host'], cfg['port'], local_test=local_test)
    for field in ('join', 'ota'):
        if not re.fullmatch('[0-9a-f]{64}', cfg[field]):
            raise ValueError('Invalid X7P profile field '+field)
    cert = bytes.fromhex(cfg['ca'])
    if not 256 <= len(cert) <= 4096 or cert[0] != 0x30:
        raise ValueError('Invalid DER trust anchor')
    public = source.with_name('themes.pub')
    cfg['themes'] = public.read_text() if public.exists() else ''
    if cfg['themes'] and not re.fullmatch('04[0-9a-f]{128}',cfg['themes']):
        raise ValueError('Invalid X7P theme public key')
    cfg['url'] = 'https://{}:{}'.format(cfg['host'], cfg['port'])
    cfg['id'] = hashlib.sha256(cert + cfg['url'].encode() + bytes.fromhex(cfg['ota'])).hexdigest()[:16]
    return cfg


def generate_header(build, cfg):
    path = Path(build) / 'x7p_lab_config.h'
    path.parent.mkdir(exist_ok=True, parents=True)
    content = '#pragma once\n'
    if os.getenv('X7P_PUBLIC_OTA') == '1':
        if cfg:
            raise ValueError('Do not mix LAN and public OTA')
        content += '#define X7P_PUBLIC_OTA 1\n#define X7P_CHANNEL_ID "public"\n'
    elif cfg:
        if cfg.get('themes'):
            content += f'#define X7P_THEME_PUBLIC "{cfg["themes"]}"\n'
        data = ','.join(str(b) for b in bytes.fromhex(cfg['ca']))
        content += (f'#define X7P_LAB_HOST "{cfg["host"]}"\n'
                    f'#define X7P_LAB_PORT {cfg["port"]}\n'
                    f'#define X7P_CHANNEL_ID "{cfg["id"]}"\n'
                    f'#define X7P_LAB_CA {{{data}}}\n')
    else:
        content += '#define X7P_CHANNEL_ID "offline"\n'
    if not path.exists() or path.read_text() != content:
        path.write_text(content)
    return str(path)
