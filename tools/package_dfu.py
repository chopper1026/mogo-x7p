# SPDX-License-Identifier: Apache-2.0
"""Build a TF-card DFU ZIP from selected SF32LB57 EPD firmware images."""

import argparse
import base64
import hashlib
import json
import os
import struct
from pathlib import Path
import tempfile
import zipfile
import zlib

BOARD = "sf32lb57-epd-gyd7n6"
LAYOUT = "mogo-x7p-dfu-v2"
PAIR_VERSION = 1
ROOT = Path(__file__).resolve().parents[1]
BOARD_PROJECT = ROOT / "project" / f"{BOARD}_hcpu"
DEFAULT_BUILD = BOARD_PROJECT.with_name(f"build_{BOARD_PROJECT.name}")
DEFAULT_WAVEFORM = ROOT / "src/boards/epd_e0470a03_57x/waveform/epd_waveform.bin"
ERASE_SIZE = 4096
ZIP_LIMIT = 16 * 1024 * 1024

# The insertion order is also the Flash write order (dfu then ftab ALWAYS last).
TARGETS = {
    "main": ("HCPU_FLASH_CODE", "ER_IROM1.bin", "main.bin/ER_IROM1.bin"),
    "resources": ("BUILTIN_RESOURCE", "ER_IROM2.bin", "main.bin/ER_IROM2.bin"),
    "acpu": ("DFU_ACPU_FLASH", "acpu.bin", "acpu/acpu.bin"),
    "waveform": ("CUSTOM_EPD_WAVE_TABLE", "waveform.bin", DEFAULT_WAVEFORM),
    "dfu": ("DFU_LOADER", "dfu.bin", "dfu/dfu.bin"),
    "ftab": (None, "ftab.bin", "ftab/ftab.bin"),
}
FTAB_ADDRESS = 0x12000000
FTAB_CAPACITY = 0x00008000


def ptab_number(value):
    if isinstance(value, str):
        return int(value, 0)
    if type(value) is int:
        return value
    raise ValueError(f"Invalid partition number {value!r}")


def read_targets(ptab):
    regions = json.loads(ptab.read_text(encoding="utf-8"))
    if (not isinstance(regions, list) or {"version": "2"} not in regions
            or any(not isinstance(bank, dict) for bank in regions)):
        raise ValueError("Expected a version 2 partition table")
    flash, = [bank for bank in regions if bank.get("mem") == "flash2"]
    base = ptab_number(flash["base"])
    partitions = {}
    for target, (tag, _, _) in TARGETS.items():
        if tag is None:
            # Flash table lives at flash2 base (0x12000000, 32 KiB as defined by SDK FLASH_TABLE_SIZE).
            address, size = base, FTAB_CAPACITY
        else:
            matching = [region for region in flash["regions"] if tag in region.get("tags", [])]
            if len(matching) != 1:
                raise ValueError(f"Expected one flash2 partition tagged {tag}")
            offset = ptab_number(matching[0]["offset"])
            size = ptab_number(matching[0]["max_size"])
            if target == "dfu":
                # Reserve the final two 4 KiB sectors for DFU state/request journals.
                size -= 2 * ERASE_SIZE
            address = base + offset
            if (base < 0 or offset < 0 or size <= 0 or address + size > 2**32
                    or address % ERASE_SIZE or size % ERASE_SIZE):
                raise ValueError(f"Invalid erase-aligned partition for {target}")
        for prior_address, prior_size in partitions.values():
            if address < prior_address + prior_size and prior_address < address + size:
                raise ValueError(f"Overlapping partition for {target}")
        partitions[target] = (address, size)
    # A well-formed factory table is still unsafe with the X7P v2 identity.
    if partitions != {
        "main": (0x12020000, 0x600000), "resources": (0x12620000, 0x416000),
        "acpu": (0x12A36000, 0xE6000), "waveform": (0x12B20000, 0x40000),
        "dfu": (0x12FC0000, 0x3E000), "ftab": (FTAB_ADDRESS, FTAB_CAPACITY),
    }:
        raise ValueError(f"Partition map does not match {LAYOUT}")
    return partitions


COMPANIONS = ("resources", "acpu", "waveform")
BINDING_OFFSET = 0x204
BINDING = struct.Struct("<16s6I")
VERSION_TAG = struct.Struct("<4sII")


def image_version(data):
    """Use the actual linked HCPU descriptor, even for an out-of-tree build."""
    offset = BINDING_OFFSET + BINDING.size
    if len(data) >= offset + VERSION_TAG.size:
        tag, code, inverse = VERSION_TAG.unpack_from(data, offset)
        if tag == b"X7V1" and 0 < code < 0xffffffff and inverse == code ^ 0xffffffff:
            return code
    raise ValueError("Missing or invalid X7P firmware version descriptor")


