"""Run the firmware transfer routes on an isolated loopback socket and temporary card."""
import gzip
import hashlib
import base64
import http.client
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import quote

root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'tools'))
from portal_assets import generate

def check(host,card):
    def request(method,url,data=None,expected=200,headers=None):
        client=http.client.HTTPConnection(host,timeout=5)
        if headers is None:
            headers={'Origin':'http://'+host} if method!='GET' else {}
        client.request(method,url,data,headers)
        res=client.getresponse()
        body=res.read()
        client.close()
        assert res.status==expected,(method,url,res.status,body[:120])
        if url=='/tts':
            script=gzip.decompress(body).split(b'<script>')[1].split(b'</script>')[0]
            digest=base64.b64encode(hashlib.sha256(script).digest()).decode()
            assert "'sha256-"+digest+"'" in res.getheader('Content-Security-Policy')
        if url.startswith('/api/tts') or url=='/tts':
            assert res.getheader('Cache-Control')=='no-store'
        if res.getheader('Content-Encoding')=='gzip':
            return gzip.decompress(body)
        if 'application/json' in res.getheader('Content-Type',''):
            return json.loads(body)
        return body
    def edit(action,path,target='',expected=200):
        request('POST','/files',json.dumps(dict(action=action,path=path,target=target)),expected)
    for path,file in [('/','index.html'),('/transfer.js','transfer.js'),('/transfer.css','transfer.css')]:
        assert request('GET',path)==(root/'assets/mogo/transfer'/file).read_bytes()
    assert request('GET','/tts')==(root/'assets/mogo/transfer/tts_setup.html').read_bytes()
    key='/api/tts-key'
    assert not request('GET',key)['configured']
    assert request('POST',key,'{}',400)['error']=='缺少密钥内容'
    assert request('POST',key,'{',400)['error']=='JSON 格式无效'
    assert request('POST',key,' '*512,400)['error']=='请求内容无效或过长'
    request('POST',key,json.dumps({'key':'bad'}),400)
    request('POST',key,'{}',403,{'Origin':'http://foreign'})
    fake='sk-'+'example-only'
    for verify in (False,True):
        result=request('POST',key,json.dumps({'key':' Bearer '+fake+'\n','verify':verify}))
        assert result==dict(ok=True,masked='sk-****only',verifying=verify)
        assert (card/'mimo.key').read_text()==fake
        assert request('GET',key)==dict(sd_ready=True,configured=True,masked='sk-****only')
        assert request('GET','/api/tts-verify')['status']==('pending' if verify else 'idle')
    for name in ['mimo.key','MiMo.KeY','MIMO.KEY.TMP','mimo.key.bak','MIMOKE~1.TMP','mimo%2Ekey']:
        request('GET','/files/download?path='+name,expected=400)
        request('PUT','/file-upload?path='+name,b'bad',400)
        edit('delete',name,expected=400) if '%' not in name else None
    assert 'mimo.key' not in [item['name'] for item in request('GET','/files')['items']]
    request('POST',key,json.dumps({'key':'sk-'+'x'*253}),400)
    assert (card/'mimo.key').read_text()==fake
    request('DELETE',key)
    assert not (card/'mimo.key').exists()
    assert request('GET','/info')['mode']=='sta'
    request('GET','/',headers={'Cookie':'epd_session=obsolete'})
    request('GET','/info',expected=403,headers={'Host':'untrusted'})
    request('GET','/api/auth/status',expected=404)
    request('GET','/api/settings',expected=404)
    for headers in [{},{'Origin':'http://untrusted'}]:
        request('PUT','/upload?name=a.txt',b'bad',403,headers)
    for folder in ('books','fonts','pictures','pictures/wallpapers','pictures/covers','pictures/backgrounds'):
        assert request('GET','/files?path='+quote(folder))['items']==[]
        assert not (card/folder).exists()
    book='中文 #+.txt'
    url='/upload?name='+quote(book)
    content=bytes(range(256))*500
    request('PUT',url,content)
    assert (card/'books'/book).read_bytes()==content
    assert not (card/'pictures').exists() and not (card/'fonts').exists()
    request('PUT',url,b'duplicate',409)
    assert request('GET','/files/download?path=books%2F'+quote(book))==content
    request('PUT',url+'&overwrite=1',b'new')
    assert (card/'books'/book).read_bytes()==b'new'
    request('PUT','/font-upload?name=demo.otf',b'font')
    for name,path in [('中文字体.ttf','MogoSC-Medium.ttf'),('Emoji.TTF','emoji/EPD-Emoji.ttf')]:
        font=(root/'font'/path).read_bytes()
        request('PUT','/font-upload?name='+quote(name),font)
        assert (card/'fonts'/name).read_bytes()==font
    request('PUT','/image-upload?name=demo.jpg&wallpaper=1',b'picture')
    request('PUT','/image-upload?name=invalid.txt',b'bad',400)
    for name in ['.mogo-x7p/logs/sys.log','.EPD/fonts/a','X7pdfu2/a','AI-services.json',
                 'qweather.json','books/../a','/books/a','a/.secret','a/b~1','a\\b']:
        request('GET','/files/download?path='+quote(name),expected=400)
        request('PUT','/file-upload?path='+quote(name),b'bad',400)
    assert '.mogo-x7p' not in [x['name'] for x in request('GET','/files')['items']]
    edit('mkdir','','demo')
    edit('mkdir','demo','demo/nested')
    request('PUT','/file-upload?path=demo/nested/data',b'hello')
    edit('copy','demo','copy')
    edit('rename','copy','demo',409)
    edit('rename','copy','books/moved',400)
    edit('rename','copy','moved')
    assert (card/'moved/nested/data').read_bytes()==b'hello'
    edit('delete','moved')
    assert not (card/'moved').exists()
    (card/'demo/.private').touch()
    edit('delete','demo',expected=403)
    edit('delete','demo/nested/data\x00extra',expected=400)
    assert (card/'demo/nested/data').exists()
    for i in range(20):
        (card/'books'/f'{i}.epub').touch()
    page=request('GET','/files?path=books&page=1')
    assert page['total']==21 and page['pages']==2 and len(page['items'])==1
    assert request('GET','/highlights')['files'][0]['name']=='note.txt'
    for path in ['content?name=note.txt','download?name=note.txt','download-all']:
        assert request('GET','/highlights/'+path)==b'note'
    for i in range(240):
        (card/'highlights'/('测试书名'*6+str(i)+'.txt')).touch()
    items=request('GET','/highlights')['files']
    assert len(items)==241 and all(i['name']==i['title']+'.txt' for i in items)
    assert request('GET','/logs')['available']
    assert request('GET','/logs/download')==b'old\nnew'
    request('POST','/signature','签'.encode()*21)
    assert request('GET','/signature')['signature']=='签'*21
    request('POST','/signature',b'x'*64,413)
    request('POST','/signature',b'line\nbreak',400)
    request('POST','/signature',b'')
    assert request('GET','/signature')['signature']==''
    print('PASS direct web workspace, uploads, files, signatures, exports and access boundaries')

