#!/usr/bin/env python3
"""Single-board X7P lab. No upstream, production secrets, command queue or automatic installs."""
import argparse
from datetime import datetime, timedelta, timezone
from hashlib import sha256
import hmac
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import io
import ipaddress
import json
import os
from pathlib import Path
import re
import secrets
import ssl
from socketserver import TCPServer
import threading
import time
from urllib.parse import parse_qs, urlsplit
import zipfile

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.asymmetric import ec, ed25519
from cryptography.x509.oid import NameOID, ExtendedKeyUsageOID

import package_dfu as dfu
from x7p_lab_logs import LogInbox, BLOCK
from x7p_lab_inbox import Deliveries
from x7p_lab_profile import check_endpoint, read_profile

ROOT = Path(__file__).resolve().parents[1] / 'outputs/x7p-lab/private'
IDENTITY = dict(product='mogo-x7p', board=dfu.BOARD, dfu_layout=dfu.LAYOUT, pair_version=dfu.PAIR_VERSION)
API = '/api/v1/'
UTC = timezone.utc


def put(path, value):
    with path.open('xb') as stream:
        os.fchmod(stream.fileno(), 0o600)
        stream.write(value if isinstance(value, bytes) else json.dumps(value).encode())


def setup_themes(root):
    private = root/'themes.pem'
    if not private.exists():
        if (root/'themes.pub').exists():
            raise ValueError('Missing theme signing key')
        key = ec.generate_private_key(ec.SECP256R1())
        put(private,key.private_bytes(ser.Encoding.PEM,ser.PrivateFormat.PKCS8,ser.NoEncryption()))
    key = ser.load_pem_private_key(private.read_bytes(),None)
    if not isinstance(key,ec.EllipticCurvePrivateKey) or not isinstance(key.curve,ec.SECP256R1):
        raise ValueError('Wrong theme signing key')
    public = key.public_key().public_bytes(ser.Encoding.X962,ser.PublicFormat.UncompressedPoint).hex()
    if not (root/'themes.pub').exists():
        put(root/'themes.pub',public.encode())
    if (root/'themes.pub').read_text()!=public:
        raise ValueError('Wrong theme public key')
    return key


def setup(root, host, port, *, local_test=False):
    check_endpoint(host, port, local_test=local_test)
    root.mkdir(parents=True, mode=0o700, exist_ok=False)
    setup_themes(root)
    issuer = ec.generate_private_key(ec.SECP256R1())
    tls = ec.generate_private_key(ec.SECP256R1())
    ota = ed25519.Ed25519PrivateKey.generate()
    now = datetime.now(UTC)

    def name(text):
        return x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, text)])

    def certificate(key, label, ca):
        builder = (x509.CertificateBuilder().subject_name(name(label)).issuer_name(name('X7P lab'))
                   .public_key(key.public_key()).serial_number(x509.random_serial_number())
                   .not_valid_before(now - timedelta(days=1)).not_valid_after(now + timedelta(days=90))
                   .add_extension(x509.BasicConstraints(ca, 0 if ca else None), critical=True))
        if not ca:
            # mbedTLS 2 also compares literal host strings against dNSName.
            builder = (builder.add_extension(x509.SubjectAlternativeName([
                x509.DNSName(host), x509.IPAddress(ipaddress.ip_address(host))]), critical=False)
                .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), critical=False))
        return builder.sign(issuer, hashes.SHA256())

    ca = certificate(issuer, 'X7P lab', True)
    put(root/'server.pem', certificate(tls, host, False).public_bytes(ser.Encoding.PEM))
    for file, key in (('tls.pem', tls), ('ota.pem', ota)):
        put(root/file, key.private_bytes(ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption()))
    put(root/'profile.json', dict(host=host, port=port, join=secrets.token_hex(32),
                                  ota=ota.public_key().public_bytes_raw().hex(),
                                  ca=ca.public_bytes(ser.Encoding.DER).hex()))


