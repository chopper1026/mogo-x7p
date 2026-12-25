"""Local HTTPS fixture. The test executable may only reach this loopback port."""
import hashlib
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/"tools"))
import x7p_lab_themes as themes
from cryptography.hazmat.primitives import serialization as ser
from cryptography.hazmat.primitives.asymmetric import ec, utils
from cryptography.hazmat.primitives import hashes

SIGNER = ec.generate_private_key(ec.SECP256R1())
import http.server
import json
import os
import ssl
import struct
import subprocess
import threading
import urllib.parse
import zlib


def chunk(tag, body):
    return struct.pack('>I', len(body)) + tag + body + struct.pack('>I', zlib.crc32(tag+body))


def image(level):
    pixels = (b'\0'+bytes([level])*684)*472
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 684, 472, 8, 0, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(pixels)) + chunk(b'IEND', b''))


CITY = dict(locationId='101010100', name='北京', admin1='北京', admin2='', country='中国',
            timezone='Asia/Shanghai', lat=39.9, lon=116.4)
BASE = '/api/v2/components'
SCENES = ('sun', 'rain', 'cloud', 'snow', 'fog', 'storm', 'dust', 'sleet', 'overcast')
IMAGES = {BASE+'/weather/backgrounds/'+key+'.png': image(32+i*16) for i, key in enumerate(SCENES)}


def response(path, query, scenario):
    if path.startswith('/api/v2/weather-background-releases/'):
        raw=json.dumps(response(BASE+'/weather/backgrounds',{},'ok'),ensure_ascii=False).encode()
        issued=1797847200
        if path.endswith('/index'):
            index=themes.encode(dict(schema='mogo-weather-bg-v1',version=issued,issued=issued,
                        expires=issued+86400,catalog=hashlib.sha256(raw).hexdigest(),packs={}))
            r,s=utils.decode_dss_signature(SIGNER.sign(index,ec.ECDSA(hashes.SHA256())))
            return f'{r:064x}{s:064x}\n'.encode()+index
        return {hashlib.sha256(obj).hexdigest():obj for obj in [raw,*IMAGES.values()]}[path.split('/')[-1]]
    if path.startswith(themes.ROOTS):
        issued = 1797847200 + {'mirror-old':-3600,'mirror-expired':-86400,'mirror-future':3600}.get(scenario,0)
        data = themes.release(path,SIGNER,issued)
        if scenario=='mirror-bad' and path.endswith('/index'):
            return data[:-1]+b'!'
        if scenario=='mirror-object' and '/objects/' in path:
            return data[:-1]+b'!'
        return data
    if path.startswith(themes.BASE):
        data = themes.assets()[path]
        if scenario=='partial' and path.endswith('/mountains'):
            doc=json.loads(data)
            doc['items'][0]['sha256']='0'*64
            return doc
        if scenario=='bad-mountains' and path.endswith('/mountains'):
            return data.replace(b'"width":684', b'"width":600')
        if scenario=='art-bad' and not path.endswith('.png') and path!=themes.BASE:
            doc=json.loads(data)
            for item in doc['items']:
                item['sha256']='0'*64
            return doc
        if scenario=='art-bad' and path.endswith('.png'):
            return data[:-1]+bytes([data[-1]^1])
        return data
    if path == BASE:
        return dict(schemaVersion=1, components=[dict(schemaVersion=1, code='weather',
                                                      enabled=scenario!='disabled', available=True)])
    if path == BASE+'/weather/auto-location':
        return CITY
    if path == BASE+'/weather/locations':
        assert query['q'] == ['北京 &+'] and query['pageSize'] == ['20']
        page = int(query['page'][0])
        cities = [dict(CITY, name=f'北京{i}') for i in range(20*page,min(20*page+20,25))]
        return dict(locations=cities, page=page, total=25, pageSize=20)
    if path == BASE+'/weather/forecast':
        assert query == {'locationId':['101010100'], 'maxAgeHours':['10']}
        location = dict(CITY, lon=82 if scenario=='wrong' else 116.4)
        days = [dict(date=f'2026-12-{21+i}', minC=-1, maxC=9, conditionCode=code,
                     conditionText='晴' if not i else '雨', dayHumidityPct=42,
                     sunrise=None, sunset=None) for i, code in enumerate(('100', '301'))]
        return dict(schemaVersion=1, source='QWeather', location=location, days=days, stale=False,
                    fetchedAt='2026-12-21T10:00:00Z', freshUntil='2026-12-21T14:00:00Z',
                    serveUntil='2026-12-21T20:00:00Z')
    if path == BASE+'/weather/backgrounds':
        items = [dict(key=key, url=url, sizeBytes=len(body), sha256=hashlib.sha256(body).hexdigest())
                 for key, (url,body) in zip(SCENES, IMAGES.items())]
        if scenario == 'hash':
            items[-1]['sha256'] = '0'*64
        if scenario == 'escape':
            items[0]['url'] += '/../../other'
        return dict(enabled=True, revision=1, width=684, height=472, items=items)
    return IMAGES[path]


