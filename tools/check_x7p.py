"""Validate the factory baseline, compiled board, linked reader and flash layout."""
import argparse
import os
import hashlib
import json
from pathlib import Path
import re
import subprocess
import zlib
import shutil
import struct
import zipfile

from package_dfu import FTAB_CAPACITY, LAYOUT, binding_matches, check_identity, image_version, read_targets

FONT_SLOT = 3456 * 1024

ROOT = Path(__file__).resolve().parents[1]
BOARD = 'sf32lb57-epd-gyd7n6_hcpu'
BUILD = ROOT / 'project' / ('build_' + BOARD)
PIN = json.loads((ROOT / 'tools/x7p_baseline.json').read_text())
FORBIDDEN = re.compile(rb'esp[-_]idf|esp32s?3|esp_err|esp_timer|epdiy|cst83[0-9]|ft6336|metalio|mogo-e4p|esp_log|freertos/', re.I)
WAVEFORM = 'src/boards/epd_e0470a03_57x/waveform/epd_waveform.bin'
TARGETS = {'main:1':'main.bin/ER_IROM1.bin', 'main:2':'main.bin/ER_IROM2.bin',
           'acpu':'acpu/acpu.bin', 'dfu':'dfu/dfu.bin', 'wave_table':WAVEFORM,
           'bootloader':'bootloader/bootloader.bin','ftab':'ftab/ftab.bin'}


def require(condition, reason):
    if not condition:
        raise SystemExit('FAIL ' + str(reason))


def sha(data):
    return hashlib.sha256(data).hexdigest()


def screen(data, source):
    match = FORBIDDEN.search(data)
    if match:
        raise SystemExit(f'Unexpected platform reference in {source}: {match.group()!r}')


def check_sources():
    sdk = subprocess.check_output(['git','-C',ROOT/'SiFli-SDK','rev-parse','HEAD'], text=True).strip()
    require(sdk == PIN['sdk'], 'unexpected SDK revision')
    frozen = PIN['hardware_sha256']
    layout = PIN['product_layout_sha256']
    require(set(layout) == set(PIN['factory_layout_sha256']) ==
            {f'project/{BOARD}/ptab.json', f'project/{BOARD}/link.lds'}, 'layout inputs')
    panel = PIN['product_panel_sha256']
    require(set(panel) == {'src/boards/epd_e0470a03_57x/reference57/epd_e0470a03.c',
                           'src/boards/epd_e0470a03_57x/epd_display_chunks.h',
                           'src/boards/epd_e0470a03_57x/epd_waveform.h',
                           'src/boards/epd_e0470a03_57x/gyd7n6/epd_policy.c',
                           'src/boards/epd_e0470a03_57x/gyd7n6/reference_waveform.c'}
            and panel.keys() <= frozen.keys(), 'panel extension')
    light = PIN['product_frontlight_sha256']
    require(set(light) == {'boards/sf32lb57-epd-gyd7n6/bsp_frontlight.c',
                           'src/boards/frontlight_device.h'}
            and light.keys() <= frozen.keys(), 'frontlight extension')
    touch = PIN['product_touch_sha256']
    require(set(touch) == {'boards/sf32lb57-epd-gyd7n6/bsp_touch_ft5446.c'}
            and touch.keys() <= frozen.keys(), 'touch extension')
    wlan = PIN['product_wlan_sha256']
    require(set(wlan) == {'components/wlan/src/wlan_rt_adapter.c'}
            and wlan.keys() <= frozen.keys(), 'WLAN adapter extension')
    for name, expected in {**frozen, **layout, **panel, **touch, **light, **wlan}.items():
        require(sha((ROOT/name).read_bytes()) == expected, name)
    for top in ['boards','src/boards','components/sdcard','components/wlan']:
        for path in (ROOT/top).rglob('*'):
            if path.suffix.lower() in {'.c','.cpp','.h','.s','.bin','.a','.inc','.py','.conf'} or path.name=='SConscript':
                require(path.relative_to(ROOT).as_posix() in frozen, path)
    for path in (ROOT/'src').rglob('*'):
        if path.suffix in {'.c','.h','.cpp','.inc'} or path.name=='SConscript':
            screen(path.read_bytes(), path)
    print(f'PASS SDK revision, {len(frozen)-len(panel)-len(touch)-len(light)-len(wlan)} factory files, pinned panel, frontlight, WLAN and FT5446 drivers, X7P linker and partition inputs, source scan')