with tempfile.TemporaryDirectory(prefix='x7p-web-') as tmp:
    work=Path(tmp)
    for name in ('storage.h','storage_internal.h','app_service.h','epd_activity_work.h','storage_file.h',
                 'system_reset_guard.h','boards/board_service.h','platform/epd_locale.h',
                 'rthw.h','rtthread.h','lwip/sockets.h','lwip/inet.h'):
        (work/name).parent.mkdir(exist_ok=True)
        (work/name).touch()
    (work/'dfs_posix.h').write_text('#include <dirent.h>\n#include <sys/stat.h>\n#include <unistd.h>\n')
    generate(work/'web.c',root/'assets/mogo/transfer')
    # Mach-O has no firmware linker section.
    web=work/'web.c'
    web.write_text(web.read_text().replace('section(".EPD_WEB"), ',''))
    sdk='SiFli-SDK/external/cJSON-1.7.17'
    subprocess.run(['cc','-std=gnu11','-fsanitize=undefined','-fno-sanitize-recover=all',
                    '-I'+tmp,'-Isrc/services/portal','-Isrc/mogo','-I'+sdk,
                    '-Drt_memcpy=memcpy','-Drt_memset=memset','-DPORTAL_CARD_ROOT="card"',
                    '-DSYSLOG_DIR="card/.mogo-x7p/logs"','tests/transfer/server.c',
                    'src/services/portal/portal_protocol.c',sdk+'/cJSON.c',work/'web.c',
                    '-lm','-o',work/'server'],cwd=root,check=True)
    card=work/'card'
    logs=card/'.mogo-x7p/logs'
    logs.mkdir(parents=True)
    (logs/'sys.log.1').write_bytes(b'old')
    (logs/'sys.log').write_bytes(b'new')
    (card/'highlights').mkdir()
    (card/'highlights/note.txt').write_bytes(b'note')
    with subprocess.Popen([work/'server'],cwd=work,stdout=subprocess.PIPE,text=True) as server:
        try:
            host=server.stdout.readline().strip()
            check(host,card)
        finally:
            server.terminate()