def image_words(build, *, bootstrap=False):
    words = []
    for name in COMPANIONS:
        path = build / TARGETS[name][2]
        if bootstrap and not path.is_file():
            words.extend((0, 0))
        else:
            data = path.read_bytes()
            words.extend((len(data), zlib.crc32(data)))
    return words


def binding_matches(build):
    with (build / TARGETS["main"][2]).open("rb") as stream:
        stream.seek(BINDING_OFFSET)
        return stream.read(BINDING.size) == BINDING.pack(LAYOUT.encode(), *image_words(build))


def check_identity(target, data):
    """Catch accidentally mixed builds before applying a new manifest."""
    if target in ("main", "dfu") and LAYOUT.encode() + b"\0" not in data:
        raise ValueError(f"{target} lacks {LAYOUT} layout marker")
    if target == "dfu" and any(k not in data for k in (b"pair_version\0", b"version_code\0")):
        raise ValueError("DFU loader lacks X7P companion or version checks")
    if target == "main" and (len(data) < BINDING_OFFSET + BINDING.size or
                              BINDING.unpack_from(data, BINDING_OFFSET)[0] != LAYOUT.encode() + b"\0"):
        raise ValueError("Missing X7P companion descriptors")
    if target == "ftab":
        for offset in (0x44, 0x84):
            if data[offset:offset+12] != struct.pack("<3I", 0x12020000, 0x600000, 0x12020000):
                raise ValueError(f"ftab HCPU descriptor does not match {LAYOUT}")


def add_image(archive, target, path, partition, expected):
    address, capacity = partition
    name = f"images/{TARGETS[target][1]}"
    with path.open("rb") as source:
        initial = os.fstat(source.fileno())
        if not 0 < initial.st_size <= min(capacity, ZIP_LIMIT):
            raise ValueError(f"{target} image has {initial.st_size} bytes; capacity is {capacity}")
        data = source.read(initial.st_size)
        if len(data) != initial.st_size:
            raise ValueError(f"Image changed while packaging: {path}")
        check_identity(target, data)
        if target == "main":
            expected["version_code"] = image_version(data)
            words = BINDING.unpack_from(data, BINDING_OFFSET)[1:]
            expected.update(zip(COMPANIONS, zip(words[::2], words[1::2])))
        elif target in COMPANIONS and expected.get(target) != (len(data), zlib.crc32(data)):
            raise ValueError(f"{target} does not match the HCPU companion descriptor")
        # Identical local records let the signed compact ZIP reuse the full ZIP prefix.
        archive.writestr(zipfile.ZipInfo(name), data, compress_type=archive.compression)
        if source.read(1) or os.fstat(source.fileno()).st_mtime_ns != initial.st_mtime_ns:
            raise ValueError(f"Image changed while packaging: {path}")

    info = archive.getinfo(name)
    return {"target": target, "file": name, "address": address,
            "size": info.file_size, "crc32": info.CRC}


_ED25519_P = (1 << 255) - 19
_ED25519_L = (1 << 252) + 27742317777372353535851937790883648493
_ED25519_D = (-121665 * pow(121666, -1, _ED25519_P)) % _ED25519_P
_ED25519_GY = (4 * pow(5, -1, _ED25519_P)) % _ED25519_P
_ED25519_GX = 15112221349535400772501151409588531511454012693041857206046113283949847762202
_ED25519_B = (_ED25519_GX, _ED25519_GY, 1, (_ED25519_GX * _ED25519_GY) % _ED25519_P)
_ED25519_PKCS8_PREFIX = bytes.fromhex("302e020100300506032b657004220420")


def _ed_add(p1, p2):
    x1, y1, z1, t1 = p1
    x2, y2, z2, t2 = p2
    p = _ED25519_P
    a = ((y1 - x1) * (y2 - x2)) % p
    b = ((y1 + x1) * (y2 + x2)) % p
    c = (2 * t1 * t2 * _ED25519_D) % p
    d = (2 * z1 * z2) % p
    e, f, g, h = (b - a) % p, (d - c) % p, (d + c) % p, (b + a) % p
    return ((e * f) % p, (g * h) % p, (f * g) % p, (e * h) % p)


def _ed_scalarmult(point, scalar):
    acc = (0, 1, 1, 0)
    cur = point
    while scalar > 0:
        if scalar & 1:
            acc = _ed_add(acc, cur)
        cur = _ed_add(cur, cur)
        scalar >>= 1
    return acc


