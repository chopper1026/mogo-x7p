"""Exercise the same static image decoders used in the X7P build."""
from pathlib import Path
import io
import struct
import subprocess
import zipfile
import zlib

from PIL import Image


def codecs(root, out, sanitizer):
    source = root/'modules/common/image/third_party'
    build = out/'cover_objects'
    build.mkdir()
    libraries = {'libpng': 'png pngerror pngget pngmem pngread pngrio pngrtran pngrutil pngset pngtrans',
                 'zlib': 'adler32 crc32 inflate inftrees inffast zutil',
                 'tjpgd': 'tjpgd'}
    files = [source/lib/(name+'.c') for lib, units in libraries.items() for name in units.split()]
    flags = ['cc', '-std=c11', '-g', sanitizer, '-fno-sanitize-recover=all',
             '-D_DEFAULT_SOURCE', '-DZ_PREFIX', '-DPNG_ARM_NEON_OPT=0', '-DMOGO_HOST',
             '-I'+str(root/'src/port')] + ['-I'+str(source/lib) for lib in libraries]
    subprocess.run([*flags, '-c', *files], cwd=build, check=True)
    webp = root/'src/thirdparty/webp'
    units = sorted((webp/'libwebp/src').glob('*/*.c'))
    subprocess.run([*flags, '-I'+str(webp), '-I'+str(webp/'libwebp'),
                    '-DHAVE_CONFIG_H', '-DWEBP_MAX_ALLOCABLE_MEMORY=8388608',
                    '-include', webp/'webp_alloc.h', '-c', *units], cwd=build, check=True)
    subprocess.run([*flags, '-I'+str(webp/'libwebp/src'), '-Wall', '-Wextra', '-Werror', '-c', root/'src/mogo/cover/thumbnail.c'],
                   cwd=build, check=True)
    return sorted(build.glob('*.o'))


def png(width, height, interlace, data):
    def chunk(kind, payload):
        return struct.pack('>I', len(payload))+kind+payload+struct.pack('>I', zlib.crc32(kind+payload))
    return (b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR', struct.pack('>IIBBBBB',width,height,8,0,0,0,interlace))
            +chunk(b'IDAT',zlib.compress(data))+chunk(b'IEND',b''))


