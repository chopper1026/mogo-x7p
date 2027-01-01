"""Exercise the shipped font engine and row-packing code without the SDK runtime."""
from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile
import zlib

root = Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'tools'))
from font_pack import pack_font
sys.path.insert(0,str(root/"tests/mogo"))
from nav_reference import nav_frames

with tempfile.TemporaryDirectory(prefix='x7p-native-') as out:
    view='src/mogo/app/theme_view.c'
    if os.getenv('MOGO_E4P_THEME_REFERENCE'):
        from theme_reference import reference_view
        view=reference_view(os.environ['MOGO_E4P_THEME_REFERENCE'],out,root)
    data = (root/'font/MogoSC-Medium.ttf').read_bytes()
    emoji = (root/'font/emoji/EPD-Emoji.ttf').read_bytes()
    compressed = pack_font(data+emoji, 32768)
    h = struct.pack('<7I96s128s',0x31524653,1,len(compressed),len(data),len(emoji),
                    zlib.crc32(data),zlib.crc32(compressed),b'Mogo SC Medium',b'')
    path = Path(out)/'font.bin'
    path.write_bytes(h+struct.pack('<I',zlib.crc32(h))+compressed)
    exe = Path(out)/'native'
    (Path(out)/'rtthread.h').write_text('#pragma once\ntypedef int rt_err_t,rt_tick_t,rt_int32_t;\n#define RT_EOK 0\n#define RT_EBUSY 7\n#define RT_ETIMEOUT 2\n')
    (Path(out)/'lwip').mkdir()
    (Path(out)/'lwip/ip_addr.h').write_text('#define LWIP_IPV4 1\n#define LWIP_IPV6 0\n#define LWIP_IPV6_NUM_ADDRESSES 0\n#define IPADDR_STRLEN_MAX 48\n')
    lib = root/'components/compute_reader_font'
    packets=Path(out)/'font-packets'
    subprocess.run(['cc','-std=c11','-DCRF_HOST_TEST','-DMOGO_ACPU_FONT','-fsanitize=undefined',
                    '-fno-sanitize-recover=all','-Isrc/ui/native','-I'+str(lib/'include'),
                    'tests/mogo/font_packets.c',lib/'compute_reader_font.c','-lm','-o',packets],cwd=root,check=True)
    subprocess.run([packets],cwd=root,check=True)
    subprocess.run(['cc','-std=c11','-DCRF_HOST_TEST','-DMOGO_HOST','-g',
                    '-fsanitize=undefined','-fno-sanitize-recover=all',
                    '-I'+out,'-Isrc/port','-Isrc/mogo','-Isrc/services','-Isrc/ui','-Isrc/ui/native',
                    '-I'+str(lib),'-I'+str(lib/'include'),'src/ui/native/font.c','src/ui/native/font_library.c','src/ui/native/font_picker.c',
                    '-Imodules/common/http','-ISiFli-SDK/external/mbedtls_228/mbedtls/include','tests/mogo/font_download_cases.c',
                    'src/port/mogo_memory.c','src/mogo/display/canvas.c',
                    'src/mogo/services/calendar.c','src/mogo/app/lock_calendar.c','src/mogo/app/lock_clock.c','src/mogo/app/gallery_draw.c','src/mogo/app/wallpaper_render.c','tests/mogo/epic_scale.c','src/mogo/app/book_ticket_styles.c','src/mogo/app/book_lock_collage.c','src/mogo/app/wallpaper_picker.c',
            'src/mogo/services/reading_journal_model.c','src/mogo/app/journal_draw.c','src/mogo/app/power_usage.c','src/mogo/app/dashboard.c','src/mogo/app/home_header.c',
            '-ISiFli-SDK/external/cJSON-1.7.17','-Drt_memcpy=memcpy','-Drt_memset=memset','SiFli-SDK/external/cJSON-1.7.17/cJSON.c',
            'src/mogo/services/weather_model.c','src/mogo/app/weather_draw.c','src/mogo/app/typography.c',
            '-Isrc/thirdparty/miniz','src/thirdparty/miniz/miniz.c','src/mogo/app/nav_theme.c','-Isrc/mogo/app',view,'src/mogo/display/theme_draw.c','src/mogo/services/theme_bg_model.c','src/mogo/app/dashboard_edit.c','src/mogo/app/home_components.c','src/mogo/app/book_cover_auto.c','src/mogo/app/shelf_art.c',
                    'src/mogo/book/book_shelf_model.c','src/mogo/services/file_tree.c','src/mogo/app/shelf.c','src/mogo/app/shelf_categories.c',
                    'src/mogo/app/reader_annotations.c','src/mogo/app/ui_text_edit.c','src/mogo/app/ui_keyboard.c',
                    'src/mogo/app/ui_ime.c','src/mogo/book/book_search.c','src/mogo/book/reader_selection.c',
                    'src/mogo/app/reader.c','src/mogo/app/reader_input.c','src/mogo/app/ui_text.c','src/mogo/app/reader_chrome.c','src/mogo/app/reader_controls.c','src/mogo/app/reader_pattern.c','src/mogo/book/book_txt_codec.c',
                    'src/mogo/book/gbk.c','src/mogo/reader_engine/re_utf8_scalar.c',
                    lib/'compute_reader_font.c',lib/'font_ftz.c',lib/'font_inflate.c',
                    '-Isrc/platform','src/mogo/app/gallery_input.c','src/mogo/app/settings_view.c',
                    'src/mogo/app/log_view.c','src/mogo/app/upgrade_view.c','src/mogo/app/power_dialog.c',
                    'src/thirdparty/qrcodegen/qrcodegen.c','src/mogo/app/transfer_view.c','src/mogo/app/file_hub.c','src/mogo/app/file_manager.c',
                    'src/ui/native/transfer_screen.c','tests/mogo/transfer_cases.c',
                    'src/services/device_zone.c','src/ui/native/time_screen.c','src/ui/native/wifi_screen.c',
                    'src/ui/native/bluetooth_screen.c','src/ui/native/settings_screen.c','tests/mogo/settings_cases.c','tests/mogo/native.c',
                    'src/ui/native/tts_setup.c','src/mogo/app/reader_tts_ui.c','src/mogo/services/tts.c',
                    'src/mogo/services/tts_text.c','src/mogo/services/tts_provider.c','src/mogo/services/tts_audio.c',
                    'src/mogo/services/tts_speed.c','tests/tts/host.c','-DTEST_TTS_SETUP','-pthread','-lm','-o',exe],cwd=root,check=True)
    reference = Path(out)/'nav.gray'
    reference.write_bytes(b''.join(nav_frames()))
    direct=Path(out)/'card/fonts'
    assets=Path(out)/'card/assets/fonts'
    for folder in (direct,assets):
        folder.mkdir(parents=True)
    latin=root/'SiFli-SDK/example/multimedia/lvgl/lvgl_v9_examples/src/examples/libs/freetype/Lato-Regular.ttf'
    (direct/'A-Lato.TTF').write_bytes(latin.read_bytes())
    (assets/'a-lato.ttf').write_bytes(b'duplicate')
    (assets/'B-中文.ttf').write_bytes(data)
    (direct/'C-invalid.ttf').write_bytes(b'not a valid TrueType file')
    (direct/'.hidden.ttf').write_bytes(data)
    (direct/'name.ttf').mkdir()
    (direct/'test.txt').write_text('ignore')
    (direct/'LXGWNeoXiHeiScreen.ttf').write_bytes(data)
    for i in range(6):
        (assets/f'D{i}.ttf').write_bytes(emoji)
    subprocess.run([exe,path,reference],cwd=out,check=True)