def _ed_encode_point(point):
    x, y, z, _ = point
    inv_z = pow(z, -1, _ED25519_P)
    x = (x * inv_z) % _ED25519_P
    y = (y * inv_z) % _ED25519_P
    out = bytearray(y.to_bytes(32, "little"))
    out[31] |= (x & 1) << 7
    return bytes(out)


def _ed_clamp(digest_first_32: bytes) -> int:
    a = bytearray(digest_first_32)
    a[0] &= 248
    a[31] = (a[31] & 63) | 64
    return int.from_bytes(a, "little")


def ed25519_public_key(seed: bytes) -> bytes:
    if len(seed) != 32:
        raise ValueError("Ed25519 seed must be 32 bytes")
    h = hashlib.sha512(seed).digest()
    return _ed_encode_point(_ed_scalarmult(_ED25519_B, _ed_clamp(h[:32])))


def ed25519_sign_seed(seed: bytes, message: bytes) -> bytes:
    if len(seed) != 32:
        raise ValueError("Ed25519 seed must be 32 bytes")
    h = hashlib.sha512(seed).digest()
    a = _ed_clamp(h[:32])
    pub = _ed_encode_point(_ed_scalarmult(_ED25519_B, a))
    r = int.from_bytes(hashlib.sha512(h[32:] + message).digest(), "little") % _ED25519_L
    r_enc = _ed_encode_point(_ed_scalarmult(_ED25519_B, r))
    k = int.from_bytes(hashlib.sha512(r_enc + pub + message).digest(), "little") % _ED25519_L
    s = (r + k * a) % _ED25519_L
    return r_enc + s.to_bytes(32, "little")


def ed25519_encode_pkcs8_pem(seed: bytes) -> bytes:
    if len(seed) != 32:
        raise ValueError("Ed25519 seed must be 32 bytes")
    b64 = base64.b64encode(_ED25519_PKCS8_PREFIX + seed).decode("ascii")
    return f"-----BEGIN PRIVATE KEY-----\n{b64}\n-----END PRIVATE KEY-----\n".encode("ascii")


def _ed25519_seed_from_pem(pem_bytes: bytes) -> bytes:
    lines = [ln.strip() for ln in pem_bytes.decode("ascii").splitlines()
             if ln.strip() and not ln.strip().startswith("-----")]
    der = base64.b64decode("".join(lines))
    if len(der) == 48 and der[:16] == _ED25519_PKCS8_PREFIX:
        return der[16:]
    # Support PKCS#8 v2 PEMs carrying an optional publicKey field after the 32-byte seed.
    marker = bytes.fromhex("06032b657004220420")
    pos = der.find(marker)
    if pos != -1 and pos + len(marker) + 32 <= len(der):
        return der[pos + len(marker):pos + len(marker) + 32]
    raise ValueError("sign-key must be an unencrypted Ed25519 PKCS#8 private key PEM")


def sign_ed25519(priv_pem_path: Path, message: bytes) -> bytes:
    pem_bytes = priv_pem_path.read_bytes()
    try:
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
        from cryptography.hazmat.primitives.serialization import load_pem_private_key
    except ImportError:
        return ed25519_sign_seed(_ed25519_seed_from_pem(pem_bytes), message)
    key = load_pem_private_key(pem_bytes, password=None)
    if not isinstance(key, Ed25519PrivateKey):
        raise ValueError("sign-key must be an Ed25519 private key PEM")
    return key.sign(message)


