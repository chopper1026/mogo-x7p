"""Local TLS client against a disposable lab. No real board enrollment."""
from hashlib import sha256
import hmac
from http.client import HTTPSConnection
import json
from pathlib import Path
import socket
import ssl
import sys
from tempfile import TemporaryDirectory
from threading import Thread
import time
from urllib.parse import urlencode
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools'))
from x7p_lab import API, IDENTITY, Lab, setup, check_endpoint, read_profile, load_release, dfu, ed25519
from x7p_lab_weather import BASE, WX, CITY


def fixture(root, cfg):
    parts = dict(resources=b'r', acpu=b'a', waveform=b'w')
    words = [num for data in parts.values() for num in (len(data), zlib.crc32(data))]
    main = (bytes(dfu.BINDING_OFFSET)+dfu.BINDING.pack(dfu.LAYOUT.encode(), *words)
            +dfu.VERSION_TAG.pack(b'X7V1', 10101, 10101^0xffffffff)
            +cfg['url'].encode()+cfg['join'].encode()+cfg['ota'].encode()+bytes.fromhex(cfg['ca']))
    paths = {}
    for name, data in dict(parts, main=main).items():
        paths[name] = root/name
        paths[name].write_bytes(data)
    package = root/'offer.zip'
    dfu.package_dfu(package, dfu.BOARD_PROJECT/'ptab.json', paths, sign_key=root/'ota.pem')
    for profile, version in ((cfg, '0.1.1-alpha.2'), (dict(cfg, join='1'*64), '0.1.1-alpha.1')):
        try:
            load_release(root, profile, package, version)
        except ValueError:
            continue
        raise AssertionError('incorrect version or profile accepted')
    return load_release(root, cfg, package, '0.1.1-alpha.1')


