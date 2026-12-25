"""Run the built X7pro four-image ZIP through the actual C staging code on host."""
from pathlib import Path
import os
import shutil
import sys
import tempfile
from run import ROOT, PTAB, package_dfu, compile_host, run_host

build=ROOT/'project/build_sf32lb57-epd-gyd7n6_hcpu'
targets={
    'MAIN.BIN':build/'main.bin/ER_IROM1.bin',
    'RES.BIN':build/'main.bin/ER_IROM2.bin',
    'ACPU.BIN':build/'acpu/acpu.bin',
    'WAVE.BIN':ROOT/'src/boards/epd_e0470a03_57x/waveform/epd_waveform.bin',
}
with tempfile.TemporaryDirectory(prefix='x7p-stage-') as tmp:
    work=Path(tmp)
    tf=work/'card'
    tf.mkdir()
    shutil.copyfile(sys.argv[1],tf/'reader.zip')
    exe,env=compile_host(work)
    info,_=run_host(exe,env,'prepare',tf,'0:/reader.zip')
    if int(info['rc']) or int(info['count'])!=4:
        raise SystemExit(info)
    for name,original in targets.items():
        if (tf/'X7PDFU2'/name).read_bytes()!=original.read_bytes():
            raise SystemExit('Staged bytes differ for '+name)
    run_host(exe,env,'cleanup',tf,'0:/reader.zip')
    if any((tf/'X7PDFU2'/name).exists() for name in targets):
        raise SystemExit('Staging directory was not cleared')
    print('PASS C loader staged four firmware images byte-for-byte and cleaned up')

    # Test-only key and simulated installed descriptor. Nothing leaves this temporary directory.
    seed=os.urandom(32)
    key=work/'fixture.pem'
    key.write_bytes(package_dfu.ed25519_encode_pkcs8_pem(seed))
    pub=package_dfu.ed25519_public_key(seed).hex()
    images=dict(zip(('main','resources','acpu','waveform'),targets.values()))
    signed=tf/'signed.zip'
    manifest=package_dfu.package_dfu(signed,PTAB,images,sign_key=key)
    code=manifest['version_code']
    assert code==package_dfu.image_version(images['main'].read_bytes())
    for current,expected in ((code,-10),(code+1,-10),(code-1,0)):
        for action in ('open','prepare'):
            result,_=run_host(exe,env,action,tf,'0:/signed.zip',pub,current)
            assert int(result['rc'])==expected,result
        for name,original in targets.items():
            staged=tf/'X7PDFU2'/name
            if expected: assert not staged.exists()
            else: assert staged.read_bytes()==original.read_bytes()
    run_host(exe,env,'cleanup',tf,'0:/signed.zip')
    assert not list((tf/'X7PDFU2').glob('*.BIN'))
    print('PASS temporary signing fixture and actual X7P images, stricter version gate',code)
