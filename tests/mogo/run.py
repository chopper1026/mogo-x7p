#!/usr/bin/env python3
import html.entities
from covers import codecs, fixtures
from weather import run_controls
from inbox_tls import run as run_inbox_tls
import subprocess
import tempfile
import sys
import zipfile
import zlib
import struct
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]

def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)

def main():
    with tempfile.TemporaryDirectory(prefix="mogo-x7p-") as temp:
        out = Path(temp)
        names = out/'entities'
        names.write_text(''.join(f'{k} {v.encode().hex()}\n' for k,v in sorted(html.entities.html5.items())))
        flags = ['-std=c11', '-g', '-fsanitize=undefined' if sys.platform=='darwin' else '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                 '-fno-omit-frame-pointer', '-D_DEFAULT_SOURCE', '-DMOGO_HOST', '-DMINIZ_NO_STDIO',
                 '-Isrc/port', '-Isrc/mogo', '-Isrc/mogo/reader_engine', '-Isrc/mogo/book',
                 '-Isrc/thirdparty/miniz']
        run('cc', *flags, '-c', 'src/thirdparty/miniz/miniz.c', '-o', out/'miniz.o')
        run('cc', *flags,'-Wall','-Wextra','-Werror','tests/mogo/dictionary_dfs.c',
            'src/mogo/book/reader_selection.c','src/port/mogo_memory.c',out/'miniz.o','-o',out/'dictionary_dfs')
        run(out/'dictionary_dfs')
        sources = sorted((ROOT/'src/mogo/reader_engine').glob('*.c')) + sorted((ROOT/'src/mogo/book').glob('*.c'))
        common = [*flags, '-Wall','-Wextra','-Werror', *sources, 'src/port/mogo_memory.c', out/'miniz.o']
        run('cc', *common, 'tests/mogo/reader_engine_host_test.c', '-lz', '-o', out/'engine')
        run(out/'engine', names)
        run('cc', *common, 'src/mogo/display/canvas.c','src/mogo/app/reader.c','src/mogo/services/memory_manager.c',
            'src/mogo/app/ui_text.c','tests/mogo/ui_text_stub.c','src/mogo/app/nav_theme.c','tests/mogo/product.c', '-o', out/'product')
        # Only the test build sees these RT-Thread header substitutes.
        (out/'index').mkdir()
        for name,codec,bom in [('utf8','utf-8',b''),('little','utf-16-le',b'\xff\xfe'),
                               ('big','utf-16-be',b'\xfe\xff'),('gbk','gbk',b''),
                               ('gb18030','gb18030',b''),('big5','big5',b'')]:
            body='我的中文書，這是我們的故事。' if name=='big5' else '我的中文书，这是我们的故事。'
            if name in ('gb18030','little','big','utf8'):
                body+='𠀀🙂'
            text='第一卷 星光\r\n第一章 月光\r\n'+body*1600+'\r\n第二章 星光\n'+body
            (out/(name+'.txt')).write_bytes(bom+text.encode(codec))
        (out/'punctuation.txt').write_text('说明\r\n第一章 罗哥，你好\r\n　　第一章 罗哥，你好\r\n正文\n第一章到～～\n'
                                           '第二篇 春天 第七章 买不买？\n正文\n9.第8章 放人！\n第九集团军，很强。')
        data='文'.encode().ljust(65534,b'x')+'🙂'.encode()
        data=data.ljust(96*1024-8,b'z')+'界正'.encode()+b'\0'+'文'.encode()+b'\xff'
        (out/'boundary.txt').write_bytes(b'\xef\xbb\xbf'+data+'\r\n序章 开始\r\n正文。\r尾声 结束'.encode())
        (out/'long.txt').write_text(''.join(f'Chapter {i+1}\nText here.\n' for i in range(3000)))
        (out/'empty-bom.txt').write_bytes(b'\xfe\xff')
        run('cc',*common,'src/mogo/app/reader.c','src/mogo/services/memory_manager.c',
            'tests/mogo/chapters.c','-o',out/'chapters')
        nav='<nav epub:type="landmarks"><a href="../Text/a.xhtml">Skip</a></nav>' \
            '<nav epub:type="toc"><ol><li><span>第一卷</span><ol>' \
            '<li><a href="../Text/a.xhtml">序 &amp; <i>言</i></a></li>' \
            '<li><a href="../Text/a.xhtml#%E6%98%9F">第一章</a></li>' \
            '<li><a href="../Text/b.xhtml#moon">第二章</a></li>' \
            '<li><a href="../Text/b.xhtml#unknown">缺失锚点</a></li>' \
            '<li><a href="../Text/no.xhtml">缺失文件</a></li>' \
            '</ol></li></ol></nav>'
        ncx='<ncx><pageList><navPoint><navLabel>Skip</navLabel></navPoint></pageList>' \
            '<navMap><navPoint><navLabel><text>序言</text></navLabel><content src="../Text/a.xhtml"/>' \
            '<navPoint><navLabel><text>月&#x5149;</text></navLabel><content src="../Text/b.xhtml#moon"/>' \
            '</navPoint></navPoint></navMap></ncx>'
        for name in ('authored','legacy','damaged','unmarked'):
            with zipfile.ZipFile(out/(name+'.epub'),'w',compression=zipfile.ZIP_DEFLATED) as z:
                z.writestr('mimetype','application/epub+zip',compress_type=zipfile.ZIP_STORED)
                z.writestr('META-INF/container.xml','<container><rootfiles><rootfile full-path="OPS/b.opf"/></rootfiles></container>')
                z.writestr('OPS/b.opf','<package><manifest><item id="b" href="Text/b.xhtml"/>'
                           '<item id="index" properties="x nav y" href="Nav/nav.xhtml"/>'
                           '<item href="Nav/old.ncx" id="old"/><item id="a" href="Text/a.xhtml"/></manifest>'
                           '<spine toc="old"><itemref idref="a"/><itemref idref="b"/></spine></package>')
                z.writestr('OPS/Text/a.xhtml','<body><p>序言</p><h2 id="星">星光</h2><p>后文</p></body>')
                z.writestr('OPS/Text/b.xhtml','<body><p>引言</p><a name="moon"/>月光</body>')
                if name=='unmarked':
                    z.writestr('OPS/Nav/nav.xhtml','<nav><a href="../Text/a.xhtml">单一目录</a></nav>')
                else:
                    z.writestr('OPS/Nav/nav.xhtml','<html>'+nav+('</html>' if name=='authored' else ''))
                if name in ('authored','legacy'):
                    z.writestr('OPS/Nav/old.ncx',ncx)
        subprocess.run([out/'chapters'],cwd=out,check=True)
        (out/'rtthread.h').write_text('')
        (out/'epd_app_profile.h').write_text('#define EPD_FW_VERSION "fixture"\n')
        for suite,extras in [('system_log_cases',[]),('log_protocol_cases',['src/mogo/services/log_protocol.c']),
                             ('device_log_cases',['src/mogo/services/system_log_core.c','src/port/mogo_memory.c'])]:
            run('cc', *flags, '-Wall','-Wextra','-Werror','-I'+str(out), '-Isrc/mogo/services',
                '-Isrc/services','-Isrc',f'tests/mogo/{suite}.c',*extras,'-o',out/suite)
            subprocess.run([out/suite],cwd=out,check=True)
        (out/'mbedtls').mkdir()
        for name in ('rtconfig.h','board.h','log.h','rtdevice.h','drv_lcd.h','rtm.h','rthw.h','drv_touch.h','epd_memory.h','wlan_service.h','mbedtls/sha256.h'):
            (out/name).write_text('')
        (out/'bf0_hal.h').write_text('')
        run('cc',*flags,'-Wall','-Wextra','-Werror','-I'+str(out),'-Isrc','-Isrc/ui/native',
            '-Isrc/boards/epd_e0470a03_57x','tests/mogo/panel_cases.c',
            'src/mogo/display/canvas.c','src/port/mogo_memory.c','-o',out/'panel_cases')
        run(out/'panel_cases')
        run('cc',*flags,'-Wall','-Wextra','-Werror','tests/mogo/gray_columns.c',
            'src/mogo/display/canvas.c','-o',out/'gray_columns')
        run(out/'gray_columns')
        run('cc',*flags,'-Wall','-Wextra','-Werror','tests/mogo/reader_resample.c','-o',out/'reader_resample')
        run(out/'reader_resample')
        panel=Path('src/boards/epd_e0470a03_57x/gyd7n6')
        run('cc',*flags,'-DLCD_USING_EPD_E0470A03_V10_57',
            '-Itests/epd_waveform/stubs','-I'+str(panel),'-I'+str(panel.parent),
            '-ISiFli-SDK/customer/peripherals/display/epd_e0470a03/waveform',
            'tests/mogo/ripple_cases.c','src/mogo/display/home_ripple.c',
            panel/'reference_waveform.c',panel/'epd_policy.c','-o',out/'ripple_cases')
        run(out/'ripple_cases')
        (out/'epd_json.h').write_text('')
        run('cc', *flags, '-Wall','-Wextra','-Werror','-I'+str(out),'-Isrc/mogo/services',
            '-Isrc/services','-Isrc','-ISiFli-SDK/external/cJSON-1.7.17','-Drt_memcpy=memcpy','-Drt_memset=memset',
            'SiFli-SDK/external/cJSON-1.7.17/cJSON.c','tests/mogo/log_send_cases.c',
            'src/mogo/services/log_protocol.c','src/mogo/services/system_log_core.c','src/port/mogo_memory.c',
            '-o',out/'log_send_cases')
        subprocess.run([out/'log_send_cases'],cwd=out,check=True)

        # Public upload uses the same storage, sender, cJSON and SHA-256 as the board.
        tls_src=ROOT/'SiFli-SDK/external/mbedtls_228/mbedtls'
        (out/'log_config.h').write_text('#define MBEDTLS_SHA256_C\n')
        (out/'mbedtls/entropy.h').write_text("""
typedef int mbedtls_entropy_context;
static void mbedtls_entropy_init(int *ctx) { *ctx=42; }
static int mbedtls_entropy_func(void *ctx,unsigned char *out,size_t n) {
    memset(out,*(int *)ctx,n);return 0;
}
static void mbedtls_entropy_free(int *ctx) { (void)ctx; }
""")
        (out/'mbedtls/sha256.h').write_text('#include_next <mbedtls/sha256.h>\n')
        run('cc',*flags,'-DX7P_PUBLIC_OTA','-DMBEDTLS_CONFIG_FILE="log_config.h"',
            '-I'+str(out),'-I'+str(tls_src/'include'),'-Isrc/mogo/services','-Isrc/services',
            '-Isrc','-Imodules/common/http','-ISiFli-SDK/external/cJSON-1.7.17','-Drt_memcpy=memcpy',
            '-Drt_memset=memset','-Drt_malloc=malloc','-Drt_free=free','-Drt_realloc=realloc',
            'SiFli-SDK/external/cJSON-1.7.17/cJSON.c','tests/mogo/log_send_cases.c',
            'src/mogo/services/log_protocol.c','src/mogo/services/system_log_core.c','src/port/mogo_memory.c',
            tls_src/'library/sha256.c',tls_src/'library/platform_util.c','-o',out/'public_log')
        subprocess.run([out/'public_log'],cwd=out,check=True)
        (out/'mbedtls/entropy.h').unlink()
        (out/'mbedtls/sha256.h').write_text('')

        (out/'dfs_posix.h').write_text('#include <dirent.h>\n')
        lib = ROOT/'SiFli-SDK/external/mbedtls_228/mbedtls'
        tls = ['-Itests/mogo','-I'+str(lib/'include'),'-DMBEDTLS_CONFIG_FILE="theme_tls.h"']
        run('cc',*flags,*tls,'-DMBEDTLS_SHA256_C','-Drt_memcpy=memcpy','-Drt_memset=memset','-I'+str(out),'-Isrc/mogo/services',
            '-Isrc/services','-Isrc','-Isrc/platform','-Imodules/common/http',
            '-ISiFli-SDK/external/cJSON-1.7.17','-Wall','-Wextra','-Werror',
            'SiFli-SDK/external/cJSON-1.7.17/cJSON.c','tests/mogo/inbox_cases.c',
            'src/mogo/services/inbox.c','src/mogo/reader_engine/re_utf8_scalar.c','src/port/mogo_memory.c',
            lib/'library/sha256.c',lib/'library/platform_util.c','-o',out/'inbox_cases')
        subprocess.run([out/'inbox_cases'],cwd=out,check=True)
        run_inbox_tls(out/'inbox_cases',out)
        (out/'epd_json.h').unlink()
        paired = "aes bignum cipher cipher_wrap constant_time ctr_drbg ecdh ecp ecp_curves entropy entropy_poll md platform_util sha256 ssl_ciphersuites ssl_cli ssl_msg ssl_srv ssl_tls"
        tls = ['-Itests/mogo','-I'+str(lib/'include'),'-DMBEDTLS_CONFIG_FILE="reading_tls_test.h"']
        crypto = []
        (out/'lwip').mkdir()
        for name in ('network.h','lwip/sockets.h','lwip/inet.h'):
            (out/name).write_text('')
        for name in (paired+" ecdsa asn1parse asn1write").split():
            obj = out/(name+'.o')
            run('cc','-std=c11','-D_DEFAULT_SOURCE',flags[2],*tls,'-c',lib/'library'/(name+'.c'),'-o',obj)
            crypto.append(obj)
        run('cc',*flags,*tls,'-c','src/port/theme_signature.c','-o',out/'theme_signature.o')
        pair_flags=[*flags,*tls,'-I'+str(out),'-Isrc/services','-Isrc','-Wall','-Wextra','-Werror']
        run('cc',*pair_flags,'-c','src/port/reading_tls.c','-o',out/'paired.o')
        crypto.append(out/'paired.o')
        run('cc',*pair_flags,'tests/mogo/reading_tls_test.c',*crypto,'-o',out/'pair')
        subprocess.run([out/'pair'],cwd=out,check=True,timeout=30)
        for source in (Path('src/mogo/services/reading_exchange.c'),Path('tests/mogo/reading_worker.c')):
            obj=out/(source.stem+'.o')
            run('cc',*pair_flags,'-c',source,'-o',obj)
            crypto.append(obj)
        cover_objects=codecs(ROOT,out,flags[2])
        fixtures(out)
        (out/'card/books').mkdir(parents=True)
        (out/'card/books/story.txt').write_bytes(b'bounded page reader. '*1200)
        run('cc', *common, '-I'+str(out), '-Isrc/ui/native', '-Isrc/ui', '-Isrc/services',
            '-Isrc/boards/epd_e0470a03_57x', 'src/mogo/display/canvas.c',
            'src/mogo/app/reader.c', 'src/mogo/app/reader_input.c','src/mogo/app/reader_chrome.c','src/mogo/services/reader_pages.c','src/mogo/services/reader_bg.c','src/mogo/app/reader_controls.c','src/mogo/app/reader_engine_view.c','src/mogo/app/reader_dictionary_view.c','src/mogo/app/reader_pattern.c', 'src/mogo/services/memory_manager.c',
            'src/mogo/services/shelf_art_load.c','src/mogo/app/book_cover_auto.c',
            'src/mogo/app/shelf_art.c', *cover_objects,
            'src/ui/native/quick.c','src/ui/native/light_drag.c','src/mogo/services/screenshot.c',
            '-Isrc/boards','tests/mogo/frontlight_cases.c','tests/mogo/aw99703.c',
            'src/ui/native/lock_view.c','src/ui/native/wallpaper.c','src/mogo/services/book_wallpaper.c','src/mogo/services/gallery.c','src/mogo/services/wall_art.c','src/mogo/app/gallery_input.c','src/mogo/services/dashboard_books.c','src/mogo/services/dashboard_excerpt.c','src/mogo/services/calendar.c','src/mogo/app/lock_calendar.c','src/mogo/app/lock_clock.c','src/mogo/app/gallery_draw.c','src/mogo/app/wallpaper_render.c','tests/mogo/epic_scale.c','src/mogo/app/book_ticket_styles.c','src/mogo/app/book_lock_collage.c','src/mogo/app/wallpaper_picker.c',
            'src/mogo/services/reading_journal_model.c','src/mogo/app/journal_draw.c','src/mogo/app/power_usage.c','src/mogo/app/log_view.c','src/mogo/app/upgrade_view.c','tests/mogo/energy.c','src/mogo/app/dashboard.c','src/mogo/app/home_header.c',
            '-ISiFli-SDK/external/cJSON-1.7.17','-Drt_memcpy=memcpy','-Drt_memset=memset','SiFli-SDK/external/cJSON-1.7.17/cJSON.c',
            'src/mogo/services/weather_model.c','src/mogo/app/weather_draw.c',
            'src/mogo/app/typography.c','src/mogo/app/typography_input.c','src/mogo/services/reader_presets.c',
            *crypto,out/'theme_signature.o','src/mogo/services/theme_bg_release.c',
            'src/mogo/app/file_hub.c','src/mogo/app/file_manager.c','src/mogo/services/file_tree.c','src/mogo/app/reading_sync_screen.c','src/mogo/app/theme_screen.c','src/mogo/app/theme_view.c','src/mogo/services/theme_service.c','src/mogo/services/theme_bg_model.c','src/mogo/display/theme_draw.c',
            'src/mogo/app/weather_screen.c','src/mogo/services/weather_service.c','src/mogo/services/weather_bg_model.c',
            'tests/mogo/weather_port.c','-Imodules/common/http','-lcurl', *([] if sys.platform=='darwin' else ['-lcrypto']),'src/mogo/app/ui_text.c','tests/mogo/ui_text_stub.c','src/mogo/app/nav_theme.c','src/mogo/app/dashboard_edit.c','src/mogo/app/home_components.c',
            'src/mogo/services/shelf_store.c','src/mogo/app/shelf.c','src/mogo/app/shelf_categories.c',
            'src/mogo/services/journal_store.c','src/mogo/app/journal_screen.c','src/mogo/services/reading_state.c','src/mogo/services/highlights.c',
            'src/mogo/app/reader_annotations.c','src/mogo/app/ui_text_edit.c','src/mogo/app/ui_keyboard.c',
            'src/mogo/app/ui_ime.c','-Isrc','src/ui/native/font_picker.c','tests/mogo/reader_input_driver.c','tests/mogo/reader_controls.c',
            'src/mogo/app/reader_tts_ui.c','src/thirdparty/qrcodegen/qrcodegen.c',
            'src/mogo/services/tts.c','src/mogo/services/tts_text.c','src/mogo/services/tts_provider.c',
            'src/mogo/services/tts_audio.c','src/mogo/services/tts_speed.c',
            '-Imodules/common/http','tests/tts/host.c','-pthread','-o', out/'controls')
        # Valid 4x4 8-bit grayscale PNG reused across EPUB and MOBI rich-layout fixtures.
        png_raw = b''.join(b'\x00' + bytes([0x40,0x80,0xc0,0xff]) for _ in range(4))
        def png_chunk(tag, body):
            return struct.pack('>I', len(body)) + tag + body + struct.pack('>I', zlib.crc32(tag + body) & 0xffffffff)
        png_bytes = b'\x89PNG\r\n\x1a\n' + png_chunk(b'IHDR', struct.pack('>IIBBBBB', 4, 4, 8, 0, 0, 0, 0)) + png_chunk(b'IDAT', zlib.compress(png_raw)) + png_chunk(b'IEND', b'')
        # Distinct gray at both ends of the left margin, white-clamped right edge.
        bg_raw = b''.join(b'\x00' + bytes([120 + y*3]*4 + [248]*5) for y in range(16))
        (out/'bg_paper.png').write_bytes(b'\x89PNG\r\n\x1a\n' + png_chunk(b'IHDR', struct.pack('>IIBBBBB', 9, 16, 8, 0, 0, 0, 0)) + png_chunk(b'IDAT', zlib.compress(bg_raw)) + png_chunk(b'IEND', b''))

        # Minimal valid WOFF1 (1 'head' table, 54 bytes padded to 56) + IDPF font obfuscation.
        import hashlib
        head_tbl = bytearray(56)
        struct.pack_into('>II', head_tbl, 0, 0x00010000, 0x00010000)
        head_csum = sum(struct.unpack('>14I', head_tbl)) & 0xffffffff
        comp_head = zlib.compress(bytes(head_tbl[:54]))
        comp_pad = comp_head + b'\x00' * ((-len(comp_head)) & 3)
        woff_len = 44 + 20 + len(comp_pad)
        sfnt_len = 12 + 16 + 56
        woff_raw = bytearray(
            struct.pack('>4sIIHHIHHIIIII', b'wOFF', 0x00010000, woff_len, 1, 0, sfnt_len, 1, 0, 0, 0, 0, 0, 0) +
            struct.pack('>4sIIII', b'head', 64, len(comp_head), 54, head_csum) +
            comp_pad
        )
        book_uid = 'urn:uuid:12345678-1234-1234-1234-123456789abc'
        idpf_key = hashlib.sha1(book_uid.encode('utf-8')).digest()
        for idx in range(min(1040, len(woff_raw))):
            woff_raw[idx] ^= idpf_key[idx % 20]

        with zipfile.ZipFile(out/'rich.epub','w',compression=zipfile.ZIP_DEFLATED) as z:
            z.writestr('mimetype','application/epub+zip',compress_type=zipfile.ZIP_STORED)
            z.writestr('META-INF/container.xml','<container><rootfiles><rootfile full-path="OEBPS/content.opf"/></rootfiles></container>')
            z.writestr('META-INF/encryption.xml','''<encryption xmlns="urn:oasis:names:tc:opendocument:xmlns:container" xmlns:enc="http://www.w3.org/2001/04/xmlenc#">
<enc:EncryptedData><enc:EncryptionMethod Algorithm="http://www.idpf.org/2008/embedding"/><enc:CipherData><enc:CipherReference URI="OEBPS/fonts/book.woff"/></enc:CipherData></enc:EncryptedData>
</encryption>''')
            z.writestr('OEBPS/content.opf',f'''<package xmlns="http://www.idpf.org/2007/opf"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier>{book_uid}</dc:identifier></metadata><manifest>
<item id="s" href="style.css" media-type="text/css"/>
<item id="f" href="fonts/book.woff" media-type="application/font-woff"/>
<item id="p" href="dot.png" media-type="image/png"/>
<item id="c1" href="c1.xhtml" media-type="application/xhtml+xml"/>
<item id="c2" href="c2.xhtml" media-type="application/xhtml+xml"/>
<item id="c3" href="c3.xhtml" media-type="application/xhtml+xml"/>
</manifest><spine><itemref idref="c1"/><itemref idref="c2"/><itemref idref="c3"/></spine></package>''')
            z.writestr('OEBPS/style.css','@font-face { font-family: "BookSerif"; src: url("fonts/book.woff"); } body{font-family:"BookSerif",serif;color:#222;} h1{font-weight:bold;} .note{font-size:0.9em;}')
            z.writestr('OEBPS/fonts/book.woff', bytes(woff_raw))
            # Force multiple idle PNG steps without changing the CSS image box.
            rgba = b''.join(b'\0' + bytes((y, 147, 53, 2*y))*64 for y in range(80))
            z.writestr('OEBPS/dot.png', png_bytes[:8] +
                       png_chunk(b'IHDR', struct.pack('>IIBBBBB', 64, 80, 8, 6, 0, 0, 0)) +
                       png_chunk(b'IDAT', zlib.compress(rgba, 0)) + png_chunk(b'IEND', b''))
            z.writestr('OEBPS/c1.xhtml','''<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops">
<head><link rel="stylesheet" href="style.css"/></head>
<body>
<h1>第一章 富排版</h1>
<p>这里有一条脚注<a epub:type="noteref" href="#fn1">1</a>，还有一张行内图<img src="dot.png" width="24" height="24"/>。</p>
<p>点击跨章链接：<a href="c2.xhtml#sec2">跳转第二章</a>，测试文内返回原处。</p>
<aside id="fn1" epub:type="footnote"><p>这是脚注正文第一段，用来验证半屏脚注弹窗显示。</p></aside>
</body></html>''')
            z.writestr('OEBPS/c2.xhtml','''<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><body><h2 id="sec2">第二章</h2><p>跨章跳转目标正文。<img src="./dot.png" width="24" height="24"/></p>'''
                       + '<p>中间章节需要多页，验证落在章首时能向前章回翻。</p>' * 80 + '</body></html>')

            z.writestr('OEBPS/c3.xhtml','<html><body><p>第三章</p></body></html>')
        # A large but deterministic image close to the observed 1,035,440 B resource.
        rows=b''.join(b'\0'+bytes((y%256,147,53))*684 for y in range(504))
        photo=(png_bytes[:8]+png_chunk(b'IHDR',struct.pack('>IIBBBBB',684,504,8,2,0,0,0))+
               png_chunk(b'IDAT',zlib.compress(rows,0))+png_chunk(b'IEND',b''))
        assert 1030000<len(photo)<1040000
        with zipfile.ZipFile(out/'rich.epub') as book, zipfile.ZipFile(out/'adjacent.epub','w') as target:
            for name in book.namelist():
                target.writestr(name,photo if name.endswith('dot.png') else book.read(name))
        # Reproduce the resource length from TURN 98 while keeping the same geometry.
        compressed=zlib.compress(rows,6)
        scan_png=(photo[:33]+png_chunk(b'IDAT',compressed))
        scan_png+=png_chunk(b'npAd',bytes(404992-len(scan_png)-24))+png_chunk(b'IEND',b'')
        assert len(scan_png)==404992
        for filename,body in [('boundary.epub',scan_png),('broken-boundary.epub',scan_png[:41]+bytes(20000))]:
            with zipfile.ZipFile(out/'rich.epub') as book, zipfile.ZipFile(out/filename,'w') as target:
                for name in book.namelist():
                    target.writestr(name,body if name.endswith('dot.png') else book.read(name))
        # Interrupt and resume both stored and deflated members. A modified
        # final byte must be rejected even after the directory has been freed.
        data = bytes(range(256))*257
        with zipfile.ZipFile(out/'cursor.zip','w') as z:
            z.writestr('deflated', data, zipfile.ZIP_DEFLATED)
            z.writestr('stored', data, zipfile.ZIP_STORED)
        damaged = bytearray((out/'cursor.zip').read_bytes())
        damaged[damaged.index(data)+len(data)-1] ^= 1
        (out/'bad-cursor.zip').write_bytes(damaged)

        # Multi-chapter MOBI6 with embedded PNG image at PDB record 2 (first_image=2).
        mobi_html = '<h1>第一章 启程</h1><p>图文混排测试：<img recindex="00001"/>。</p><mbp:pagebreak/><h2>第二章 远航</h2><p>第二章正文内容。</p>'.encode('utf-8')
        rec0_off = 78 + 3 * 8
        rec1_off = rec0_off + 244
        rec2_off = rec1_off + len(mobi_html)
        mobi_hdr = bytearray(rec1_off)
        mobi_hdr[60:68] = b'BOOKMOBI'
        struct.pack_into('>H', mobi_hdr, 76, 3)
        struct.pack_into('>I4xI4xI4x', mobi_hdr, 78, rec0_off, rec1_off, rec2_off)
        struct.pack_into('>H2xIHHH', mobi_hdr, rec0_off, 1, len(mobi_html), 1, 4096, 0)
        struct.pack_into('>4sIII', mobi_hdr, rec0_off + 16, b'MOBI', 228, 2, 65001)
        struct.pack_into('>I', mobi_hdr, rec0_off + 36, 6)
        struct.pack_into('>I', mobi_hdr, rec0_off + 108, 2)  # first_image = record 2
        (out/'rich.mobi').write_bytes(bytes(mobi_hdr) + mobi_html + png_bytes)

        # Multi-chapter KF8 (AZW3) with FDST external CSS flow (flow 1) + embedded PNG (record 3).
        kf8_html = (
            '<html><head><link rel="stylesheet" type="text/css" href="kindle:flow:0001?mime=text/css"/></head>'
            '<body><h1>第一章 样式</h1><p class="lead">KF8 外部样式与插图：<img src="kindle:embed:0001?mime=image/png"/>。</p>'
            '<mbp:pagebreak/><h2>第二章 延续</h2><p class="lead">第二章继续命中外部样式。</p></body></html>'
        ).encode('utf-8')
        kf8_css = b"body { margin: 0; } .lead { font-weight: bold; text-indent: 2em; background-image: url('kindle:embed:0001?mime=image/png'); }"
        kf8_stream = kf8_html + kf8_css
        fdst_rec = struct.pack('>4sII4I', b'FDST', 12, 2, 0, len(kf8_html), len(kf8_html), len(kf8_stream))
        k_rec0 = 78 + 4 * 8
        k_rec1 = k_rec0 + 244
        k_rec2 = k_rec1 + len(kf8_stream)
        k_rec3 = k_rec2 + len(fdst_rec)
        kf8_hdr = bytearray(k_rec1)
        kf8_hdr[60:68] = b'BOOKMOBI'
        struct.pack_into('>H', kf8_hdr, 76, 4)
        struct.pack_into('>I4xI4xI4xI4x', kf8_hdr, 78, k_rec0, k_rec1, k_rec2, k_rec3)
        # KindleGen sets header text_length to Flow 0 only; FDST extends total stream to len(kf8_stream).
        struct.pack_into('>H2xIHHH', kf8_hdr, k_rec0, 1, len(kf8_html), 1, 4096, 0)
        struct.pack_into('>4sIII', kf8_hdr, k_rec0 + 16, b'MOBI', 228, 2, 65001)
        struct.pack_into('>I', kf8_hdr, k_rec0 + 36, 8)      # KF8 version 8
        struct.pack_into('>I', kf8_hdr, k_rec0 + 108, 3)     # first_image = record 3
        struct.pack_into('>II', kf8_hdr, k_rec0 + 192, 2, 2) # fdst_rel = 2, fdst_cnt = 2
        (out/'rich.azw3').write_bytes(bytes(kf8_hdr) + kf8_stream + fdst_rec + png_bytes)

        # Chinese MGDICT v1 fixture for multi-character per-char ("逐字") lookup test.
        zh_entries = sorted([
            ('山'.encode('utf-8'), 'shān'.encode('utf-8'), '地面高耸的部分。'.encode('utf-8')),
            ('山水'.encode('utf-8'), 'shān shuǐ'.encode('utf-8'), '山和水，泛指风景。'.encode('utf-8')),
            ('水'.encode('utf-8'), 'shuǐ'.encode('utf-8'), '无色无味透明液体。'.encode('utf-8')),
        ], key=lambda item: item[0])
        zh_meta = b'zh-test'
        idx_off = 64
        key_off = idx_off + len(zh_entries) * 20
        keys_blob = b''.join(k for k, _, _ in zh_entries)
        data_off = key_off + len(keys_blob)
        rows_blob = bytearray()
        chunks_blob = bytearray()
        kcur = key_off
        dcur = data_off
        for k, rd, df in zh_entries:
            raw = struct.pack('<4H', len(rd), len(df), 0, 0) + rd + df
            ch = zlib.compress(raw)
            rows_blob += struct.pack('<IIHHIHH', kcur, dcur, len(ch), len(raw), zlib.crc32(raw) & 0xffffffff, len(k), 0)
            chunks_blob += ch
            kcur += len(k)
            dcur += len(ch)
        meta_off = dcur
        head = struct.pack('<8s9I16x', b'MGDICT\r\n', 1, meta_off + len(zh_meta), len(zh_entries),
                           idx_off, key_off, data_off, meta_off, len(zh_meta), zlib.crc32(zh_meta) & 0xffffffff)
        (out/'chinese.mgdict').write_bytes(head + struct.pack('<I', zlib.crc32(head) & 0xffffffff) + bytes(rows_blob) + keys_blob + bytes(chunks_blob) + zh_meta)
        with zipfile.ZipFile(out/'chapters.epub','w',compression=zipfile.ZIP_DEFLATED) as z:
            z.writestr('mimetype','application/epub+zip',compress_type=zipfile.ZIP_STORED)
            z.writestr('META-INF/container.xml','<container><rootfiles><rootfile full-path="book.opf"/></rootfiles></container>')
            items=''.join(f'<item id="c{i}" href="{i}.xhtml"/>' for i in range(12))
            refs=''.join(f'<itemref idref="c{i}"/>' for i in range(12))
            z.writestr('book.opf',f'<package><manifest>{items}</manifest><spine>{refs}</spine></package>')
            for i in range(11):  # Last spine entry intentionally points to a missing chapter.
                z.writestr(f'{i}.xhtml',f'<p>Chapter {i+1}</p>')
        (out/'book.txt').write_bytes(b'\xff\xfe' + '你好'.encode('utf-16-le'))
        with zipfile.ZipFile(out/'book.epub','w',compression=zipfile.ZIP_DEFLATED) as z:
            z.writestr('mimetype','application/epub+zip',compress_type=zipfile.ZIP_STORED)
            z.writestr('META-INF/container.xml','<container><rootfiles><rootfile full-path="OEBPS/b.opf"/></rootfiles></container>')
            z.writestr('OEBPS/b.opf','<package><manifest><item id="b" href="2.xhtml"/><item href="1.xhtml" id="a"/></manifest><spine><itemref idref="a"/><itemref idref="b"/></spine></package>')
            z.writestr('OEBPS/2.xhtml','<p>Second</p>')
            z.writestr('OEBPS/1.xhtml','<head>hidden</head><body><p>第一章 &amp; Hello</p><script>hidden</script></body>')
        (out/'bad.epub').write_bytes((out/'book.epub').read_bytes()[:30])
        for file, version, codec, encrypted in [('book.mobi',6,1,0), ('book.azw3',8,2,0), ('protected.mobi',6,1,1)]:
            body = b'<p>Second</p>'
            header = bytearray(340)
            header[60:68] = b'BOOKMOBI'
            struct.pack_into('>HI4xI', header, 76, 2, 96, 340)
            struct.pack_into('>H2xIHHH', header, 96, codec, len(body), 1, 4096, encrypted)
            struct.pack_into('>4sIII4xI', header, 112, b'MOBI', 228, 2, 65001, version)
            (out/file).write_bytes(header + body)
        # Identical opaque pixels in the gray, RGB and RGBA decoder paths.
        for channels,kind in ((1,0),(3,2),(4,6)):
            rows = b''.join(b'\0'+b''.join(bytes([(13*x+71*y)%256])*min(3,channels) +
                            (b'\xff' if channels==4 else b'') for x in range(53)) for y in range(67))
            (out/f'opaque{channels}.png').write_bytes(png_bytes[:8] +
                png_chunk(b'IHDR',struct.pack('>IIBBBBB',53,67,8,kind,0,0,0)) +
                png_chunk(b'IDAT',zlib.compress(rows)) + png_chunk(b'IEND',b''))
        run_controls(out)
        key, meta = b'second', b'fixture'
        raw = struct.pack('<4H',0,3,0,0) + '秒'.encode()
        chunk = zlib.compress(raw)
        data = 84 + len(key)
        tail = data + len(chunk)
        head = struct.pack('<8s9I16x', b'MGDICT\r\n', 1,tail+len(meta),1,64,84,data,
                           tail,len(meta),zlib.crc32(meta))
        row = struct.pack('<IIHHIHH',84,data,len(chunk),len(raw),zlib.crc32(raw),len(key),0)
        (out/'dictionary').write_bytes(head + struct.pack('<I',zlib.crc32(head)) + row + key + chunk + meta)
        run(out/'product', *(out/name for name in ['book.txt','book.epub','bad.epub','book.mobi',
                                                     'book.azw3','protected.mobi','dictionary']))

if __name__ == '__main__':
    main()