def run(root, optional_release=None):
    host = '127.0.0.1'
    with socket.socket() as sock:
        sock.bind((host, 0))
        port = sock.getsockname()[1]
    setup(root, host, port, local_test=True)
    cfg = read_profile(root/'profile.json', local_test=True)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_verify_locations(cadata=bytes.fromhex(cfg['ca']))
    release = optional_release or fixture(root, cfg)
    offer, package = release
    chip = '1a'*16
    key = None
    def call(path, obj=None, *, expected=200, headers=None, stamp=None, sign=True):
        method = 'GET' if obj is None else 'POST'
        data = b'' if obj is None else obj if isinstance(obj, bytes) else json.dumps(obj).encode()
        headers = dict(headers or {})
        if key and sign:
            when = str(int(time.time()) if stamp is None else stamp)
            message = '\n'.join([method, path.split('?')[0], when, sha256(data).hexdigest()])
            mac = hmac.digest(key.encode(), message.encode(), 'sha256').hex()
            headers.update({'X-EPD-Chip-ID':chip,'X-EPD-Timestamp':when,'X-EPD-Signature':mac})
        conn = HTTPSConnection(host, port, context=ctx, timeout=5)
        try:
            conn.request(method, path, data, headers)
            res = conn.getresponse()
            raw = res.read()
            assert int(res.getheader('X-Server-Time')) > 0 and res.status == expected, res.status
            assert len(raw)==int(res.getheader('Content-Length'))
            return (json.loads(raw) if res.getheader('Content-Type')=='application/json' else raw),res
        finally:
            conn.close()

    with Lab(root, release, local_test=True) as server:
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            import x7p_lab_themes as themes
            public = {'X-Mogo-Device':'x7p'}
            catalog = call(themes.BASE, headers=public)[0]
            assert [p['totalCount'] for p in catalog['packs']]==[24,4,4]
            server.mirror_only=True
            call(themes.BASE,headers=public,expected=503)
            for index,base in enumerate(themes.ROOTS):
                wire=call(base+'index',headers=public)[0]
                assert wire[128:129]==b'\n'
                doc=json.loads(wire[129:])
                assert doc['schema']==('mogo-nav-bg-v1' if index else 'mogo-theme-v1')
                for digest in [doc['catalog'],*doc['packs'].values()]:
                    payload=call(base+'objects/'+digest,headers=public)[0]
                    assert sha256(payload).hexdigest()==digest
                    for art in json.loads(payload).get('items',[]):
                        png=call(base+'objects/'+art['sha256'],headers=public)[0]
                        assert len(png)==art['sizeBytes'] and sha256(png).hexdigest()==art['sha256']
            server.mirror_only=False
            target = dict(IDENTITY, fw_code=offer['version_code']-1)
            enroll = dict(target, chip_id=chip, build_attest=cfg['join'])
            call(API+'device/register', dict(enroll,build_attest=''), expected=403)
            call(API+'device/register', dict(enroll,product='mogo-e4p'), expected=403)
            key = call(API+'device/register', enroll)[0]['device_secret']
            call(API+'device/register', enroll, expected=409)
            assert chip not in (root/'device.json').read_text()
            call(API+'device/checkin', target, stamp=1, expected=401)
            call(API+'device/checkin', dict(target,pair_version=0), expected=400)
            assert call(API+'device/checkin', target)[0]['ota']==offer
            assert call(API+'ota/check?'+urlencode(target))[0]['ota']==offer
            assert call(API+'ota/check?'+urlencode(dict(target,fw_code=offer['version_code'])))[0]['ota'] is None
            path = offer['package_url']
            call(path, expected=401, sign=False)
            raw, res = call(path)
            assert raw == package
            etag = res.getheader('ETag')
            assert etag=='"'+sha256(raw).hexdigest()[:20]+'"'
            part = {'Range':'bytes=201-', 'If-Range':etag}
            assert call(path,headers=part,expected=206)[0]==raw[201:]
            assert call(path,headers=dict(part, **{'If-Range':'"old"'}))[0]==raw
            call(path,headers={'Range':f'bytes={len(raw)}-'},expected=416)
            for state in ('downloading','verified','installed','failed','boot_failed'):
                call(API+'ota/status', dict(state=state, release_id=offer['release_id']))
            call(API+'ota/status', dict(state='installed', release_id=1), expected=400)
            call('/other', expected=404)
            inbox = API+'inbox/'
            call(inbox+'list',sign=False,expected=401)
            assert call(inbox+'list')[0]['items']==[]
            source=root/'云端收件.txt'
            sample=('X7pro 文件接收。\n'*7000).encode()
            source.write_bytes(sample)
            token=server.inbox.stage(source)
            source.write_bytes(b'changed locally')
            items=call(inbox+'list')[0]['items']
            assert items==[dict(id=token,name=source.name,size=len(sample),sha256=sha256(sample).hexdigest())]
            download=inbox+'data/'+token
            ack=inbox+'ack/'+token
            call(download,sign=False,expected=401)
            call(download+'?file=/tmp',expected=400)
            call(inbox+'data/../profile.json',expected=404)
            assert call(download)[0]==sample
            call(ack,dict(sha256='0'*64),expected=409)
            receipt=dict(sha256=items[0]['sha256'])
            call(ack,receipt,sign=False,expected=401)
            assert call(inbox+'list')[0]['items']==items
            for _ in range(2):
                assert call(ack,receipt)[0]['received']==token
            call(download,expected=404)
            assert not call(inbox+'list')[0]['items']
            assert source.read_bytes()==b'changed locally'
            for name in ['bad.exe','bad?.txt','PRN.ttf','.hidden.txt','zero.epub','link.txt']:
                item=root/name
                if name=='link.txt':
                    item.symlink_to(source)
                else:
                    item.write_bytes(b'' if name=='zero.epub' else b'x')
                try:
                    server.inbox.stage(item)
                except ValueError:
                    continue
                raise AssertionError(name)
            logs = API+'logs/'
            sample = (b'\n# syslog fmt=1 tz=UTC+8 session=2 product=mogo-x7p fw=0.1.1-alpha.2\n'
                      b'---- +25200000ms sleep elapsed_s=25200 deep_returns=17 timer_wakes=16\n'
                      b'---- +25200000ms sleep before_mv=4130 wake_mv=-1\n'
                      b'---- +25200000ms wireless page=19 phase=4 rc=-7\n'
                      +b'2026-12-22 08:45:00 +37ms page=2 from=1\n'*2000)
            start = dict(size=len(sample))
            call(logs+'start', start, sign=False, expected=401)
            call(logs+'start', dict(size=8388609), expected=413)
            job = logs+call(logs+'start', start)[0]['ticket']+'/'
            call(job+'0', sample[:32])
            call(job+'cancel', {})
            call(job+'finish', {}, expected=409)
            for bad in (b'password=test\n',sample[:-1],sample+b'ssid=private\n'):
                job = logs+call(logs+'start',dict(size=len(bad)))[0]['ticket']+'/'
                for i in range(0,len(bad),65536):
                    call(job+str(i),bad[i:i+65536])
                call(job+'finish', {}, expected=400)
            assert not list((root/'logs').iterdir())
            job = logs+call(logs+'start',start)[0]['ticket']+'/'
            call(job+'1', sample[:30],expected=409)
            for i in range(0,len(sample),65536):
                assert call(job+str(i),sample[i:i+65536])[0]['received']==min(i+65536,len(sample))
            receipt = call(job+'finish',{})[0]
            saved = root/'logs'/(receipt['code']+'.log')
            assert len(receipt['code'])==9 and receipt['size']==len(sample)
            assert saved.read_bytes()==sample and not saved.stat().st_mode&0o077
            call(job+'finish',{},expected=409)
            call(logs+receipt['code'],expected=404)
            def weather(path):
                return call(path, headers={'X-Mogo-Device':'x7p'}, sign=False)[0]
            assert weather(BASE)['components'][0]['enabled']
            assert weather(WX+'auto-location')['name']==CITY['name']
            assert weather(WX+'locations?q='+urlencode({'q':'北京'})[2:])['total']==1
            assert len(weather(WX+'forecast?locationId='+CITY['locationId'])['days'])==2
            for item in weather(WX+'backgrounds')['items']:
                assert sha256(weather(item['url'])).hexdigest()==item['sha256']
        finally:
            server.shutdown()
            thread.join()
    with Lab(root, local_test=True) as restarted:
        assert restarted.device['secret']==key and restarted.release is None
    if not optional_release:
        pub = ed25519.Ed25519PublicKey.from_public_bytes(bytes.fromhex(cfg['ota']))
        pub.verify(bytes.fromhex(offer['package_sig']), sha256(raw).hexdigest().encode())
    print('PASS X7P TLS 1.2 pairing, signed requests, weather, four-image OTA and resume',len(package))


if __name__ == '__main__':
    for bad in ['0.0.0.0','127.0.0.1','8.8.8.8','::','169.254.1.1','lab.invalid']:
        try:
            check_endpoint(bad,19443)
        except ValueError:
            continue
        raise AssertionError('host is not a LAN address')
    with TemporaryDirectory() as tmp:
        run(Path(tmp)/'lab')
