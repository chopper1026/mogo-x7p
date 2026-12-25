"""Opt-in public GET smoke test. No device identity, cookies or location logging."""
import ast
import hashlib
import ssl
import tempfile
import subprocess
import json
from pathlib import Path
import re
import time
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from io import BytesIO
from PIL import Image
from cryptography.hazmat.primitives.asymmetric import ec, utils
from cryptography.hazmat.primitives import hashes

ROOT = Path(__file__).resolve().parents[2]
certificates=(ROOT/'SiFli-SDK/external/mbedtls_228/ports/src/tls_certificate.c').read_text()
tls=ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
tls.load_verify_locations(cadata=''.join(ast.literal_eval(x) for x in re.findall(r'^".*?"',certificates,re.M)))
tls.maximum_version=ssl.TLSVersion.TLSv1_2
CONFIG = (ROOT/'src/port/component_origin.h').read_text()
HOST = 'https://mogo.mantake.shop'
EDGE = 'http://' + re.search(r'COMPONENT_EDGE "([^"]+)"', CONFIG)[1] + ':' + re.search(r'COMPONENT_PORT (\d+)', CONFIG)[1]
KEY = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), bytes.fromhex(re.search(r'COMPONENT_KEY "([a-f0-9]+)"',CONFIG)[1]))
BASE = '/api/v2/components'

class Strict(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        raise ValueError("redirect")

def get(path, origin=HOST):
    assert path.startswith('/api/v2/') and '..' not in path
    headers={'User-Agent':'Mogo-X7pro/1.0','Accept-Encoding':'identity'}
    if origin==HOST:
        headers['X-Mogo-Device']='x7p'
    req=urllib.request.Request(origin+path,headers=headers)
    with urllib.request.build_opener(Strict,urllib.request.HTTPSHandler(context=tls)).open(req,timeout=15) as response:
        data = response.read(262145)
        assert response.status==200 and 0<len(data)<=262144
        return data

def parse(raw, kind, *args):
    subprocess.run([parser,kind,*args],input=raw,check=True)
    return json.loads(raw)

def verify_image(item, height):
    data=get(item['url'])
    assert len(data)==item['sizeBytes'] and hashlib.sha256(data).hexdigest()==item['sha256']
    with Image.open(BytesIO(data)) as im:
        assert data[24] in (4,8) and data[25:29]==bytes(4)
        assert im.size==(684,height) and im.format=='PNG'
        im.load()

def releases(root, schema, origin):
    path='/api/v2/'+root+'/'
    sig, raw=get(path+'index',origin).split(b'\n',1)
    KEY.verify(utils.encode_dss_signature(int(sig[:64],16),int(sig[64:],16)),raw,ec.ECDSA(hashes.SHA256()))
    obj=json.loads(raw)
    assert obj['schema']==schema and obj['issued']<=time.time()<obj['expires']==obj['issued']+86400
    def verified(digest):
        assert re.fullmatch('[a-f0-9]{64}',digest)
        data=get(path+'objects/'+digest,origin)
        assert hashlib.sha256(data).hexdigest()==digest
        return data
    kind={'theme-releases':'header','weather-background-releases':'weather','nav-background-releases':'nav'}[root]
    catalog=parse(verified(obj['catalog']),kind)
    items=catalog['items'] if kind=='weather' else []
    for pack,digest in obj['packs'].items():
        items.extend(parse(verified(digest),kind,pack)['items'])
    def verify_tile(item):
        data=verified(item['sha256'])
        assert len(data)==item['sizeBytes']
    with ThreadPoolExecutor(max_workers=3) as pool:
        list(pool.map(verify_tile,items))
    print(root, 'HTTPS' if origin==HOST else 'edge',len(items),'signed images OK',flush=True)

def weather(origin):
    assert parse(get(BASE,origin),'components')['components']
    wx=BASE+'/weather/'
    assert parse(get(wx+'locations?q=Beijing&page=0&pageSize=20',origin),'locations')['locations']
    try:
        assert parse(get(wx+'auto-location',origin),'location')['locationId']
        print("auto-location OK")
    except urllib.error.HTTPError as exc:
        if exc.code!=503 or json.loads(exc.read(8192)).get('code')!='CITY_SELECTION_REQUIRED':
            raise
        print("auto-location requires manual selection")
    raw=get(wx+'forecast?locationId=101010100&maxAgeHours=10',origin)
    assert len(parse(raw,'forecast',json.dumps(json.loads(raw)['location'],ensure_ascii=False))['days'])>=2
    print('weather', 'HTTPS' if origin==HOST else 'edge','OK',flush=True)

def pictures(slot,height):
    if slot=='weather':
        packs=[BASE+'/weather/backgrounds']
    else:
        api=BASE+'/theme-backgrounds'
        kind='nav' if slot else 'header'
        packs=[api+'/'+p['code'] for p in parse(get(api+slot),kind)['packs'] if p['enabled']]
    for path in packs:
        manifest=parse(get(path),'weather') if slot=='weather' else parse(get(path),kind,path.split('/')[-1])
        with ThreadPoolExecutor(max_workers=3) as pool:
            list(pool.map(lambda item:verify_image(item,height),manifest['items']))
        print(path,len(manifest['items']),'OK',flush=True)

if __name__=='__main__':
    tmp=tempfile.TemporaryDirectory()
    parser=Path(tmp.name)/'models'
    (Path(tmp.name)/'rtthread.h').touch()
    subprocess.run(['cc','-std=c11','-I'+tmp.name,'-Isrc/mogo/services','-ISiFli-SDK/external/cJSON-1.7.17',
        '-Drt_memcpy=memcpy','-Drt_memset=memset','SiFli-SDK/external/cJSON-1.7.17/cJSON.c',
        'src/mogo/services/theme_bg_model.c','src/mogo/services/weather_bg_model.c',
        'src/mogo/services/weather_model.c','tests/mogo/official_models.c','-lm','-o',parser],
        cwd=Path(__file__).resolve().parents[2],check=True)
    errors=[]
    def check(fn,*args):
        try:
            fn(*args)
        except Exception as exc:
            errors.append((fn.__name__,args[0] if fn!=weather else 'weather',type(exc).__name__,getattr(exc,'code',None)))
            print(errors[-1],flush=True)
    for origin in [HOST,EDGE]:
        check(weather,origin)
        for root,schema in [('theme-releases','mogo-theme-v1'),('nav-background-releases','mogo-nav-bg-v1'),
                            ('weather-background-releases','mogo-weather-bg-v1')]:
            check(releases,root,schema,origin)
    for args in [('',200),('?slot=nav',104),('weather',472)]:
        check(pictures,*args)
    raise SystemExit(int(bool(errors)))
