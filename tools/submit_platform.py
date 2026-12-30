"""Check an existing signed release. Only --submit creates an unapproved website draft."""
import argparse
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import uuid
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey

VERIFY_KEY = bytes.fromhex("207b9d5dd142ddf6ee31c9863dd32596a74473e90682cd833ab22bedd94a4f8d")


def prepare(folder, run):
    feed = (folder / "update.json").read_bytes()
    wire = re.fullmatch(rb'\{"signed":(\{.+\}),"signature":"([0-9a-f]{128})"\}\r?\n?', feed)
    if not wire or len(feed) > 8192:
        raise ValueError("Invalid signed manifest")
    key = Ed25519PublicKey.from_public_bytes(VERIFY_KEY)
    key.verify(bytes.fromhex(wire[2].decode()), wire[1])
    offer = json.loads(wire[1])["ota"]
    key.verify(bytes.fromhex(offer["package_sig"]), offer["package_sha256"].encode())
    version = offer["version_name"]
    code = str(offer["release_id"])
    if (offer["product"] != "mogo-x7p" or offer["board"] != "sf32lb57-epd-gyd7n6"
            or offer["layout"] != "mogo-x7p-dfu-v2" or offer["pair_version"] != 1
            or offer["version_code"] != offer["release_id"] or not re.fullmatch(r"[0-9]+[.][0-9]+[.][0-9]+-beta[.][0-9]+", version)
            or not code.isdecimal() or not re.fullmatch("[0-9a-f]{40}", offer["source"])
            or not re.fullmatch("[0-9]{1,30}", run)):
        raise ValueError("Invalid product, version, source or run ID")
    files = {"x7p-feed": feed, "x7p-usb": (folder / f"mogo-x7p-{version}-usb.zip").read_bytes(),
             "x7p-ota": (folder / f"{code}.zip").read_bytes()}
    hashes = {name: hashlib.sha256(data).hexdigest() for name, data in files.items()}
    if hashes["x7p-usb"] != offer["usb_sha256"] or hashes["x7p-ota"] != offer["package_sha256"]:
        raise ValueError("Archive digest mismatch")
    return dict(device="mogo-x7p", version=version, channel="beta", repository="chopper1026/mogo-x7p",
                tag="v" + version, commit=offer["source"], runId=run,
                releaseNotes=offer["changelog"], sha256=hashes), files


def submit(meta, files):
    boundary = uuid.uuid4().hex
    body = bytearray()
    for role, data in {"metadata": json.dumps(meta).encode(), **files}.items():
        mime = "application/json" if role == "metadata" else "application/octet-stream"
        body.extend((f'--{boundary}\\r\\nContent-Disposition: form-data; name="{role}"; filename="{role}"\\r\\n'
                     f'Content-Type: {mime}\\r\\n\\r\\n').encode())
        body.extend(data + b"\\r\\n")
    body.extend(f"--{boundary}--\\r\\n".encode())
    conn = http.client.HTTPSConnection("mogo.mantake.shop", timeout=90)
    try:
        conn.request("POST", "/api/v2/integrations/firmware/submissions", body, {
            "Authorization": "Bearer " + os.environ["MOGO_SUBMIT_TOKEN"],
            "X-Mogo-Device": meta["device"], "Content-Type": "multipart/form-data; boundary=" + boundary})
        response = conn.getresponse()
        if response.status != 200:
            raise RuntimeError(f"Submission HTTP {response.status}. Check the draft before retrying.")
        result = json.loads(response.read(4096))
        if result.get("status") != "DRAFT":
            raise ValueError("Unexpected draft status")
        print("DRAFT", int(result["id"]), "reused", bool(result["reused"]))
    finally:
        conn.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--run-id", required=True)
    parser.add_argument("--submit", action="store_true")
    args = parser.parse_args()
    metadata, parts = prepare(args.folder, args.run_id)
    print(json.dumps(metadata, ensure_ascii=False))
    if args.submit:
        submit(metadata, parts)