def load_release(root, cfg, path, version):
    """Only accept a lab-signed four-image ZIP for this exact channel."""
    if path.stat().st_size > dfu.ZIP_LIMIT:
        raise ValueError('Package exceeds limit')
    data = path.read_bytes()
    key = ser.load_pem_private_key((root/'ota.pem').read_bytes(), password=None)
    if key.public_key().public_bytes_raw().hex() != cfg['ota']:
        raise ValueError('Wrong lab signing key')
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        if len(z.infolist()) != 6 or any(entry.file_size > dfu.ZIP_LIMIT for entry in z.infolist()):
            raise ValueError('Expected four images, manifest and signature')
        raw = z.read('manifest.json')
        key.public_key().verify(z.read('manifest.sig'), raw)
        manifest = json.loads(raw)
        sizes = {}
        partitions = dfu.read_targets(dfu.BOARD_PROJECT/'ptab.json')
        for item in manifest['images']:
            target = item['target']
            addr, capacity = partitions[target]
            file = 'images/'+dfu.TARGETS[target][1]
            info = z.getinfo(file)
            if (target in sizes or file != item['file'] or addr != item['address'] or
                    info.CRC != item['crc32'] or not 0 < info.file_size == item['size'] <= capacity):
                raise ValueError('Unexpected release entry')
            sizes[target] = info.file_size
            image = z.read(file)
            dfu.check_identity(target, image)
            if target == 'main':
                code = dfu.image_version(image)
                if not all(b in image for b in (cfg['url'].encode(), cfg['join'].encode(),
                                                cfg['ota'].encode(), bytes.fromhex(cfg['ca']))):
                    raise ValueError('Wrong lab build')
    from version_info import parse_semver
    if (set(sizes) != {'main', *dfu.COMPANIONS} or manifest['format_version'] != 2 or
            manifest.get('migrate_flash_config') or manifest['board'] != dfu.BOARD or
            manifest['layout'] != dfu.LAYOUT or manifest['pair_version'] != dfu.PAIR_VERSION or
            code != manifest['version_code'] or code != parse_semver(version)['version_code']):
        raise ValueError('Wrong X7P version, pair or layout')
    digest = sha256(data).hexdigest()
    return dict(product='mogo-x7p', board=dfu.BOARD, layout=dfu.LAYOUT, pair_version=dfu.PAIR_VERSION,
                release_id=code, version_code=code, version_name=version, package_size=len(data),
                image_sizes=sizes, package_sha256=digest, package_sig=key.sign(digest.encode()).hex(),
                package_url=API+'ota/packages/'+str(code), mandatory=False), data


def valid_target(obj):
    return (all(obj.get(k) == v and type(obj[k]) is type(v) for k, v in IDENTITY.items())
            and type(obj.get('fw_code')) is int and 0 < obj['fw_code'] <= 0xffffffff)


