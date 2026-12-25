"""Deterministic local weather samples. No outbound provider or IP geolocation."""
from datetime import datetime, timedelta, timezone
from hashlib import sha256
import struct
import zlib

BASE = '/api/v2/components'
WX = BASE+'/weather/'
CITY = dict(locationId='101010100', name='北京测试', admin1='北京', admin2='', country='中国',
            timezone='Asia/Shanghai', lat=39.9, lon=116.4)
SCENES = ('sun', 'rain', 'cloud', 'snow', 'fog', 'storm', 'dust', 'sleet', 'overcast')


def png(scene):
    def chunk(tag, data):
        return struct.pack('>I', len(data))+tag+data+struct.pack('>I', zlib.crc32(tag+data))
    rows = b''.join(b'\0'+bytes([255-min(80, (y//59+scene)*5)])*684 for y in range(472))
    return (b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',684,472,8,0,0,0,0))+
            chunk(b'IDAT', zlib.compress(rows))+chunk(b'IEND', b''))


IMAGES = {WX+'backgrounds/'+name+'.png':png(i) for i,name in enumerate(SCENES)}


def weather(path, query):
    if path == BASE:
        return dict(schemaVersion=1, components=[dict(schemaVersion=1, code='weather', enabled=True, available=True)])
    if path == WX+'auto-location':
        return CITY
    if path == WX+'locations':
        page = query.get('page', ['0'])[0]
        if not page.isdecimal() or len(page)>4:
            return None
        found = query.get('q',[''])[0] in CITY['name']
        return dict(locations=[CITY] if found and int(page)==0 else [], page=int(page), total=int(found), pageSize=20)
    if path == WX+'forecast' and query.get('locationId') == [CITY['locationId']]:
        now = datetime.now(timezone.utc)
        today = (now+timedelta(hours=8)).date()
        def stamp(hours):
            return (now+timedelta(hours=hours)).strftime('%Y-%m-%dT%H:%M:%SZ')
        days = [dict(date=str(today+timedelta(days=i)), minC=i, maxC=i+10, conditionCode=code,
                     conditionText='测试晴' if not i else '测试雨', dayHumidityPct=42,
                     sunrise=None, sunset=None) for i,code in enumerate(('100','301'))]
        return dict(schemaVersion=1, source='QWeather', location=CITY, days=days, stale=False,
                    fetchedAt=stamp(0), freshUntil=stamp(4), serveUntil=stamp(10))
    if path == WX+'backgrounds':
        items = [dict(key=key, url=url, sizeBytes=len(raw), sha256=sha256(raw).hexdigest())
                 for key,(url,raw) in zip(SCENES,IMAGES.items())]
        return dict(enabled=True, revision=1, width=684, height=472, items=items)
    return IMAGES.get(path)
