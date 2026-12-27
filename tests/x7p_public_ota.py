"""Cross-check Python release signatures with the firmware parser and verifier."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from unittest.mock import patch
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root/'tools'))
from x7p_release import signed_feed, release_notes


def verify(wire, public):
    with tempfile.TemporaryDirectory() as tmp:
        c = Path(tmp)/'feed.c'
        exe = Path(tmp)/'feed'
        c.write_text(r'''
#include "x7p_public_ota.h"
#include "ed25519_verify.h"
#include <stdio.h>
int main(int argc, char **argv) {
    char wire[8193], *body, *signature;
    size_t length = fread(wire, 1, sizeof(wire), stdin), bytes;
    uint8_t key[32], sig[64];
    if (argc != 2 || length > 8192 || !epd_ed25519_parse_hex_pubkey(argv[1],key) ||
        !x7p_split_feed(wire,length,&body,&bytes,&signature) ||
        !epd_ed25519_parse_hex_pubkey(signature+64,sig+32)) return 1;
    signature[64] = 0;
    if (!epd_ed25519_parse_hex_pubkey(signature,sig) ||
        !epd_ed25519_verify(key,(uint8_t*)body,bytes,sig)) return 2;
    return fwrite(body,1,bytes,stdout)!=bytes;
}
''')
        lib = root/'src/thirdparty/ed25519'
        subprocess.run(['cc','-I',root/'src/services/cloud','-I',lib,c,
                        lib/'ed25519_verify.c','-o',exe],check=True)
        def run(data):
            return subprocess.run([exe,public],input=data,capture_output=True)
        result = run(wire)
        assert result.returncode == 0 and json.loads(result.stdout) == json.loads(wire)['signed']
        if b'"changelog":"' in wire:
            assert run(wire.replace(b'"changelog":"', b'"changelog":"!')).returncode != 0
        for bad in (wire.replace(b'mogo-x7p', b'mogo-zzz'), wire[:100], wire+b'!', b'{}'):
            assert run(bad).returncode != 0


if __name__ == '__main__':
    if len(sys.argv) == 2:
        verify(Path(sys.argv[1]).read_bytes(), (root/'tools/x7p_beta.pub').read_text().strip())
    else:
        k = Ed25519PrivateKey.generate()
        for invalid in ('', '   ', 'a\x00b', '字'*128):
            with patch.object(Path, 'read_text', return_value=invalid):
                try:
                    release_notes('0.1.1-beta.4')
                except ValueError:
                    continue
                raise AssertionError('Invalid release notes accepted')
        notes = release_notes('0.1.1-beta.4')
        wire = signed_feed(k, '0.1.1-beta.4', {}, b'ota', b'usb', 'a'*40, notes)
        verify(wire, k.public_key().public_bytes_raw().hex())
        offer = json.loads(wire)['signed']['ota']
        assert offer['changelog'] == notes and len(notes.encode()) <= 383
        assert offer['version_code'] == 10133
        k.public_key().verify(bytes.fromhex(offer['package_sig']), offer['package_sha256'].encode())
