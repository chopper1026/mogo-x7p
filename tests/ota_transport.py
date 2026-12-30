"""Inject transport faults into the actual X7pro download loop, without an RTOS or radio."""
from pathlib import Path
import json
import hashlib
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root/'src/services/cloud/epd_ota.c').read_text()
with tempfile.TemporaryDirectory(prefix='x7p-ota-') as tmp:
    out = Path(tmp)
    start = source.index('typedef struct', source.index('/* ---------- Streaming Range'))
    (out/'callbacks.inc').write_text(source[start:source.index('static bool verify_downloaded_package', start)])
    start = source.index('    epd_http_stream_response_t resp;', source.index('static void run_ota_download_with_lease'))
    (out/'download.inc').write_text(source[start:source.index('    epd_app_free(wbuf);', start)])
    for channel in ('public', 'lab'):
        exe = out/channel
        flags = ['-DX7P_PUBLIC_OTA'] if channel=='public' else []
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined',
                        '-fno-sanitize-recover=all', *flags, '-I'+tmp, '-Isrc/services/cloud',
                        '-Imodules/common/http', 'tests/ota_transport.c', '-o', exe], cwd=root, check=True)
        subprocess.run([exe], cwd=out, check=True, timeout=10)

    # Same cJSON and SHA-256 implementations used by the firmware.
    def section(start, end):
        pos = source.index(start)
        return source[pos:source.index(end, pos)]
    ui = (root/'src/mogo/app/upgrade_view.c').read_text()
    (out/'report.inc').write_text(
        section('static int public_report', '#endif') +
        section('static void confirm_boot_worker', 'static void ota_worker_entry') +
        ui[ui.index('static bool hit_rect'):ui.index('/* ---- Scheme A')])
    exe = out/'report'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-DX7P_PUBLIC_OTA',
                    '-I'+tmp,'-Isrc/services/cloud','-Isrc/services','-Isrc/mogo',
                    '-Imodules/common/http','tests/ota_report.c','-o',exe],cwd=root,check=True)
    subprocess.run([exe],cwd=out,check=True,timeout=10)

    (out/'selector.inc').write_text(
        section('static void copy_str', 'static void ensure_ota_zeroed') +
        section('static bool hex_to_bytes', 'static bool ota_is_en') +
        section('static const char *offer_string', 'static void accept_offer'))
    (out/'rtthread.h').write_text(''.join(f'#define rt_{n} {n}\n' for n in
                                             ('malloc','free','realloc','memcpy','memset')))
    (out/'test_config.h').write_text('#define MBEDTLS_SHA256_C\n')
    external = root/'SiFli-SDK/external'
    tls = external/'mbedtls_228/mbedtls'
    cjson = external/'cJSON-1.7.17'
    exe = out/'selector'
    subprocess.run(['cc','-std=c11','-DX7P_PUBLIC_OTA','-DPKG_USING_MBEDTLS',
                    '-DMBEDTLS_CONFIG_FILE="test_config.h"', '-I'+tmp, '-Isrc/services/cloud',
                    '-Iproject/dfu','-I'+str(tls/'include'),'-I'+str(cjson),
                    'tests/ota_compact.c',cjson/'cJSON.c',tls/'library/sha256.c',
                    tls/'library/platform_util.c','-lm','-o',exe],cwd=root,check=True)
    base = b''.join(bytes([i])*n for i,n in [(1,8195),(3,13),(4,14),(5,15)])
    item = dict(mask=5, prefix=111, dfu_size=14, ftab_size=15, base=hashlib.sha256(base).hexdigest(),
                tail=b'PK'.hex(), sha256='1'*64, sig='2'*128)
    subprocess.run([exe], input=json.dumps(item).encode(), cwd=out, check=True, timeout=10)
