"""Original grayscale landscapes for the private X7P test channel."""
from functools import lru_cache
from hashlib import sha256
from io import BytesIO
from math import sin, cos
from random import Random
import json

BASE = '/api/v2/components/theme-backgrounds'
TERMS = ('lichun yushui jingzhe chunfen qingming guyu lixia xiaoman mangzhong xiazhi xiaoshu dashu '
         'liqiu chushu bailu qiufen hanlu shuangjiang lidong xiaoxue daxue dongzhi xiaohan dahan').split()
NAMES = '立春 雨水 惊蛰 春分 清明 谷雨 立夏 小满 芒种 夏至 小暑 大暑 立秋 处暑 白露 秋分 寒露 霜降 立冬 小雪 大雪 冬至 小寒 大寒'.split()


def landscape(seed, height):
    from PIL import Image, ImageDraw
    rng = Random(seed)
    art = Image.new('L', (1368, 400), 255)
    pen = ImageDraw.Draw(art)
    winter = seed % 24 >= 18
    cx, cy = rng.randrange(565, 950), rng.randrange(100, 169)
    pen.ellipse((cx-60,cy-60,cx+60,cy+60), fill=208 if winter else 175)
    if winter:
        pen.ellipse((cx-25,cy-72,cx+70,cy+24), fill=255)
    for level in range(4):
        phase = rng.uniform(0, 6.28)
        coast = []
        for x in range(1368):
            t = x/108 + phase
            y = 173+43*level+49*sin(t)+18*cos(2.4*t)+6*cos(9*t)+rng.randrange(-2,3)
            coast.append((x, int(y)))
        shade = (238, 219, 198, 170)[level]
        pen.polygon([*coast,(1367,400),(0,400)],fill=shade)
        if level > 1:
            for x,y in rng.sample(coast, 44):
                if 160 < x < 1150:
                    continue
                h = rng.randrange(10,55)
                for j in range(3):
                    r, top = h*(j+2)//12, y-h+h*j//4
                    pen.polygon([(x,top),(x-r,top+h//2),(x+r,top+h//2)], fill=shade-25)
    if winter:
        for _ in range(320):
            x,y = rng.randrange(1368),rng.randrange(400)
            pen.ellipse((x,y,x+4,y+4),fill=255)
    else:
        for i in range(5):
            x, y = cx-190+i*38, cy-33+int(27*sin(i))
            r = 17-i*2
            pen.line([(x-r,y-6),(x-5,y-4),(x,y+2),(x+4,y-6),(x+r,y-10)],fill=98,width=3)
    out = BytesIO()
    art.resize((684,height), Image.Resampling.LANCZOS).save(out, format='PNG')
    return out.getvalue()


def encode(obj):
    return json.dumps(obj, separators=(',', ':'), ensure_ascii=False).encode()


@lru_cache(maxsize=1)
def assets():
    paths, catalog = {}, []
    for code,name,description,keys,names,height,seed in [
        ('solar_terms','二十四节气','山间岁时 · 随节气轮换',TERMS,NAMES,200,0),
        ('mountains','远山四景','四时山色 · 每日轮换',list('abcd'),['春山','夏岚','秋日','冬月'],200,24),
        ('mogo_nav_bar','山嶂','菜单栏 · 每日轮换',list('abcd'),['云海','松风','层峦','初雪'],104,48),
    ]:
        items = []
        for i,(key,title) in enumerate(zip(keys,names)):
            path = f'{BASE}/{code}/{key}.png'
            data = landscape(seed+(i if seed==0 else i*6),height)
            paths[path] = data
            items.append(dict(key=key, name=title, order=i+1, url=path, sizeBytes=len(data),
                              sha256=sha256(data).hexdigest()))
        pack = dict(code=code, name=name, description=description, width=684, height=height,
                    enabled=True, rotationMode='solar_term' if seed==0 else 'daily',
                    revision=1, totalCount=len(items), uploadedCount=len(items))
        catalog.append(pack)
        paths[BASE+'/'+code] = encode(dict(pack,items=items))
    # Same canonical response for either slot. Clients filter by geometry.
    paths[BASE] = encode(dict(packs=catalog))
    return paths

ROOTS = ('/api/v2/theme-releases/', '/api/v2/nav-background-releases/')


def release(path, key, timestamp):
    """Public, content-addressed fallback with separate signed slot indexes."""
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import ec, utils
    for nav,root in enumerate(ROOTS):
        if not path.startswith(root):
            continue
        objects = {}
        packs = {}
        for name,content in assets().items():
            code = name[len(BASE)+1:].split('/')[0]
            if code and (code == 'mogo_nav_bar') != nav:
                continue
            digest = sha256(content).hexdigest()
            objects[root+'objects/'+digest] = content
            if code and not name.endswith('.png'):
                packs[code] = digest
        if path != root+'index':
            return objects.get(path)
        issued = timestamp//3600*3600
        index = encode(dict(schema='mogo-nav-bg-v1' if nav else 'mogo-theme-v1',
                            issued=issued, expires=issued+86400, version=issued,
                            catalog=sha256(assets()[BASE]).hexdigest(), packs=packs))
        r,s = utils.decode_dss_signature(key.sign(index,ec.ECDSA(hashes.SHA256())))
        return f'{r:064x}{s:064x}\n'.encode()+index
    return None