class Lab(ThreadingHTTPServer):
    def __init__(self, root, release=None, *, local_test=False):
        self.cfg = read_profile(root/'profile.json', local_test=local_test)
        self.theme_key = setup_themes(root) if self.cfg.get('themes') else None
        self.mirror_only = False
        self.state = root/'device.json'
        self.device = json.loads(self.state.read_text()) if self.state.exists() else {}
        self.lock = threading.Lock()
        self.logs = LogInbox(root)
        self.inbox = Deliveries(root)
        self.release, self.payload = release or (None, None)
        self.tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.tls.minimum_version = ssl.TLSVersion.TLSv1_2
        self.tls.load_cert_chain(root/'server.pem', root/'tls.pem')
        super().__init__((self.cfg['host'], self.cfg['port']), Handler)

    def server_bind(self):
        # Avoid reverse DNS and its startup delay on an isolated network.
        TCPServer.server_bind(self)
        self.server_name, self.server_port = self.server_address[:2]

    def service_actions(self):
        with self.lock:
            self.logs.expire()

    def get_request(self):
        sock, addr = super().get_request()
        sock.settimeout(12)
        return self.tls.wrap_socket(sock, server_side=True, do_handshake_on_connect=False), addr

    def handle_error(self, request, client_address):
        print('lab connection closed', flush=True)

    def tag(self, chip):
        return hmac.digest(self.cfg['join'].encode(), chip.encode(), 'sha256').hex()

    def enroll(self, obj):
        token = obj.get('build_attest')
        chip = obj.get('chip_id')
        if not (valid_target(obj) and isinstance(chip, str) and re.fullmatch('[a-f0-9]{32}', chip)
                and isinstance(token, str) and hmac.compare_digest(token.encode(), self.cfg['join'].encode())):
            return 403, {}
        with self.lock:
            if self.device:
                return 409, {'error': 'already_paired'}
            paired = dict(tag=self.tag(chip), secret=secrets.token_hex(32))
            put(self.state, paired)
            self.device = paired
            return 200, dict(device_secret=paired['secret'], build_trust='test')

    def authenticated(self, command, path, body, headers):
        chip, stamp, mac = [headers.get('X-EPD-'+field, '') for field in ('Chip-ID','Timestamp','Signature')]
        if (not self.device or not re.fullmatch('[0-9]{1,10}', stamp) or abs(int(stamp)-time.time()) > 300
                or not hmac.compare_digest(self.device['tag'], self.tag(chip))):
            return False
        message = '\n'.join((command, path, stamp, sha256(body).hexdigest())).encode()
        expected = hmac.digest(self.device['secret'].encode(), message, 'sha256').hex()
        return hmac.compare_digest(mac.encode(), expected.encode())


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass  # No raw requests, device identity, user text or credentials in logs.

    def reply(self, code, event, data=None, mime='application/json', headers=None):
        now = int(time.time())
        if not isinstance(data, bytes):
            data = json.dumps(dict(data or {}, server_time=now), separators=(',', ':')).encode()
        self.send_response(code)
        self.send_header('Content-Type', mime)
        self.send_header('X-Server-Time', str(now))
        self.send_header('Content-Length', str(len(data)))
        self.send_header('Cache-Control', 'no-store')
        for key, value in (headers or {}).items():
            self.send_header(key, value)
        self.end_headers()
        if event == 'package':
            # A socket timeout on one sendall() bounds the entire package.
            # Bound stalls per TLS record and cap total time like the client.
            self.connection.settimeout(30)
            deadline = time.monotonic() + 600
            print(now, 'package-start', code, len(data), flush=True)
            view = memoryview(data)
            for offset in range(0, len(data), 16384):
                try:
                    if time.monotonic() >= deadline:
                        raise TimeoutError
                    self.wfile.write(view[offset:offset+16384])
                except OSError as err:
                    print(int(time.time()), 'package-stop', type(err).__name__, offset, flush=True)
                    self.close_connection = True
                    return
        else:
            self.wfile.write(data)
        print(now, event, code, len(data), flush=True)

    def package(self):
        lab = self.server
        data = lab.payload
        etag = '"'+lab.release['package_sha256'][:20]+'"'
        headers = {'ETag': etag, 'Accept-Ranges': 'bytes'}
        requested = self.headers.get('Range')
        status = 200
        if requested and self.headers.get('If-Range', etag) == etag:
            match = re.fullmatch(r'bytes=([0-9]{1,10})-', requested)
            if not match or int(match[1]) >= len(data):
                return self.reply(416, 'range', headers={'Content-Range': f'bytes */{len(data)}'})
            start = int(match[1])
            headers['Content-Range'] = f'bytes {start}-{len(data)-1}/{len(data)}'
            data, status = data[start:], 206
        self.reply(status, 'package', data, 'application/zip', headers)

    def do_GET(self):
        self.dispatch(False)

    def do_POST(self):
        self.dispatch(True)

    def dispatch(self, post):
        lab = self.server
        try:
            url = urlsplit(self.path)
            query = parse_qs(url.query, max_num_fields=12)
            length = int(self.headers.get('Content-Length', '0'))
            log_chunk = post and re.fullmatch(r'/api/v1/logs/[0-9a-f]{24}/[0-9]{1,7}',url.path)
            if (url.netloc or url.scheme or url.fragment or self.headers.get('Transfer-Encoding')
                    or len(self.headers.get_all('Content-Length', [])) > 1 or not 0 <= length <= (BLOCK if log_chunk else 8192)
                    or (not post and length)):
                raise ValueError
            body = self.rfile.read(length)
            obj = json.loads(body) if post and not log_chunk else {}
            if not isinstance(obj, dict) or len(body) != length:
                raise ValueError
        except (ValueError, RecursionError):
            return self.reply(400, 'format')
        path = url.path
        if not post and self.headers.get('X-Mogo-Device') == 'x7p' and self.server.theme_key:
            from x7p_lab_themes import ROOTS, release
            if path.startswith(ROOTS):
                data = release(path, self.server.theme_key, int(time.time()))
                if data is None:
                    return self.reply(404, 'theme-object')
                return self.reply(200, 'theme-object', data, 'application/octet-stream')
        if not post and path.startswith('/api/v2/components') and self.headers.get('X-Mogo-Device') == 'x7p':
            from x7p_lab_themes import BASE, assets
            if path == BASE or path.startswith(BASE+'/'):
                if lab.mirror_only:
                    return self.reply(503, 'primary-disabled')
                data = assets().get(path)
                if data is None:
                    return self.reply(404, 'theme')
                return self.reply(200, 'theme', data, 'image/png' if path.endswith('.png') else 'application/json')
            from x7p_lab_weather import weather
            data = weather(path, query)
            if data is None:
                return self.reply(404, 'weather')
            return self.reply(200, 'weather', data, 'image/png' if isinstance(data, bytes) else 'application/json')
        if post and path == API+'device/register':
            code, result = lab.enroll(obj)
            return self.reply(code, 'register', result)
        if not lab.authenticated(self.command, path, body, self.headers):
            return self.reply(401, 'auth')
        if path.startswith(API+'inbox/'):
            route = path[len(API+'inbox/'):]
            if url.query:
                return self.reply(400,'inbox')
            if not post and route=='list':
                return self.reply(200,'inbox-list',dict(items=lab.inbox.pending()))
            match=re.fullmatch('(data|ack)/([a-f0-9]{32})',route)
            if match and post and match[1]=='ack':
                if not lab.inbox.acknowledge(match[2],obj):
                    return self.reply(409,'inbox-ack')
                return self.reply(200,'inbox-ack',dict(received=match[2]))
            if match and not post and match[1]=='data':
                stream=lab.inbox.open(match[2])
                if stream:
                    with stream:
                        size=os.fstat(stream.fileno()).st_size
                        self.send_response(200)
                        self.send_header('Content-Type','application/octet-stream')
                        self.send_header('Content-Length',str(size))
                        self.send_header('X-Server-Time',str(int(time.time())))
                        self.send_header('Cache-Control','no-store')
                        self.end_headers()
                        self.connection.settimeout(30)
                        deadline=time.monotonic()+1200
                        sent=0
                        while sent<size:
                            chunk=stream.read(min(size-sent,16384))
                            if not chunk or time.monotonic()>=deadline:
                                self.close_connection=True
                                return
                            self.wfile.write(chunk)
                            sent+=len(chunk)
                        return
            return self.reply(404,'inbox')
        if post and path.startswith(API+'logs/'):
            with lab.lock:
                code, data = lab.logs.post(path[len(API+'logs/'):], body, obj)
            return self.reply(code, 'diagnostics', data)
        if lab.release and not post and path == lab.release['package_url']:
            return self.package()
        if post and path == API+'ota/status':
            state = obj.get('state')
            if (not lab.release or obj.get('release_id') != lab.release['release_id'] or
                    state not in ('downloading', 'verified', 'installed', 'failed', 'boot_failed')):
                return self.reply(400, 'status')
            detail = obj.get('error_detail')
            if state == 'failed' and detail in ('download_error','sig_mismatch','sha256_mismatch'):
                state += ' ' + detail
            return self.reply(200, state)
        check = not post and path == API+'ota/check'
        if check:
            obj = {k: v[0] for k, v in query.items() if len(v)==1}
            for key in ('pair_version', 'fw_code'):
                if re.fullmatch('[0-9]{1,10}', obj.get(key, '')):
                    obj[key] = int(obj[key])
        elif not post or path != API+'device/checkin':
            return self.reply(404, 'unknown')
        if not valid_target(obj):
            return self.reply(400, 'identity')
        offer = lab.release if lab.release and lab.release['version_code'] > obj['fw_code'] else None
        self.reply(200, ('check' if check else 'checkin')+' fw='+str(obj['fw_code']),
                   dict(build_trust='test', checkin_interval_s=3600, ota=offer))


