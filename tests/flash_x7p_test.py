"""Exercise main-only flashing without opening a serial port or running sftool."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import flash_x7p as flash
from package_dfu import VERSION_TAG


def package(path, change="", label=b"updated"):
    images = {"main:2": b"font", "acpu": b"acpu", "wave_table": b"wave",
              "dfu": b"loader", "bootloader": b"boot", "ftab": b"table"}
    words = [n for k in ("main:2", "acpu", "wave_table")
             for n in (len(images[k]), zlib.crc32(images[k]))]
    main = (bytes(flash.BINDING_OFFSET) + flash.BINDING.pack(flash.LAYOUT.encode(), *words)
            + VERSION_TAG.pack(b"X7V1", 10109, 10109 ^ 0xffffffff) + label)
    images[flash.MAIN] = main
    addresses = (0x12620000, 0x12A36000, 0x12B20000, 0x12FC0000, 0x12010000, 0x12000000, 0x12020000)
    rows = []
    if change in ("dfu", "acpu"):
        images[change] += b"changed"
    with zipfile.ZipFile(path, "w") as z:
        for (key, data), address in zip(images.items(), addresses):
            name = Path(flash.TARGETS[key]).name
            z.writestr(name, data)
            rows.append(dict(target=key, file=name, address=hex(address), bytes=len(data), sha256=flash.sha(data)))
        if change == "address":
            rows[-1]["address"] = "0x12000000"
        if change == "digest":
            rows[-1]["sha256"] = "0"*64
        z.writestr("inventory.json", json.dumps(dict(board=flash.BOARD, product="mogo-x7p",
                    layout=flash.LAYOUT, version="0.1.1-alpha.9", images=rows)))
    return main


class QuickFlash(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        d = Path(work.name)
        self.bundle = d/"new firmware.zip"
        self.main = package(self.bundle)
        self.base = d/"old.zip"
        package(self.base, label=b"old")
        cfg = d/"local.json"
        cfg.write_text(json.dumps(dict(port="/dev/null", bundle=str(self.bundle),
                                       companions=flash.load_bundle(self.base)[1])))
        self.args = argparse.Namespace(bundle=None, port=None, base=None, baud=1000000, dry_run=False)
        for mock in (patch.object(flash, "CONFIG", cfg), patch.object(flash, "SDK_TOOL", self.base),
                     patch.object(flash.subprocess, "run")):
            self.run_tool = mock.start()
            self.addCleanup(mock.stop)

    def test_single_write(self):
        def validate(cmd, cwd, check):
            self.assertTrue(check)
            self.assertEqual(cmd[1:], ["-c", "SF32LB57", "-m", "nor", "-p", "/dev/null",
                             "-b", "1000000", "--after", "soft_reset", "write_flash",
                             "--verify", "main.bin@0x12020000"])
            self.assertEqual((Path(cwd)/"main.bin").read_bytes(), self.main)
        self.run_tool.side_effect = validate
        flash.flash(self.args)
        self.run_tool.assert_called_once()
        self.assertFalse(Path(self.run_tool.call_args.kwargs["cwd"]).exists())

    def test_stop_before_serial(self):
        self.args.dry_run = True
        flash.flash(self.args)
        self.args.dry_run = False
        self.args.port = "/dev/other"
        with self.assertRaises(ValueError):
            flash.flash(self.args)
        self.args.port = None
        for change in ("dfu", "acpu", "address", "digest"):
            package(self.bundle, change)
            with self.subTest(change=change), self.assertRaises(ValueError):
                flash.flash(self.args)
        self.run_tool.assert_not_called()

    def test_no_retry_or_fallback(self):
        self.args.base = self.base
        self.run_tool.side_effect = subprocess.CalledProcessError(1, "sftool")
        with self.assertRaises(subprocess.CalledProcessError):
            flash.flash(self.args)
        self.run_tool.assert_called_once()
        self.assertFalse(Path(self.run_tool.call_args.kwargs["cwd"]).exists())


if __name__ == "__main__":
    unittest.main()