def fixtures(out):
    # Adam7 with an exact expected luminance for every input sample.
    data=bytearray()
    for x,y,sx,sy in ((0,0,8,8),(4,0,8,8),(0,4,4,8),(2,0,4,4),(0,2,2,4),(1,0,2,2),(0,1,1,2)):
        for row in range(y,16,sy):
            data.append(0)
            data.extend(range(16*row+x,16*(row+1),sx))
    (out/'adam.png').write_bytes(png(16,16,1,data))
    (out/'huge.png').write_bytes(png(5000,5000,0,b''))
    image=Image.new('RGB',(801,1083),(76,76,76))
    jpg=io.BytesIO()
    image.save(jpg,format='JPEG',quality=96)
    jpeg=jpg.getvalue()
    (out/'image.jpg').write_bytes(jpeg)
    rgb=Image.new('RGBA',(16,8),(255,0,0,255))
    rgb.paste((0,0,0,0),(8,0,16,8))
    rgba=io.BytesIO()
    rgb.save(rgba,format='PNG')
    (out/'rgba.png').write_bytes(rgba.getvalue())
    rgb.save(out/'alpha.webp',lossless=True)
    rgb.save(out/'animated.webp',save_all=True,append_images=[Image.new('RGBA',rgb.size,'white')])
    # A sparse NCX, two validated volume indexes and one out-of-volume link.
    with zipfile.ZipFile(out/'sparse.epub','w',compression=zipfile.ZIP_DEFLATED) as z:
        z.writestr('mimetype','application/epub+zip',compress_type=zipfile.ZIP_STORED)
        z.writestr('META-INF/container.xml','<container><rootfiles><rootfile full-path="b.opf"/></rootfiles></container>')
        items=''.join(f'<item id="n{i}" href="{i}.xhtml"/>' for i in range(9))
        refs=''.join(f'<itemref idref="n{i}"/>' for i in range(9))
        z.writestr('b.opf',f'<package><manifest><item id="toc" href="toc.ncx"/>{items}</manifest>'
                           f'<spine toc="toc">{refs}</spine></package>')
        points=''.join(f'<navPoint><navLabel><text>V{i}</text></navLabel><content src="{i}.xhtml"/></navPoint>'
                       for i in (0,3,6))
        z.writestr('toc.ncx','<ncx><navMap>'+points+'</navMap></ncx>')
        for i in range(9):
            body='<p>Intro</p><p id="go">Start</p>'
            if i%3==0:
                body='<h1 class="sgc-toc-title">Contents</h1>'+''.join(
                    f'<div class="sgc-toc-level-1"><a href="{j}.xhtml#go">Ch{j}</a></div>'
                    for j in (i+1,6 if i==3 else i+2))
            if i==7:
                z.writestr('small.png',rgba.getvalue())
                body+='<p>云层散开，远处的小镇露出了屋顶。</p><figure><img src="small.png"/></figure>'*115
            if i==8:
                body+='<p>山间的小路绕过树林。风吹过安静的河面。</p>'*2200
            z.writestr(f'{i}.xhtml','<html><body>'+body+'</body></html>')
    # A portrait wrapped in SVG, with both the OPF and NCX over 256 KiB.
    webp=io.BytesIO()
    Image.new('RGB',(864,1152),(76,76,76)).save(webp,format='WEBP')
    (out/'opaque.webp').write_bytes(webp.getvalue())
    with zipfile.ZipFile(out/'volumes.epub','w',compression=zipfile.ZIP_DEFLATED) as z:
        z.writestr('mimetype','application/epub+zip',compress_type=zipfile.ZIP_STORED)
        z.writestr('META-INF/container.xml','<container><rootfiles><rootfile full-path="OPS/b.opf"/></rootfiles></container>')
        z.writestr('OPS/images/front.webp',webp.getvalue())
        z.writestr('OPS/text/cover.xhtml','<html><body><svg viewBox="0 0 600 800" xmlns:xlink="http://www.w3.org/1999/xlink">'
                   '<image width="600" height="800" xlink:href="../images/front.webp"/></svg></body></html>')
        items=[]
        refs=[]
        points=[]
        for i in range(2400):
            path=f'text/chapter-{i}.xhtml'
            z.writestr('OPS/'+path,f'<html><body><p>Chapter {i}</p></body></html>')
            items.append(f'<item id="chapter-{i}" href="{path}" media-type="application/xhtml+xml"/>')
            refs.append(f'<itemref idref="chapter-{i}"/>')
            points.append(f'<navPoint id="p{i}" playOrder="{i+1}"><navLabel><text>Chapter {i}</text></navLabel>'
                          f'<content src="{path}"/></navPoint>')
        opf=('<package><metadata><meta name="cover" content="art"/></metadata><manifest>'
             '<item id="art" href="images/front.webp" media-type="image/webp"/>'
             '<item id="coverpage" href="text/cover.xhtml"/><item id="toc" href="toc.ncx"/>'
             +''.join(items)+'</manifest><spine toc="toc"><itemref idref="coverpage"/>'
             +''.join(refs)+'</spine></package>')
        ncx=('<ncx><navMap><navPoint><navLabel><text>Volume</text></navLabel>'
             +''.join(points)+'</navPoint></navMap></ncx>')
        assert min(len(opf),len(ncx))>256*1024
        z.writestr('OPS/b.opf',opf)
        z.writestr('OPS/toc.ncx',ncx)
    palette=Image.new('P',(97,105),0)
    palette.putpalette([10,10,10,255,255,255])
    palette.save(out/'palette.png',bits=1,transparency=0)
    card=out/'photos'/'card'
    walls=card/'pictures'/'wallpapers'
    walls.mkdir(parents=True)
    (card/'images').mkdir()
    (card/'pictures'/'Sunset.JPEG').write_bytes(jpeg)
    (card/'pictures'/'.hidden.png').write_bytes(rgba.getvalue())
    (walls/'a.png').write_bytes(rgba.getvalue())
    (walls/'b.png').write_bytes(rgba.getvalue()[:30])
    (walls/'c.jpg').write_bytes(jpeg)
    (card/'sample.PNG').write_bytes((out/'adam.png').read_bytes())
    (card/'images'/'bad.png').write_bytes((out/'huge.png').read_bytes())
    with (card/'images'/'oversize.jpg').open('wb') as stream:
        stream.write(jpeg)
        stream.truncate(50*1024*1024+1)
    # A valid PNG larger than the embedded cover byte budget, without a large decoded bitmap.
    wide=Image.new('L',(2048,1600),126)
    wide.save(card/'images'/'wide.png',compress_level=0)
    folder=out/'art'/'card'/'books'
    folder.mkdir(parents=True)
    for name,meta,item,guide,art in [
        ('A','', 'properties="cover-image"','',jpeg),
        ('B','<meta name="cover" content="art"/>','','',rgba.getvalue()),
        ('C','','','<guide><reference type="cover" href="front.xhtml"/></guide>',jpeg),
        ('D','','properties="cover-image"','',jpeg[:90]),
        ('E','','properties="cover-image"','',b'bad')]:
        with zipfile.ZipFile(folder/(name+'.epub'),'w',compression=zipfile.ZIP_DEFLATED) as z:
            z.writestr('mimetype','application/epub+zip',compress_type=zipfile.ZIP_STORED)
            z.writestr('META-INF/container.xml','<container><rootfiles><rootfile full-path="OPS/book.opf"/></rootfiles></container>')
            z.writestr('OPS/book.opf','<package><metadata><dc:creator>张三 &amp; 李四</dc:creator>'+meta+'</metadata>'
                       '<manifest><item id="art" href="images/a%20b" '+item+'/>'
                       '<item id="text" href="front.xhtml"/></manifest>'
                       '<spine><itemref idref="text"/></spine>'+guide+'</package>')
            z.writestr('OPS/front.xhtml','<html><body><svg><image xlink:href="images/a%20b"/></svg></body></html>')
            z.writestr('OPS/images/a b',art)
    for name,version in [('F.mobi',6),('G.azw3',8),('H.mobi',6)]:
        pdb=bytearray(78)
        pdb[60:68]=b'BOOKMOBI'
        struct.pack_into('>H',pdb,76,3)
        header=bytearray(244)
        header[16:20]=b'MOBI'
        for at,val in [(20,228),(28,65001),(36,version),(108,2),(128,64)]:
            struct.pack_into('>I',header,at,val)
        struct.pack_into('>H',header,8,1)
        if name.startswith('H'): struct.pack_into('>H',header,12,1)
        header+=b'EXTH'+struct.pack('>4I',36,2,100,12)+b'Jane'+struct.pack('>3I',201,12,0)
        base=78+24
        offsets=b''.join(struct.pack('>II',pos,0) for pos in [base,base+len(header),base+len(header)+4])
        (folder/name).write_bytes(pdb+offsets+header+b'text'+jpeg)