def check_linked_font(linked):
    start = 0x12620000
    require(linked['ui_initial_font_resource'] == start and
            linked['__x7p_font_slot_end'] == start + FONT_SLOT, 'font slot in ELF')
    image = (BUILD / TARGETS['main:2']).read_bytes()
    header = image[:256]
    magic, version, length, text_size, emoji_size, text_crc, packed_crc = struct.unpack_from('<7I', header)
    require((magic, version) == (0x31524653, 1) and
            zlib.crc32(header[:252]) == struct.unpack_from('<I',header,252)[0] and
            256 + length <= FONT_SLOT < len(image), 'font header, size or CRC')
    require(not any(image[256 + length:FONT_SLOT]), 'non-font data in erasable slot')
    packed = image[256:256 + length]
    tag, total, block_size, count = struct.unpack_from('<4sIII', packed)
    require(zlib.crc32(packed) == packed_crc and tag == b'FTZ1' and
            total == text_size + emoji_size and block_size in (16384,32768) and
            count == (total + block_size - 1) // block_size, 'compressed font')
    offsets = struct.unpack_from(f'<{count+1}I',packed,16)
    require(offsets[0] == 20 + count*4 and offsets[-1] == length, 'font offsets')
    text = (ROOT/'font/MogoSC-Medium.ttf').read_bytes()
    emoji = (ROOT/'font/emoji/EPD-Emoji.ttf').read_bytes()
    source = text + emoji
    require((len(text), len(emoji), zlib.crc32(text)) == (text_size,emoji_size,text_crc),
            'font identity')
    for i, (left, right) in enumerate(zip(offsets, offsets[1:])):
        require(zlib.decompress(packed[left:right]) == source[i*block_size:(i+1)*block_size],
                f'font block {i}')
    print(f'PASS Mogo SC and Emoji {256+length}/{FONT_SLOT} bytes, immutable data outside slot')


def check_generated_layout():
    require(binding_matches(BUILD), 'HCPU companion mismatch, use tools/build_x7p.sh')
    targets = read_targets(ROOT/'project'/BOARD/'ptab.json')
    for folder in ('', 'dfu', 'bootloader', 'acpu', 'ftab'):
        path = BUILD / folder / 'ptab.h'
        defines = dict(re.findall(r'^#define\s+(\w+)\s+\((0x\w+)\)',path.read_text(),re.M))
        for name, tag in [('main','HCPU_FLASH_CODE'), ('resources','BUILTIN_RESOURCE'),
                          ('ftab','FLASH_TABLE'), ('acpu','DFU_ACPU_FLASH')]:
            pair = tuple(int(defines[tag+suffix],0) for suffix in ('_START_ADDR','_SIZE'))
            require(pair == targets[name], f'{path} {tag}')
    for target, name in [('ftab','ftab'), ('main','main:1'), ('dfu','dfu')]:
        check_identity(target, (BUILD/TARGETS[name]).read_bytes())
    profile = json.loads((BUILD/'app-profile.json').read_text())
    require(image_version((BUILD/TARGETS['main:1']).read_bytes()) == profile['version_code'],
            'HCPU version does not match profile')
    loader_bytes = (BUILD/TARGETS['dfu']).stat().st_size
    require(struct.unpack_from('<I', (BUILD/TARGETS['ftab']).read_bytes(), 0x1000)[0] == loader_bytes,
            'ftab DFU length does not match this loader')
    loader_map = (BUILD/'dfu/dfu.map').read_text()
    for name in ('dfu_version_allowed', 'dfu_version_reserve'):
        require(re.search(r'^\s+0x[0-9a-fA-F]+\s+' + name + r'$', loader_map, re.M),
                'missing loader version check: ' + name)
    print('PASS generated partition headers, boot descriptors, version code and DFU layout')


def check_product(table, units, main, base):
    config = (BUILD / 'rtconfig.h').read_text()
    identity = (BUILD/'epd_app_profile.h').read_text()
    build_id = re.search(r'^#define EPD_APP_BUILD_ID "([0-9a-f]{64})"', identity, re.M)
    require(build_id and build_id[1].encode() in main and
            (ROOT/'VERSION').read_text().strip().encode() in main, 'firmware version and build ID')

    require(not re.search(r'^#define RT_USING_(XIP_)?MODULE\b', config, re.M), 'SDK module loader')
    removed = {'app_installer.c', 'app_management.c', 'app_sap.c', 'app_module.c',
               'app_package.c', 'epd_pkg_service.c', 'portal_package.c', 'app_lv_proxy.c',
               'app_card.c', 'tones.c', 'sound_tone.c', 'ui_user_guide.c', 'ui_home_model.c'}
    require(not {Path(u).name for u in units} & removed, 'unexpected factory platform sources')
    require(not any(p in table for p in (b'assets/ezip/', b'assets/sounds/', b'assets/guide/')),
            'factory assets')
    nm = shutil.which('arm-none-eabi-nm')
    if not nm:
        tools = sorted((Path.home()/'.sifli/tools/arm-none-eabi-gcc').glob('*/bin/arm-none-eabi-nm'))
        require(tools, 'source SiFli-SDK/export.sh before checking firmware')
        nm = tools[-1]
    symbols = subprocess.check_output([nm, '-S', '--defined-only', BUILD/'main.elf'], text=True)
    linked = {fields[-1]: int(fields[0], 16) for fields in map(str.split, symbols.splitlines())
              if len(fields) in (3, 4)}
    require('adapter_join' in linked and 'aic_wifi_stop_sta' in linked, 'STA join and cleanup')
    pool = re.search(r'^([0-9a-f]+)\s+([0-9a-f]+)\s+[bB]\s+mogo_app_psram_pool$', symbols, re.M)
    require(pool and int(pool[2], 16) == 11136 * 1024, 'X7P PSRAM pool size')
    start = int(pool[1], 16)
    end = linked['__RW_PSRAM_NON_RET_end__']
    require(0x60000000 <= linked['__rw_psram1_bss_start__'] <= start and start % 32 == 0 and
            start + int(pool[2], 16) <= linked['__rw_psram1_bss_end__'] <=
            linked['__RW_PSRAM_NON_RET_start__'] <= end <= 0x60D80000, 'X7P PSRAM layout')
    print(f'PASS X7P PSRAM pool {int(pool[2], 16)} B, {0x60D80000-end} B before ACPU')
    require(linked.get('mogo_flash_layout') == base + 0x204, 'X7P companion table offset')
    for marker in (b'/flash/mogo/ota-v2.bin', b'/sdcard/.mogo-x7p/ota-v2'):
        require(marker in main, f'missing OTA path {marker}')
    for marker in (b'sf57-16m-v1', b'/flash/system/ota_pending.json', b'/sdcard/.epd/ota_backup'):
        require(marker not in main, f'legacy OTA marker {marker}')
    require(b'/sdcard/logs' not in main and 'epd_crash_mirror_pending_to_sd' not in linked,
            'unexpected crash log mirror on TF card')
    require(b'/flash/system/crash' in main and b'/sdcard/.mogo-x7p/logs' in main,
            'missing internal crash storage or opt-in log path')
    require(b'0:/X7PDFU2/MAIN.BIN' in (BUILD/TARGETS['dfu']).read_bytes(), 'stale DFU stage directory')
    check_linked_font(linked)
    from mogo_assets import READER, SHELF, WALLPAPER, HOME, QUICK, STATUS, SETTINGS, INPUT, FILES, masks, tab_mask, toolbar_mask, weather_masks, nav_tiles
    source_icons = dict(masks())
    expected = b"".join(toolbar_mask(source_icons[name]) for name in READER)
    start = linked.get("mogo_reader_icons", 0) - base
    require(start >= 0 and main[start:start+len(expected)] == expected,
            'reader toolbar icons differ from the product masks')
    expected = b"".join(tab_mask(source_icons[name], 34) for name in SHELF)
    start = linked.get("mogo_shelf_icons", 0) - base
    require(start >= 0 and main[start:start+len(expected)] == expected,
            'shelf icons differ from the product masks')
    expected = b"".join(tab_mask(source_icons[name], 34) for name in WALLPAPER) + tab_mask(source_icons["power"], 58)
    start = linked.get("mogo_wallpaper_icons", 0) - base
    require(start >= 0 and main[start:start+len(expected)] == expected,
            'wallpaper icons differ from the product masks')
    from x7p_lab_profile import read_profile
    lab = read_profile()
    host = "mogo.mantake.shop"
    config = (ROOT / "src/port/component_origin.h").read_text()
    require('#define COMPONENT_EDGE "124.222.178.203"' in config and
            re.search(r'^#define COMPONENT_PORT 16717$', config, re.M), 'unexpected domestic gateway')
    for name in ("COMPONENT_EDGE", "COMPONENT_KEY"):
        value = config.split('#define '+name+' "')[1].split('"')[0]
        if name == 'COMPONENT_KEY':
            require(len(value)==130 and value.startswith('04') and
                    hashlib.sha256(bytes.fromhex(value)).hexdigest()=='5416489b00f7d78daff5bda0cffdc2757d8aaf22e9beec19f9a1946e5867e2e6',
                    "unexpected component signing key")
        require(value.encode() in main, "missing official component parameter "+name)
    channel = b"X7P-WEATHER-HOST=" + host.encode() + b"\0"
    for marker in (b'cloud_override.json', b'/flash/system/cloud_id.bin', b'/flash/system/cloud_prefs.json',
                   b'/api/v1/device/commands', b'/api/v1/device/crashes'):
        require(marker not in main, 'legacy cloud path '+str(marker))
    if os.getenv('X7P_PUBLIC_OTA') == '1':
        key = os.environ['EPD_OTA_PUBKEY_HEX']
        loader = (BUILD/TARGETS['dfu']).read_bytes()
        require(not lab and b'x7p-lab' not in main and key.encode() in main and
                (bytes.fromhex(key) in loader or key.encode() in loader), 'public OTA key mismatch')
        for marker in (b'/api/v2/firmware/devices/mogo-x7p/ota/update.json', b'/mogo-ota/mogo-x7p/-/git/raw/main/update.json'):
            require(marker in main, 'public OTA endpoint missing')
        cfg = (BUILD / 'epd_cloud_build_config.h').read_text()
        require('#define EPD_CLOUD_DEFAULT_ENABLED 0' in cfg and
                '#define EPD_BUILD_ATTEST_STR ""' in cfg, 'public build contains enrollment')
    elif lab:
        for item in (lab['url'].encode(), bytes.fromhex(lab['ca']), lab['join'].encode(),
                     lab['ota'].encode(), lab['id'].encode()):
            require(item in main, 'X7P lab profile mismatch')
        require(bytes.fromhex(lab['ota']) in (BUILD/TARGETS['dfu']).read_bytes() or
                lab['ota'].encode() in (BUILD/TARGETS['dfu']).read_bytes(), 'DFU lab key mismatch')
    else:
        require(b'x7p-lab' not in main, 'lab profile in offline firmware')
    require(channel in main, "weather host does not match build environment")
    for path in (b'/api/v2/components/weather/locations?q=', b'/api/v2/components/weather/forecast?locationId=',
                 b'/api/v2/components/weather/auto-location', b'/api/v2/components/weather/backgrounds',
                 b'/api/v2/components/theme-backgrounds?slot=nav', b'/api/v2/theme-releases/', b'/api/v2/nav-background-releases/', b'/api/v2/weather-background-releases/'):
        require(path in main, 'missing component route '+str(path))
    for marker in (b'/.readpico/', b'Pico-settings.backup', b'X7PPREF1', b'RPHIST2', b'PICOSET>'):
        require(marker not in main, 'foreign reader data path or backup format in X7P firmware')
    for symbol in ('portable_preview','portable_confirm','home_backup_press','backup_draw',
                   'reading_journal_decode_legacy','reading_stats_import_legacy','history_confirm'):
        require(symbol not in linked, 'backup or data conversion still linked: '+symbol)
    spans = (ROOT/'assets/mogo/calendar_digits.h').read_text().split('calendar_digit_spans[]')[1]
    calendar_runs = bytes(map(int,re.findall(r'\d+',spans)))
    require(len(calendar_runs)==10310, "invalid calendar digits")
    digits = (ROOT/'assets/mogo/clock_digits.h').read_text().split('clock_digit_runs[]')[1]
    clock_runs = bytes(int(x,16) for x in re.findall(r'0x[0-9a-fA-F]{2}', digits))
    require(len(clock_runs)==42436, "invalid clock digit table")
    def tts_mask(name):
        data=(ROOT/('assets/mogo/'+name+'.inc')).read_text().split('static const unsigned char mogo_'+name+'[] = {')[1]
        return bytes(map(int,re.findall(r'\d+',data)))
    for key, expected in [('mogo_tts_icons',tts_mask('tts_icons')),('mogo_tts_key',tts_mask('tts_key')),
                          ('mogo_file_icons',b''.join(tab_mask(source_icons[name],36) for name in FILES)),
                          ('mogo_theme_icons',b''.join(tab_mask(source_icons[name],32) for name in
                           ('chevron_left','chevron_right','house','check','refresh_cw','download'))),
                          ('mogo_nav_tiles',nav_tiles()), ('calendar_digit_spans',calendar_runs), ('clock_digit_runs',clock_runs),
                          ('mogo_page_back', tab_mask(source_icons['animate_circle_chevron_left'],48)),
                          ('mogo_avatar_check', tab_mask(source_icons['check'],28)),
                          ('mogo_input_icons', b''.join(tab_mask(source_icons[name],26) for name in INPUT)
                           + tab_mask(source_icons['animate_circle_chevron_left'],52)
                           + tab_mask(source_icons['rotate_cw'],30)),
                          ('mogo_settings_icons', b''.join(tab_mask(source_icons[name],26) for name in SETTINGS)),
                          ('mogo_settings_avatar', (ROOT/'assets/mogo/avatar_4bpp.bin').read_bytes()[1800:]),
                          ('mogo_status_icons', b''.join(tab_mask(source_icons[name],size) for name,size in STATUS)),
                          ('mogo_quick_icons', b''.join(tab_mask(source_icons[name],44) for name in QUICK)),
                          ('mogo_charge_icons',tab_mask(source_icons['zap'],32)+tab_mask(source_icons['check'],32)),
                          ('mogo_gray_test', (ROOT/'assets/mogo/display-test.png').read_bytes()),
                          ('mogo_weather_masks', b"".join(weather_masks())),
                          ('mogo_home_icons', b"".join(tab_mask(source_icons[name], 32) for name in HOME)),
                          ('mogo_home_avatar', (ROOT/'assets/mogo/avatar_4bpp.bin').read_bytes()[:1800])]:
        start = linked.get(key, 0) - base
        require(start >= 0 and main[start:start+len(expected)] == expected, key+' differs from product assets')
    forbidden = ('dlmodule_', '__rtmsym_', 'app_installer_', 'app_module_open', 'app_sap_',
                 'app_package_', 'epd_pkg_', 'portal_package_', 'epd_tone_asset', 'sound_tone_')
    require('dlopen' not in linked and not any(k.startswith(forbidden) for k in linked),
            'application loader, installer, exports or tones still linked')
    require(not any(k.startswith('inbox_') for k in linked), 'retired inbox still linked')
    for symbol in ('tts_start_at','tts_start_verify','tts_key_publish','tts_fetch','tts_thread',
                   'reader_tts_draw_player','reader_tts_draw_standby','reader_tts_draw_float','tts_setup_draw',
                   'file_hub_draw','reading_sync_start','reading_exchange','sync_screen_draw','sync_tls_pair','transfer_network_draw','transfer_usb_draw','qrcodegen_encodeText','portal_upload_snapshot','upgrade_draw','upgrade_hit','log_send_start','log_send_poll','log_part_valid',
                   'device_log_tick','device_log_clear','device_log_enable','syslog_file_append','log_view_draw','log_view_hit',
                   'power_history_sample','power_history_view','power_history_flush','power_history_break','ui_power_usage_tap','ui_power_usage_draw','native_input_frame','native_input_barrier','native_turn_window','home_replay_turn','home_turn_intent','native_select_tab','theme_draw','nav_live_preview','nav_art','theme_action','theme_start','component_get','component_edge_get','weather_bg_release_verify','chrome_draw_header','chrome_draw_footer','chrome_editor','chrome_body','reader_pages_query','rc_due','rc_click_event','rc_input_draw','rc_input_valid','home_reader_gesture',
                   'native_capture','quick_show','screenshot_save','lock_calendar_draw','calendar_date','calendar_lunar_text','lock_clock_draw','lock_charge_draw','native_lock_tick','wall_art_rotate','wall_art_presented','home_wallpaper_rotate','cover_stream','gallery_draw','gallery_open','gallery_select','reading_guides','typography_draw','typography_input','presets_open','presets_change',
                   'weather_card','weather_get','weather_forecast_parse_result','weather_start',
                   'weather_bg_manifest_parse','mogo_txt_index','epub_package','epub_anchor','mogo_read_entry','re_toc_view_toggle',
                   'reading_state_open','reading_flush','reading_tick','reading_toggle',
                   'reading_delete','reading_days_add','reader_pattern',
                   'mogo_changed_area','hl_open','hl_change','hl_note','hl_remove_selected','hl_retry',
                   'an_draw_marks','an_draw_selection','mogo_invert','native_slider_send','epd_reader_polish_stage','an_editor_draw',
                   'reader_engine_load','reader_engine_paint','reader_engine_tap_link','dict_view_draw','ui_text_glyph_styled',
                   'ui_text_book_font_add','mogo_palm_chapters','mogo_palm_record_read','mogo_palm_flow_index','mogo_palm_rewrite_css','re_woff1_unpack','re_font_unwrap',
                   'pref_paper_ex','home_paper_bg_select','reader_bg_ensure','reader_bg_composite',
                   'settings_paper_step','reader_bg_sheet_warm','rc_paper_thumb',
                   'reader_selection_select_range','ui_keyboard_draw','ui_ime_candidates_page','book_search_candidates',
                   'book_search_match','book_search_initials_prefix','book_shelf_compare','shelf_draw',
                   'home_shelf_apply','shelf_prepare','shelf_warm','shelf_rail','shelf_paper','book_auto_cover_render',
                   'dashboard_draw','dashboard_overlay','dashboard_change','dashboard_hit','dash_books_step',
                   'journal_record','journal_flush','journal_detail','ui_reading_stats_hit','ui_reading_stats_detail','ui_reading_journal_widget',
                   'dash_excerpt_observe','dash_excerpt_load','dash_excerpt_flush',
                   'app_home_grid_encode','app_home_grid_decode','app_home_grid_plan_move','app_home_grid_plan_resize',
                   'book_wallpaper_draw','book_wallpaper_prepare','wallpaper_picker_v3','wallpaper_album_draw','wallpaper_ticket_gallery_draw','wallpaper_rotation_draw','book_ticket_style_draw','book_lock_collage_render','bookmark_cover_draw','home_wallpaper_apply',
                   'epub_art','palm_art','cover_portrait','cover_thumbnail','png_read_info','jd_prepare',
                   'shelf_store_scan','shelf_store_change','shelf_hit','shelf_tap','shelf_filter',
                   'mogo_reader_icons','rc_paint','rc_drag','rc_body_swipe','rc_body_tap','mogo_tabs','mogo_lock_z','mogo_main','native_present','native_input_init',
                   'home_ripple_build','epd_home_ripple_stage','settings_home_ripple','native_present_settings_swipe',
                   'settings_gestures','settings_gesture_edge_px','pref_gestures_draw','native_gesture_swipe',
                   'edge_feedback_show','edge_feedback_step',
                   'home_edge_back','home_horizontal_zone','home_gesture_capture',
                   'epd_display_pipe_begin','epd_display_pipe_l8_portrait','epd_display_pipe_commit',
                   'epd_display_pipe_sync','epd_display_pipe_gray4_delta',
                   'epd_image_epic_gray_transform','HAL_EPIC_BlendStartEx_IT',
                   'ui_keyboard_hint_press','native_keyboard_settle',
                   'light_drag_process','frontlight_preview_mode','quick_preview_slider',
                   'native_font_init','home_process','native_pages_process','crf_batch',
                   'epd_power_process','board_pm_set_system_sleep'):
        require(symbol in linked, symbol)
    require(linked['BuiltinApp1Tab_start']==linked['BuiltinApp1Tab_end'], 'SDK built-in applications')
    require(not re.search(r'^#define (?:LVGL_\w+|LV_\w+|EPD_USE_LVGL|GUI_APP_FRAMEWORK|PKG_USING_LITTLEVGL2RTT)\b',
                          config, re.M), 'graphics framework configuration')
    require(not any(re.search(r'/(?:lvgl(?:_v\d+)?|littlevgl2rtt|app_fwk)/|/lv_\w+\.c$',u,re.I)
                    for u in units), 'graphics framework sources')
    require(not any(k.startswith(('lv_', 'littlevgl2rtt_', 'gui_app_', '__wrap_lv_', 'ui_icon_'))
                    for k in linked), 'framework symbols or graphical controls')
    for core in ['main', 'acpu/acpu', 'dfu/dfu', 'bootloader/bootloader']:
        elf = BUILD/(core+'.elf')
        listing = subprocess.check_output([nm, '--defined-only', elf], text=True)
        require(not re.search(r'(?m)\s_*(?:lv_|lvgl_|littlevgl2rtt_|gui_app_|ri_svg_)\w+$', listing),
                'unexpected GUI / SVG runtime in '+core)
    require('mogo_present' not in linked, 'L8 delivery path')
    require(not any(p in main for p in (b'/api/package',b'/api/apps',b'/api/pkg/repo',
            b'/api/layout/', b'app_uninstall',b'app_install\0')), 'unexpected web installation route')
    import ssl
    start = linked.get('font_mirror_r3', 0) - base
    require(start >= 0 and sha(ssl.PEM_cert_to_DER_cert(main[start:start+2048].split(b'\0',1)[0].decode())) ==
            'cbb522d7b7f127ad6a0113865bdf1cd4102e7d0759af635a7cf4720dc963c53b',
            'missing font mirror GlobalSign R3 root')
    lock = zlib.decompress(main[linked['mogo_lock_z']-base:])
    original = (ROOT/'assets/mogo/lock_4bpp.bin').read_bytes()
    require(len(lock) == len(original) == 684*608 and all(
        (lock[x*608+y//2] >> (4*(y%2))) & 15 == (original[y*342+x//2] >> (4*(x%2))) & 15
        for y in range(1216) for x in range(684)), 'E4P lock screen')
    transfer = ROOT/'assets/mogo/transfer'
    inventory=(ROOT/'docs/development/validation/20270101-x7p-mimo-copy.md').read_text()
    phrases=[s for line in inventory.splitlines() if re.match(r'^\| \d+',line)
             for s in line.split(chr(96))[1::2]]
    require(len(phrases)==167 and all(s.encode() in main for s in phrases), 'MiMo device copy')
    require(sha((transfer/'tts_setup.html').read_bytes()) ==
            '70f54259c35c15d78b3ade070c64a81407741a0e3ffb3c1455ae7e23109db85f', 'E4P MiMo setup page')
    require(not re.search(rb'\bsk-[A-Za-z0-9._-]{12,}',main),'possible embedded MiMo API key')
    require(b'api.xiaomimimo.com' in main and b'mimo-v2.5-tts' in main, 'MiMo endpoint and model')
    files = sorted(transfer.iterdir())
    resources = {k for k in linked if re.fullmatch(r'resource_\d+', k)}
    require(resources == {'resource_0','resource_1','resource_2','resource_3'} and
            [f.name for f in files] == ['index.html','transfer.css','transfer.js','tts_setup.html'],
            'unexpected transfer page assets')
    for index, path in enumerate(files):
        offset = linked[f'resource_{index}']-base
        require(zlib.decompress(main[offset:],31)==path.read_bytes(),path)
    print('PASS native GRAY4, E4P lock, no LVGL, GUI framework, loader, installer or tones')


def check_build():
    profile = json.loads((BUILD/'app-profile.json').read_text())
    require(profile['board']==BOARD and profile['sdk_commit']==PIN['sdk'], 'build profile')
    commands = (BUILD/'compile_commands.json').read_bytes()
    screen(commands,'compile_commands.json')
    units = {row['file'].replace('\\','/') for row in json.loads(commands)}
    for unit in ['bsp_pinmux.c','bsp_touch_ft5446.c','bsp_frontlight.c','bsp_tf_card.c',
                 'bsp_epd_charge.c','buttons.c','epd_e0470a03.c','epd_policy.c','app_home.c']:
        require(any(s.endswith('/'+unit) for s in units),unit)
    table = (BUILD/'main.map').read_bytes()
    screen(table,'main.map')
    for symbol in [b'mogo_pack_gray4',b'mogo_draw_text_page',b'mogo_read_source',b'book_dictionary_lookup']:
        require(re.search(rb'(?m)^ +0x[\da-fA-F]+ +'+symbol+rb'\s*$',table),symbol)
    flash = next(x for x in json.loads((ROOT/'project'/BOARD/'ptab.json').read_text()) if x.get('mem')=='flash2')
    base = int(flash['base'],0)
    regions = {r['name']:(base+int(r['offset'],0),int(r['max_size'],0)) for r in flash['regions']}
    check_generated_layout()
    regions.update(ftab=(base,FTAB_CAPACITY),bootloader=(base+65536,65536))
    # Last two sectors belong to request and recovery journals.
    regions['dfu'] = (regions['dfu'][0], regions['dfu'][1]-8192)
    check_product(table, units, (BUILD/TARGETS['main:1']).read_bytes(), regions['main:1'][0])
    params = json.loads((BUILD/'sftool_param.json').read_text())
    files = params['write_flash']['files']
    writes = {(BUILD/r['path']).resolve():int(r['address'],0) for r in files}
    require(params['chip']=='SF32LB57' and params['write_flash']['verify'], 'burn configuration')
    require(len(writes)==len(files)==len(TARGETS),'unexpected writes, check storage image and BLE region')
    manifest = []
    for name, rel in TARGETS.items():
        address, cap = regions[name]
        path = (ROOT if name=='wave_table' else BUILD)/rel
        require(writes.get(path)==address, 'wrong address for '+name)
        data = path.read_bytes()
        require(0<len(data)<=cap, 'partition overflow '+name)
        screen(data,name)
        manifest.append(dict(target=name,file=path.name,address=hex(address),
                             bytes=len(data),capacity=cap,sha256=sha(data)))
        print(f'{name:12s} {address:#010x} {len(data):7d}/{cap:7d}  free {cap-len(data)}')
    print('PASS build graph, linked symbols, images and seven flash ranges')
    return manifest


def bundle(manifest, output):
    output.parent.mkdir(exist_ok=True, parents=True)
    with zipfile.ZipFile(output,'w',compression=zipfile.ZIP_DEFLATED) as z:
        for item in manifest:
            name=item['target']
            path=(ROOT if name=='wave_table' else BUILD)/TARGETS[name]
            z.write(path,item['file'])
        z.writestr('inventory.json', json.dumps(dict(board=BOARD,product='mogo-x7p',
            layout=LAYOUT, version=(ROOT/'VERSION').read_text().strip(),hardware_baseline=PIN['platform'],
            sdk=PIN['sdk'],purpose='engineering inspection only, no device acceptance',
            images=manifest),indent=2))
    with zipfile.ZipFile(output) as z:
        for item in manifest:
            require(sha(z.read(item['file']))==item['sha256'],item['file'])
    print(sha(output.read_bytes()),output)


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-only',action='store_true')
    parser.add_argument('--bundle',type=Path,help='save a local engineering archive without FS or BLE data')
    args=parser.parse_args()
    check_sources()
    if not args.source_only:
        rows=check_build()
        if args.bundle:
            bundle(rows,args.bundle)