class Weather(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def date_time_string(self, timestamp=None):
        return 'Mon, 21 Dec 2026 10:01:00 GMT'

    def do_GET(self):
        edge=self.request_version=='HTTP/1.0'
        assert 'Authorization' not in self.headers
        assert self.headers['User-Agent']=='Mogo-X7pro/1.0'
        if not edge:
            assert self.headers['X-Mogo-Device']=='x7p'
            Weather.scenario=self.headers['Test-Scenario']
        url = urllib.parse.urlsplit(self.path)
        mode=Weather.scenario
        result = response(url.path, urllib.parse.parse_qs(url.query), mode)
        data = result if isinstance(result,bytes) else json.dumps(result,ensure_ascii=False).encode()
        if mode == 'oversize':
            data += b' '*9000
        failed=not edge and (mode.startswith('mirror') or mode in ('gateway','business'))
        if mode in ('mirror-switch','mirror-mismatch','mirror-primary'):
            failed=not edge and mode!='mirror-primary' and '/objects/' in url.path
            if edge and mode=='mirror-mismatch' and url.path.endswith('/index'):
                doc=json.loads(data[129:])
                doc['catalog']='a'*64
                index=themes.encode(doc)
                r,s=utils.decode_dss_signature(SIGNER.sign(index,ec.ECDSA(hashes.SHA256())))
                data=f'{r:064x}{s:064x}\n'.encode()+index
        if mode=='business':
            data=b'{"code":"CITY_SELECTION_REQUIRED"}'
        self.send_response(503 if failed else 302 if mode=='redirect' else 200)
        if mode == 'duplicate':
            self.send_header('Date', self.date_time_string())
        self.send_header('Content-Length',str(len(data)))
        self.end_headers()
        self.wfile.write(data)


def run_controls(out, **options):
    cert, key = out/'server.crt', out/'server.key'
    subprocess.run(['openssl','req','-x509','-newkey','rsa:2048','-nodes','-days','1',
                    '-subj','/CN=localhost','-addext','subjectAltName=DNS:localhost,IP:127.0.0.1',
                    '-keyout',key,'-out',cert], stderr=subprocess.DEVNULL, check=True)
    with http.server.HTTPServer(('127.0.0.1',0),Weather) as server, http.server.HTTPServer(('127.0.0.1',0),Weather) as edge:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(cert,key)
        server.socket = ctx.wrap_socket(server.socket,server_side=True)
        thread = threading.Thread(target=server.serve_forever,daemon=True)
        thread.start()
        plain=threading.Thread(target=edge.serve_forever,daemon=True)
        plain.start()
        try:
            env = dict(options.pop('env',os.environ), WX_CA=str(cert), WX_PORT=str(server.server_port), EDGE_PORT=str(edge.server_port))
            env['THEME_PUBLIC'] = SIGNER.public_key().public_bytes(ser.Encoding.X962,ser.PublicFormat.UncompressedPoint).hex()
            subprocess.run([out/'controls'],cwd=out,env=env,check=True,**options)
        finally:
            server.shutdown()
            thread.join()
            edge.shutdown()
            plain.join()
