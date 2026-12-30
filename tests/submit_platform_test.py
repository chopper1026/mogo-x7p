"""Offline only. Use ephemeral keys and a mock HTTPS connection."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import sys

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import submit_platform as platform


class SubmissionTest(unittest.TestCase):
    def test_draft_and_conflicts(self):
        key = Ed25519PrivateKey.generate()
        with tempfile.TemporaryDirectory() as tmp, patch.object(platform, "VERIFY_KEY", key.public_key().public_bytes_raw()):
            folder = Path(tmp)
            ota = folder / "10135.zip"
            ota.write_bytes(b"ota")
            (folder / "mogo-x7p-0.1.1-beta.6-usb.zip").write_bytes(b"usb")
            digest = hashlib.sha256(b"ota").hexdigest()
            offer = dict(product="mogo-x7p", board="sf32lb57-epd-gyd7n6", layout="mogo-x7p-dfu-v2",
                         version_name="0.1.1-beta.6", pair_version=1, version_code=10135, release_id=10135,
                         source="a" * 40, changelog="Test", package_sha256=digest,
                         usb_sha256=hashlib.sha256(b"usb").hexdigest(), package_sig=key.sign(digest.encode()).hex())
            raw = json.dumps(dict(ota=offer)).encode()
            feed = folder / "update.json"
            wire = b'{"signed":' + raw + b',"signature":"' + key.sign(raw).hex().encode() + b'"}'
            feed.write_bytes(wire)
            meta, files = platform.prepare(folder, "34")
            self.assertEqual(files["x7p-feed"], wire)
            with patch.object(platform.http.client, "HTTPSConnection") as client, patch.dict(
                    platform.os.environ, {"MOGO_SUBMIT_TOKEN": "fixture"}):
                response = client.return_value.getresponse.return_value
                response.status = 200
                response.read.return_value = b'{"id":12,"status":"DRAFT","reused":false}'
                platform.submit(meta, files)
                method, path, body, headers = client.return_value.request.call_args.args
                self.assertEqual((method, path), ("POST", "/api/v2/integrations/firmware/submissions"))
                self.assertEqual(headers["X-Mogo-Device"], "mogo-x7p")
                self.assertIn(wire, body)
                self.assertNotIn(b"fixture", body)
            ota.write_bytes(b"other")
            with self.assertRaises(ValueError):
                platform.prepare(folder, "34")
            feed.write_bytes(wire.replace(b"Test", b"Fake"))
            with self.assertRaises(InvalidSignature):
                platform.prepare(folder, "34")


if __name__ == "__main__":
    unittest.main()