def main():
    os.umask(0o077)
    cli = argparse.ArgumentParser(description=__doc__)
    commands = cli.add_subparsers(dest='action', required=True)
    init = commands.add_parser('init')
    init.add_argument('host')
    init.add_argument('--port', type=int, default=19443)
    commands.add_parser('themes-init')
    commands.add_parser('inbox-add').add_argument('file',type=Path)
    serve = commands.add_parser('serve')
    serve.add_argument('--mirror-only', action='store_true')
    serve.add_argument('--package', type=Path)
    serve.add_argument('--version')
    args = cli.parse_args()
    if args.action == 'init':
        setup(ROOT, args.host, args.port)
        print(ROOT/'profile.json')
        return
    if args.action == 'inbox-add':
        read_profile(ROOT/'profile.json')
        Deliveries(ROOT).stage(args.file)
        return
    if args.action == 'themes-init':
        read_profile(ROOT/'profile.json')
        setup_themes(ROOT)
        return
    if bool(args.package) != bool(args.version):
        cli.error('Provide both --version and --package, or neither')
    cfg = read_profile(ROOT/'profile.json')
    release = load_release(ROOT, cfg, args.package, args.version) if args.package else None
    with Lab(ROOT, release) as lab:
        lab.mirror_only = args.mirror_only
        print('X7P LAN', cfg['url'], 'offer', args.version, flush=True)
        try:
            lab.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == '__main__':
    main()
