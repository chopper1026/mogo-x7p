"""Offline tests. No network, credentials or device required."""
import hashlib
import re
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory

root=Path(__file__).resolve().parents[2]
# The approved page is an immutable asset. Keep even infrequent status and
# error messages in sync with the reviewed E4P copy inventory.
copy=(root/'docs/development/validation/20270101-x7p-mimo-copy.md').read_text()
files=[*(root/'src/mogo/services').glob('tts*.[ch]'),*(root/'src/mogo/app').glob('reader*.c'),
       root/'src/ui/apps/reader_tts.inc',root/'src/ui/native/tts_setup.c',
       root/'src/ui/native/settings_screen.c',root/'src/mogo/app/settings_view.c',
       root/'src/services/portal/portal_http.c']
src='\n'.join(p.read_text() for p in files)
items=[s for line in copy.splitlines() if re.match(r'^\| \d+',line) for s in line.split(chr(96))[1::2]]
assert len(items)==167
for item in items:
    assert item in src,item
assert hashlib.sha256((root/'assets/mogo/transfer/tts_setup.html').read_bytes()).hexdigest()==(
    '70f54259c35c15d78b3ade070c64a81407741a0e3ffb3c1455ae7e23109db85f')
print('PASS E4P MiMo copy inventory (167 entries) and byte-exact phone page')

with TemporaryDirectory(prefix='x7p-tts-') as out:
    (Path(out)/'rtthread.h').write_text('#pragma once\n')
    flags=['cc','-I'+out,'-O2','-std=gnu11','-DTEST_TTS_ONLY','-DMOGO_HOST','-fsanitize=undefined','-fno-sanitize-recover=all',
           '-Isrc/mogo','-Isrc/mogo/services','-Isrc/port','-Imodules/common/http',
           'src/mogo/services/tts_text.c','src/mogo/services/tts_audio.c','src/mogo/services/tts_speed.c']
    for name,extra in [('audio_test',[]),('session',['tests/tts/host.c','src/mogo/services/tts.c',
            'src/mogo/services/tts_provider.c','src/port/mogo_memory.c','-pthread',
            '-ISiFli-SDK/external/cJSON-1.7.17','-Drt_memcpy=memcpy','-Drt_memset=memset',
            'SiFli-SDK/external/cJSON-1.7.17/cJSON.c'])]:
        exe=Path(out)/name
        run([*flags,'tests/tts/'+name+'.c',*extra,'-lm','-o',exe],check=True,cwd=root)
        run([exe],check=True,cwd=out,timeout=120)
