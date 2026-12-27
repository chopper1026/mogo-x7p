# SPDX-License-Identifier: Apache-2.0
"""Direct-compile host tests for project/dfu (package + records + inflate) and tools/package_dfu.py."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))

import package_dfu

PTAB = ROOT / "project/sf32lb57-epd-gyd7n6_hcpu/ptab.json"


def generate_ptab_header(build_dir: Path):
    regions = json.loads(PTAB.read_text(encoding="utf-8"))
    flash = next(bank for bank in regions if isinstance(bank, dict) and bank.get("mem") == "flash2")
    base = package_dfu.ptab_number(flash["base"])
    lines = ["#pragma once", "#include <stdint.h>"]
    for tag in ("HCPU_FLASH_CODE", "BUILTIN_RESOURCE", "DFU_ACPU_FLASH",
                "CUSTOM_EPD_WAVE_TABLE", "DFU_LOADER"):
        matches = [r for r in flash["regions"] if tag in r.get("tags", [])]
        assert len(matches) == 1, tag
        addr = base + package_dfu.ptab_number(matches[0]["offset"])
        size = package_dfu.ptab_number(matches[0]["max_size"])
        lines.append(f"#define {tag}_START_ADDR 0x{addr:08X}u")
        lines.append(f"#define {tag}_SIZE 0x{size:08X}u")
    (build_dir / "ptab.h").write_text("\n".join(lines) + "\n", encoding="utf-8")


def compile_host(build_dir: Path):
    spec = importlib.util.spec_from_file_location("compiler", ROOT / "tests/host_compiler.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    cc, env = mod.compiler_environment(os.environ.get("CC"))

    generate_ptab_header(build_dir)
    exe = build_dir / ("dfu_host.exe" if os.name == "nt" else "dfu_host")
    includes = [build_dir, HERE, ROOT / "project/dfu", ROOT / "src/thirdparty/ed25519"]
    sources = [
        HERE / "host.c",
        ROOT / "project/dfu/dfu_package.c",
        ROOT / "project/dfu/dfu_records.c",
        ROOT / "project/dfu/dfu_zip_inflate.c",
        ROOT / "src/thirdparty/ed25519/ed25519_verify.c",
    ]
    if Path(cc).stem.lower() == "cl":
        cmd = [
            cc, "/nologo", "/std:c11", "/utf-8", "/W3", "/WX", "/wd4244", "/wd4267",
            "/Od", "/RTC1", "/D_CRT_SECURE_NO_WARNINGS",
            *(f"/I{p}" for p in includes), *map(str, sources), f"/Fe:{exe}",
        ]
    else:
        cmd = [
            cc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=undefined" if sys.platform=="darwin" else "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
            "-fno-omit-frame-pointer",
            *(f"-I{p}" for p in includes), *map(str, sources), "-o", str(exe),
        ]
    subprocess.run(cmd, cwd=build_dir, env=env, check=True, timeout=90)
    return exe, env


def run_host(exe, env, *args):
    out = subprocess.check_output([str(exe), *map(str, args)], env=env, text=True, timeout=30).strip()
    lines = out.splitlines()
    head = dict(part.split("=", 1) for part in lines[0].split() if "=" in part) if lines else {}
    return head, lines


def write_mutated_zip(src_zip: Path, dst_zip: Path, mutate_manifest=None, corrupt_entry=None):
    with zipfile.ZipFile(src_zip, "r") as zin, zipfile.ZipFile(dst_zip, "w", compression=zipfile.ZIP_DEFLATED) as zout:
        for info in zin.infolist():
            data = zin.read(info.filename)
            if info.filename == "manifest.json" and mutate_manifest is not None:
                obj = json.loads(data.decode("utf-8"))
                obj = mutate_manifest(obj)
                data = json.dumps(obj, separators=(",", ":")).encode("utf-8") if isinstance(obj, dict) else obj
            if corrupt_entry == info.filename:
                ba = bytearray(data)
                ba[len(ba) // 2] ^= 0xFF
                data = bytes(ba)
            zout.writestr(info.filename, data)


def main():
    with tempfile.TemporaryDirectory(prefix="dfu-host-") as tmp:
        work = Path(tmp)
        build = work / "build"
        build.mkdir()
        tf = work / "tf"
        tf.mkdir()

        exe, env = compile_host(build)
        if os.name != 'nt':
            (build / 'bf0_hal.h').write_text('/* HAL stubs in resume.c */\n')
            resume = build/'resume'
            subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra','-Werror',
                            '-fsanitize=undefined','-fno-sanitize-recover=all',
                            '-I'+str(build),'-I'+str(HERE),'-I'+str(ROOT/'project/dfu'),
                            str(HERE/'resume.c'),str(ROOT/'project/dfu/dfu_records.c'),'-o',str(resume)],
                           env=env,check=True)
            subprocess.run([resume],env=env,check=True,timeout=30)

        # 1. Records & flash state machine tests
        subprocess.run([str(exe), "records"], env=env, check=True, timeout=30)

        # 2. Generate valid 4-target DFU ZIP with real tools/package_dfu.py + real ptab.json
        bins = work / "bins"
        bins.mkdir()
        payloads = {
            "main": b"mogo-x7p-dfu-v2\0" + (b"MAIN-PAYLOAD-" * 600) + bytes(range(256)),
            "resources": (b"RES-BLOB-" * 400),
            "acpu": (b"ACPU-CODE-" * 300),
            "waveform": (b"WAVE-LUT-" * 200),
        }
        words = [v for name in ("resources", "acpu", "waveform")
                 for v in (len(payloads[name]), zlib.crc32(payloads[name]))]
        main_image = bytearray(payloads["main"])
        struct.pack_into("<16s6I", main_image, 0x204, b"mogo-x7p-dfu-v2", *words)
        struct.pack_into("<4sII",main_image,0x22c,b"X7V1",10029,10029^0xffffffff)
        payloads["main"] = bytes(main_image)
        legacy = tf / "EPDDFU"
        legacy.mkdir()
        (legacy / "MAIN.BIN").write_bytes(b"old")
        paths = {}
        for target, data in payloads.items():
            p = bins / f"{target}.bin"
            p.write_bytes(data)
            paths[target] = p

        valid_zip = tf / "valid_deflate.zip"
        manifest = package_dfu.package_dfu(valid_zip, PTAB, paths, store=False)
        assert len(manifest["images"]) == 4
        facts = package_dfu.offer_metadata(valid_zip, manifest)
        assert facts["package_sha256"] == hashlib.sha256(valid_zip.read_bytes()).hexdigest()
        assert facts["package_size"] == valid_zip.stat().st_size
        assert facts["pair_version"] == 1 and facts["product"] == "mogo-x7p"
        assert facts["image_sizes"] == {n:len(data) for n,data in payloads.items()}

        valid_stored = tf / "valid_store.zip"
        package_dfu.package_dfu(valid_stored, PTAB, paths, store=True)

        # Open & prepare deflated 4-target package and verify byte-exact staging
        head, _ = run_host(exe, env, "open", tf, "0:/valid_deflate.zip")
        assert int(head["rc"]) == 0 and int(head["count"]) == 4, head
        assert int(head["total"]) == sum(len(v) for v in payloads.values()), head

        head, _ = run_host(exe, env, "prepare", tf, "0:/valid_deflate.zip")
        assert int(head["rc"]) == 0 and int(head["count"]) == 4, head
        stage_dir = tf / "X7PDFU2"
        assert (stage_dir / "MAIN.BIN").read_bytes() == payloads["main"]
        assert (stage_dir / "RES.BIN").read_bytes() == payloads["resources"]
        assert (stage_dir / "ACPU.BIN").read_bytes() == payloads["acpu"]
        assert (stage_dir / "WAVE.BIN").read_bytes() == payloads["waveform"]
        run_host(exe, env, "cleanup", tf, "0:/valid_deflate.zip")
        assert not any((stage_dir / f).exists() for f in ("MAIN.BIN", "RES.BIN", "ACPU.BIN", "WAVE.BIN"))

        # Stored (uncompressed) package also prepares cleanly
        head, _ = run_host(exe, env, "prepare", tf, "0:/valid_store.zip")
        assert int(head["rc"]) == 0 and int(head["count"]) == 4, head
        assert (stage_dir / "MAIN.BIN").read_bytes() == payloads["main"]
        assert (stage_dir / "ACPU.BIN").read_bytes() == payloads["acpu"]
        run_host(exe, env, "cleanup", tf, "0:/valid_store.zip")
        print("PASS dfu_package valid deflate & store roundtrip (Python package_dfu <-> C bootloader parity)")

        assert (legacy / "MAIN.BIN").read_bytes() == b"old"
        for name in paths:
            subset = {k:v for k,v in paths.items() if k != name}
            try:
                package_dfu.package_dfu(work / "partial.zip", PTAB, subset)
                raise AssertionError(f"Accepted missing {name}")
            except ValueError as err:
                assert "together" in str(err)
            def omit(m):
                m["images"] = [i for i in m["images"] if i["target"] != name]
                return m
            write_mutated_zip(valid_zip, tf / "missing.zip", mutate_manifest=omit)
            head, _ = run_host(exe, env, "open", tf, "0:/missing.zip")
            assert int(head["rc"]) == -5, head

        # 3. Negative cases: wrong board, wrong layout, wrong address, CRC mismatch, no space, invalid path
        write_mutated_zip(valid_zip, tf / "migration.zip",
                          mutate_manifest=lambda m: {**m, "migrate_flash_config":True})
        head, _ = run_host(exe, env, "open", tf, "0:/migration.zip")
        assert int(head["rc"]) == -5, head
        wrong_board = tf / "wrong_board.zip"
        write_mutated_zip(valid_zip, wrong_board, mutate_manifest=lambda m: {**m, "board": "sf32lb52-other"})
        head, _ = run_host(exe, env, "open", tf, "0:/wrong_board.zip")
        assert int(head["rc"]) == -5, head  # DFU_PACKAGE_LAYOUT_MISMATCH

        wrong_layout = tf / "wrong_layout.zip"
        write_mutated_zip(valid_zip, wrong_layout, mutate_manifest=lambda m: {**m, "layout": "mogo-x7p-dfu-v1"})
        head, _ = run_host(exe, env, "open", tf, "0:/wrong_layout.zip")
        assert int(head["rc"]) == -5, head  # DFU_PACKAGE_LAYOUT_MISMATCH

        for version in (None, 2):
            def change_pair(m):
                if version is None:
                    del m["pair_version"]
                else:
                    m["pair_version"] = version
                return m
            write_mutated_zip(valid_zip, tf / "pair.zip", mutate_manifest=change_pair)
            head, _ = run_host(exe, env, "open", tf, "0:/pair.zip")
            assert int(head["rc"]) == -5, head

        def old_resource(m):
            next(i for i in m["images"] if i["target"] == "resources")["address"] = 0x123D8000
            return m
        write_mutated_zip(valid_zip, tf / "old_resource.zip", mutate_manifest=old_resource)
        head, _ = run_host(exe, env, "open", tf, "0:/old_resource.zip")
        assert int(head["rc"]) == -6, head

        wrong_addr = tf / "wrong_addr.zip"
        def shift_addr(m):
            m["images"][0]["address"] += 4096
            return m
        write_mutated_zip(valid_zip, wrong_addr, mutate_manifest=shift_addr)
        head, _ = run_host(exe, env, "open", tf, "0:/wrong_addr.zip")
        assert int(head["rc"]) == -6, head  # DFU_PACKAGE_RANGE

        bad_crc = tf / "bad_crc.zip"
        write_mutated_zip(valid_zip, bad_crc, corrupt_entry="images/ER_IROM1.bin")
        head, _ = run_host(exe, env, "prepare", tf, "0:/bad_crc.zip")
        assert int(head["rc"]) == -7, head  # DFU_PACKAGE_CRC
        assert not (stage_dir / "MAIN.BIN").exists()  # failed prepare must clean staging

        # Corrupted raw deflate bytes inside archive (bitflip compressed payload)
        bad_deflate = tf / "bad_deflate.zip"
        raw = bytearray(valid_zip.read_bytes())
        # Flip bytes inside the first entry's compressed payload (right after 30-byte LFH + filename)
        name_len = struct.unpack_from("<H", raw, 26)[0]
        extra_len = struct.unpack_from("<H", raw, 28)[0]
        payload_off = 30 + name_len + extra_len
        for idx in range(payload_off + 8, payload_off + 24):
            raw[idx] ^= 0xA5
        bad_deflate.write_bytes(bytes(raw))
        head, _ = run_host(exe, env, "prepare", tf, "0:/bad_deflate.zip")
        assert int(head["rc"]) in (-3, -7), head  # DFU_PACKAGE_ZIP or DFU_PACKAGE_CRC
        assert not (stage_dir / "MAIN.BIN").exists()

        # Insufficient TF card free space
        head, _ = run_host(exe, env, "nospace", tf, "0:/valid_deflate.zip")
        assert int(head["rc"]) == -8, head  # DFU_PACKAGE_NO_SPACE

        # Invalid path / traversal rejected
        head, _ = run_host(exe, env, "open", tf, "0:/../valid_deflate.zip")
        assert int(head["rc"]) == -1, head  # DFU_PACKAGE_INVALID

        # Python packager negative check: empty images & overlapping ptab
        try:
            package_dfu.package_dfu(work / "empty.zip", PTAB, {})
            raise AssertionError("Expected empty images to fail")
        except ValueError:
            pass

        bad_ptab = work / "overlap_ptab.json"
        regions = json.loads(PTAB.read_text(encoding="utf-8"))
        flash = next(b for b in regions if isinstance(b, dict) and b.get("mem") == "flash2")
        flash["regions"][1]["offset"] = flash["regions"][0]["offset"]
        bad_ptab.write_text(json.dumps(regions), encoding="utf-8")
        try:
            package_dfu.read_targets(bad_ptab)
            raise AssertionError("Expected overlapping ptab to fail")
        except ValueError as err:
            assert "Overlapping" in str(err), err

        flash["regions"][0]["max_size"] = "0x003B8000"
        flash["regions"][1].update(offset="0x003D8000", max_size="0x0065E000")
        bad_ptab.write_text(json.dumps(regions), encoding="utf-8")
        try:
            package_dfu.read_targets(bad_ptab)
            raise AssertionError("Accepted legacy layout as v2")
        except ValueError as err:
            assert package_dfu.LAYOUT in str(err), err

        for name, capacity in (("main", 6144), ("resources", 4184), ("ftab", 32), ("dfu", 248)):
            probe = bins / "boundary.bin"
            with probe.open("wb") as out:
                out.truncate(capacity * 1024 + 1)
            try:
                package_dfu.package_dfu(work / "overflow.zip", PTAB, {**paths,name:probe})
                raise AssertionError(f"Accepted oversized {name}")
            except ValueError as err:
                assert "capacity" in str(err), err

        print("PASS dfu_package negative controls (board/layout/range/CRC/corrupt-deflate/no-space/path/ptab)")

        # 4. Ed25519 signed one-step RAM DFU (including dfu + ftab last + dynamic address + tamper rejection)
        seed = os.urandom(32)
        pub_hex = package_dfu.ed25519_public_key(seed).hex()
        priv_pem = work / "ota_priv.pem"
        priv_pem.write_bytes(package_dfu.ed25519_encode_pkcs8_pem(seed))

        dfu_bin = bins / "dfu.bin"
        ftab_bin = bins / "ftab.bin"
        dfu_bin.write_bytes(b"mogo-x7p-dfu-v2\0pair_version\0version_code\0" + b"DFU-LOADER-" * 200)
        table = bytearray(0x1004)
        struct.pack_into("<I", table, 0x1000, dfu_bin.stat().st_size)
        for offset in (0x44, 0x84):
            struct.pack_into("<3I", table, offset, 0x12020000, 0x600000, 0x12020000)
        ftab_bin.write_bytes(table)
        for target in ("main", "dfu", "ftab"):
            try:
                package_dfu.check_identity(target, b"mogo-x7p-dfu-v1\0")
                raise AssertionError(f"Accepted stale {target}")
            except ValueError:
                pass

        # Mutate a companion while keeping its ZIP and manifest CRC consistent.
        # Even a correctly signed mismatched set must fail before programming.
        for target in ("resources", "acpu", "waveform"):
            changed = bytes([payloads[target][0] ^ 1]) + payloads[target][1:]
            mixed = bins / "mixed.bin"
            mixed.write_bytes(changed)
            try:
                package_dfu.package_dfu(work / "mixed.zip", PTAB, {**paths, target:mixed})
                raise AssertionError(f"Packager accepted mixed {target}")
            except ValueError as err:
                assert "companion" in str(err)
            for signed in (False, True):
                with zipfile.ZipFile(valid_zip) as src, zipfile.ZipFile(tf/"mixed.zip","w") as dst:
                    meta = json.loads(src.read("manifest.json"))
                    for item in meta["images"]:
                        content = changed if item["target"] == target else src.read(item["file"])
                        item["crc32"] = zlib.crc32(content)
                        dst.writestr(item["file"], content)
                    meta["format_version"] = 2 if signed else 1
                    if signed: meta["version_code"]=10029
                    encoded = json.dumps(meta, separators=(",",":")).encode()
                    dst.writestr("manifest.json", encoded)
                    if signed:
                        dst.writestr("manifest.sig", package_dfu.ed25519_sign_seed(seed, encoded))
                for action in ("open", "prepare"):
                    head, _ = run_host(exe, env, action, tf, "0:/mixed.zip", *([pub_hex] if signed else []))
                    assert int(head["rc"]) == -5 and int(head["count"]) == 0, head
                assert not list(stage_dir.glob("*.BIN"))

        # Once provisioned, the loader must reject unsigned application-only updates too.
        unsigned_main = tf / "unsigned_main.zip"
        package_dfu.package_dfu(unsigned_main, PTAB, paths)
        head, _ = run_host(exe, env, "open", tf, "0:/unsigned_main.zip", pub_hex)
        assert int(head["rc"]) == -9, head

        try:
            package_dfu.package_dfu(tf/"unsigned_ftab.zip", PTAB, dict(paths,dfu=dfu_bin,ftab=ftab_bin))
            raise AssertionError("Packager accepted unsigned loader migration")
        except ValueError as err:
            assert "signed package" in str(err)

        # Signed 6-target package succeeds, stages cleanly, and orders ftab LAST (target=5)
        signed_all = tf / "signed_all.zip"
        package_dfu.package_dfu(
            signed_all, PTAB,
            {**paths, "dfu": dfu_bin, "ftab": ftab_bin},
            sign_key=priv_pem,
        )
        head, lines = run_host(exe, env, "open", tf, "0:/signed_all.zip", pub_hex)
        assert int(head["rc"]) == 0 and int(head["count"]) == 6, (head, lines)
        assert int(head["signed"]) == 1 and int(head["migrate"]) == 0, head
        assert "target=4" in lines[-2] and "target=5" in lines[-1], lines  # dfu then ftab LAST

        head, _ = run_host(exe, env, "prepare", tf, "0:/signed_all.zip", pub_hex)
        assert int(head["rc"]) == 0 and int(head["count"]) == 6, head
        assert (stage_dir / "DFU.BIN").read_bytes() == dfu_bin.read_bytes()
        assert (stage_dir / "FTAB.BIN").read_bytes() == ftab_bin.read_bytes()
        run_host(exe, env, "cleanup", tf, "0:/signed_all.zip")

        # Simulate a stripped signature even though the packager refuses this combination.
        with zipfile.ZipFile(signed_all) as src, zipfile.ZipFile(tf/"unsigned_ftab.zip","w") as dst:
            for name in src.namelist():
                if name not in ("manifest.json","manifest.sig"):
                    dst.writestr(name,src.read(name))
            obj=json.loads(src.read("manifest.json"))
            obj["format_version"]=1
            del obj["version_code"]
            dst.writestr("manifest.json",json.dumps(obj))
        for public in ("",pub_hex):
            head,_=run_host(exe,env,"open",tf,"0:/unsigned_ftab.zip",public)
            assert int(head["rc"])==-9,head

        # Exercise the release policy with a non-contiguous set of changed targets.
        from x7p_release import build_ota, signed_feed, previous_images, USB_NAMES, check
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
        from cryptography.exceptions import InvalidSignature
        key = Ed25519PrivateKey.from_private_bytes(seed)
        boot = bins / "bootloader.bin"
        boot.write_bytes(b"boot")
        source = dict(paths, dfu=dfu_bin, ftab=ftab_bin, bootloader=boot)
        base = {name:path.read_bytes() for name,path in source.items()}
        usb = work / "mogo-x7p-0.1.1-beta.4-usb.zip"
        with zipfile.ZipFile(usb, "w") as z:
            for name, target in USB_NAMES.items():
                z.writestr(Path(check.TARGETS[target]).name,base[name])
        wire = signed_feed(key,"0.1.1-beta.4",{},b"ota",usb.read_bytes(),"a"*40,"notes")
        feed = work/"update.json"
        feed.write_bytes(wire)
        assert previous_images(work,key.public_key(),10134)==base
        feed.write_bytes(wire.replace(b"notes",b"other"))
        try:
            previous_images(work,key.public_key(),10134)
            raise AssertionError("Accepted changed baseline feed")
        except InvalidSignature:
            pass
        feed.write_bytes(wire)
        usb.write_bytes(usb.read_bytes()+b"bad")
        try:
            previous_images(work,key.public_key(),10134)
            raise AssertionError("Accepted changed USB archive")
        except ValueError:
            pass
        full = tf / "public.zip"
        for field in ("dfu","ftab",None):
            previous = {**base,field:b"old"} if field else base
            sizes, compact = build_ota(full,source,previous,priv_pem,key,refresh_loader=not field)
            assert compact is None and list(sizes)==list(package_dfu.TARGETS)
            head, _ = run_host(exe,env,"prepare",tf,"0:/public.zip",pub_hex)
            assert int(head["rc"])==0 and int(head["count"])==6
        for wrong in ("bootloader","table","missing"):
            try:
                if wrong=="bootloader":
                    build_ota(full,source,dict(base,bootloader=b"old"),priv_pem,key)
                elif wrong=="table":
                    bad = bins/"bad.bin"
                    bad.write_bytes(table[:0x1000]+bytes(4))
                    build_ota(full,dict(source,ftab=bad),base,priv_pem,key)
                else:
                    package_dfu.package_dfu(full,PTAB,dict(paths,dfu=dfu_bin),sign_key=priv_pem)
                raise AssertionError(wrong)
            except ValueError:
                pass
        installed = tf/"installed"
        installed.mkdir()
        small = tf/"compact.zip"
        for mask in (1,3,5,7,9,11,13,15):
            previous = dict(base)
            omitted = []
            for i,n in enumerate(package_dfu.COMPANIONS,1):
                if mask & (1<<i):
                    previous[n]=b"old"
                else:
                    omitted.append(n)
                (installed/(n+".bin")).write_bytes(previous[n])
            sizes, compact = build_ota(full,source,previous,priv_pem,key)
            assert len(sizes)==4
            head,_=run_host(exe,env,"prepare",tf,"0:/public.zip",pub_hex)
            assert int(head["rc"])==0 and int(head["count"])==4
            if mask==15:
                assert compact is None
                continue
            assert compact["mask"]==mask
            expected = b"".join(base[n] for n in [*omitted,"dfu","ftab"])
            assert compact["base"]==hashlib.sha256(expected).hexdigest()
            small.write_bytes(full.read_bytes()[:compact["prefix"]]+bytes.fromhex(compact["tail"]))
            digest = hashlib.sha256(small.read_bytes()).hexdigest()
            assert compact["sha256"]==digest
            key.public_key().verify(bytes.fromhex(compact["sig"]),digest.encode())
            head,_=run_host(exe,env,"prepare",tf,"0:/compact.zip",pub_hex)
            assert int(head["rc"])==0 and int(head["count"])==bin(mask).count("1"),head
            for i,n in enumerate(("MAIN","RES","ACPU","WAVE")):
                assert (stage_dir/(n+".BIN")).exists()==bool(mask & (1<<i))
            (installed/(omitted[0]+".bin")).write_bytes(bytes(len(base[omitted[0]])))
            head,_=run_host(exe,env,"prepare",tf,"0:/compact.zip",pub_hex)
            assert int(head["rc"])==-5 and not list(stage_dir.glob("*.BIN")),head
        run_host(exe,env,"cleanup",tf,"0:/public.zip")
        print("PASS previous release authentication, paired migration, compact ZIP subsets and installed mismatches")

        # Re-sign fixture metadata to distinguish policy rejection from signature errors.
        with zipfile.ZipFile(signed_all) as zin:
            original=json.loads(zin.read("manifest.json"))
            assert package_dfu.offer_metadata(signed_all,original)["version_code"]==10029
            for code in (None,0,10027,10028,10030,0xffffffff):
                obj=original.copy()
                if code is None: del obj["version_code"]
                else: obj["version_code"]=code
                payload=json.dumps(obj,separators=(",",":")).encode()
                with zipfile.ZipFile(tf/"version.zip","w") as dst:
                    for name in zin.namelist():
                        if name not in ("manifest.json","manifest.sig"): dst.writestr(name,zin.read(name))
                    dst.writestr("manifest.json",payload)
                    dst.writestr("manifest.sig",package_dfu.ed25519_sign_seed(seed,payload))
                for action in ("open","prepare"):
                    head,_=run_host(exe,env,action,tf,"0:/version.zip",pub_hex)
                    assert int(head["rc"])==-10 and int(head["count"])==0,(code,head)
                    assert not list(stage_dir.glob("*.BIN"))
        for code in (10027,10028):
            older=main_image.copy()
            struct.pack_into("<4sII",older,0x22c,b"X7V1",code,code^0xffffffff)
            old_bin=bins/"old.bin"
            old_bin.write_bytes(older)
            package_dfu.package_dfu(tf/"old.zip",PTAB,{**paths,"main":old_bin},sign_key=priv_pem)
            for action in ("open","prepare"):
                head,_=run_host(exe,env,action,tf,"0:/old.zip",pub_hex)
                assert int(head["rc"])==-10 and not list(stage_dir.glob("*.BIN"))
        print("PASS signed X7P firmware version: missing, older, same, mismatched and reserved versions rejected")

        # Tampering 1 byte in manifest.json MUST fail Ed25519 signature verification (-9)
        tampered = tf / "tampered_sig.zip"
        write_mutated_zip(signed_all, tampered, mutate_manifest=lambda m: {**m, "layout": "tampered-layout"})
        head, _ = run_host(exe, env, "open", tf, "0:/tampered_sig.zip", pub_hex)
        assert int(head["rc"]) == -9, head

        foreign = tf / "signed_foreign.zip"
        with zipfile.ZipFile(signed_all) as zin, zipfile.ZipFile(foreign, "w") as zout:
            obj = json.loads(zin.read("manifest.json"))
            obj["layout"] = "mogo-x7p-dfu-v1"
            payload = json.dumps(obj, separators=(",", ":")).encode()
            for name in zin.namelist():
                if name not in ("manifest.json","manifest.sig"):
                    zout.writestr(name, zin.read(name))
            zout.writestr("manifest.json",payload)
            zout.writestr("manifest.sig",package_dfu.ed25519_sign_seed(seed,payload))
        head, _ = run_host(exe, env, "open", tf, "0:/signed_foreign.zip", pub_hex)
        assert int(head["rc"]) == -5, head

        # X7pro rejects even signed changes to the partition map.
        dyn_zip = tf / "signed_dyn.zip"
        with zipfile.ZipFile(signed_all, "r") as zin, zipfile.ZipFile(dyn_zip, "w", compression=zipfile.ZIP_DEFLATED) as zout:
            m_obj = json.loads(zin.read("manifest.json").decode("utf-8"))
            # Move resources to an unused sector within Flash2 that doesn't overlap anything
            m_obj["images"] = [img for img in m_obj["images"] if img["target"] in ("main", "ftab")]
            m_obj["images"][0]["address"] = 0x12030000

            m_bytes = json.dumps(m_obj, separators=(",", ":")).encode("utf-8")
            for info in zin.infolist():
                if info.filename in ("manifest.json", "manifest.sig"):
                    continue
                if info.filename in ("images/ER_IROM1.bin", "images/ftab.bin"):
                    zout.writestr(info.filename, zin.read(info.filename))
            zout.writestr("manifest.json", m_bytes)
            zout.writestr("manifest.sig", package_dfu.ed25519_sign_seed(seed, m_bytes))
        head, lines = run_host(exe, env, "open", tf, "0:/signed_dyn.zip", pub_hex)
        assert int(head["rc"]) == -6, (head, lines)
        print("PASS dfu_package Ed25519 signed 1-step DFU (dfu+ftab last, fixed address, tamper rejection)")


if __name__ == "__main__":
    main()