def package_dfu(output, ptab, images, *, store=False, sign_key=None, migrate_flash_config=False,
                partial=False, prefix=()):
    if not images or images.keys() - TARGETS.keys():
        raise ValueError("Select at least one supported upgrade target")
    if output.resolve() in {Path(p).resolve() for p in (ptab, sign_key, *images.values()) if p}:
        raise ValueError("The output path must differ from the partition table and inputs")

    classic = {"main", *COMPANIONS}
    if partial:
        if not sign_key or "main" not in images or not images.keys() < classic:
            raise ValueError("Compact DFU requires signed main and a strict subset of companions")
    elif not classic.issubset(images):
        raise ValueError("X7P requires main, resources, acpu and waveform together")
    partitions = read_targets(ptab)
    for name, path in images.items():
        if path.stat().st_size > partitions[name][1]:
            raise ValueError(f"{name} exceeds partition capacity")
    if ("dfu" in images) != ("ftab" in images):
        raise ValueError("DFU and ftab must be updated together")
    if "dfu" in images:
        if not sign_key:
            raise ValueError("DFU and ftab require a signed package")
        table = images["ftab"].read_bytes()
        if len(table) < 0x1004 or struct.unpack_from("<I", table, 0x1000)[0] != images["dfu"].stat().st_size:
            raise ValueError("ftab DFU length mismatch")
    order = [t for t in TARGETS if t in images]
    if prefix:
        if not set(prefix) <= images.keys() or "main" not in prefix or not set(prefix) <= classic:
            raise ValueError("Invalid compact prefix")
        order.sort(key=lambda t: t not in prefix)
    manifest = {"format_version": 3 if partial else 2 if sign_key else 1, "board": BOARD, "layout": LAYOUT,
                "pair_version": PAIR_VERSION}
    if migrate_flash_config:
        raise ValueError("X7P keeps its data volume and does not migrate factory service settings")
    compression = zipfile.ZIP_STORED if store else zipfile.ZIP_DEFLATED
    temp_path = None
    try:
        with tempfile.NamedTemporaryFile(dir=output.parent, prefix=f".{output.name}.",
                                         suffix=".tmp", delete=False) as temp:
            temp_path = Path(temp.name)
            with zipfile.ZipFile(temp, "w", compression=compression, allowZip64=False) as archive:
                expected = {}
                manifest["images"] = [
                    add_image(archive, target, images[target], partitions[target], expected)
                    for target in order
                ]
                # Keep unsigned development manifests readable by the alpha.4 loader.
                if sign_key is not None:
                    manifest["version_code"] = expected["version_code"]
                manifest_bytes = json.dumps(manifest, separators=(",", ":")).encode("utf-8")
                archive.writestr("manifest.json", manifest_bytes)
                if sign_key is not None:
                    sig = sign_ed25519(Path(sign_key), manifest_bytes)
                    archive.writestr("manifest.sig", sig)
            if temp.tell() > ZIP_LIMIT:
                raise ValueError(f"ZIP exceeds {ZIP_LIMIT} bytes")
        temp_path.replace(output)
    finally:
        if temp_path is not None:
            temp_path.unlink(missing_ok=True)
    return manifest


def offer_metadata(output, manifest):
    """Package facts only. The test service supplies release and delivery fields."""
    data = output.read_bytes()
    return {
        **({"version_code": manifest["version_code"]} if "version_code" in manifest else {}),
        "product": "mogo-x7p",
        "board": manifest["board"],
        "layout": manifest["layout"],
        "pair_version": manifest["pair_version"],
        "package_size": len(data),
        "package_sha256": hashlib.sha256(data).hexdigest(),
        "image_sizes": {i["target"]: i["size"] for i in manifest["images"]},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-o", "--output", type=Path, required=True, help="Output ZIP path")
    parser.add_argument("--offer-metadata", type=Path, help="Write package facts for the X7P test service")
    parser.add_argument("--ptab", type=Path, default=BOARD_PROJECT / "ptab.json",
                        help="Project partition table")
    parser.add_argument("--build-dir", type=Path, default=DEFAULT_BUILD,
                        help="Directory containing the main, resources and ACPU binaries")
    parser.add_argument("--store", action="store_true", help="Store entries without compression")
    parser.add_argument("--all", action="store_true", help="Include classic four targets (main/resources/acpu/waveform)")
    parser.add_argument("--sign-key", type=Path, default=None, help="Ed25519 private key PEM to sign manifest.json")
    for target, (_, filename, _) in TARGETS.items():
        parser.add_argument(f"--{target}", type=Path, metavar="BIN", nargs="?", const=True,
                            help=f"Include {filename}; omit BIN to use the project artifact")
    args = parser.parse_args()

    images = {}
    classic_targets = {"main", "resources", "acpu", "waveform"}
    for target, (_, _, default) in TARGETS.items():
        value = getattr(args, target)
        if value is True or (args.all and value is None and target in classic_targets):
            value = args.build_dir / default
        if value is not None:
            images[target] = value

    try:
        if args.offer_metadata:
            inputs = [args.output, args.ptab, args.sign_key, *images.values()]
            if args.offer_metadata.resolve() in {p.resolve() for p in inputs if p}:
                raise ValueError("Use a separate metadata path")
            if args.offer_metadata.exists():
                raise ValueError("Metadata output already exists")
        manifest = package_dfu(args.output, args.ptab, images, store=args.store,
                               sign_key=args.sign_key)
        if args.offer_metadata:
            with args.offer_metadata.open("x", encoding="utf-8") as stream:
                json.dump(offer_metadata(args.output, manifest), stream, indent=2)
                stream.write("\n")
    except (OSError, TypeError, ValueError, KeyError, zipfile.LargeZipFile) as exc:
        parser.error(str(exc))
    for image in manifest["images"]:
        print(f"{image['target']:9} 0x{image['address']:08X} {image['size']:8} bytes  "
              f"CRC32 {image['crc32']:08X}")
    print(args.output)


if __name__ == "__main__":
    main()
