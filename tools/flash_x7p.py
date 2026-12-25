#!/usr/bin/env python3
"""Fast, main-only updates for an already provisioned X7pro. No Flash backup."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile
import zlib

from check_x7p import BOARD, ROOT, TARGETS, sha
from package_dfu import BINDING, BINDING_OFFSET, LAYOUT, check_identity, image_version, read_targets
from version_info import parse_semver

CONFIG = ROOT / "outputs/x7p-lab/private/fast-flash.json"
SDK_TOOL = Path.home() / ".sifli/tools/sftool/0.2.5/sftool"
MAIN = "main:1"
ADDRESS = 0x12020000


def load_bundle(path):
    regions = read_targets(ROOT / "project" / BOARD / "ptab.json")
    regions[MAIN] = regions.pop("main")
    regions["main:2"] = regions.pop("resources")
    regions["wave_table"] = regions.pop("waveform")
    regions["bootloader"] = (0x12010000, 65536)
    images = {}
    with zipfile.ZipFile(path) as archive:
        if len(archive.namelist()) != 8 or archive.getinfo("inventory.json").file_size > 65536:
            raise ValueError("需要 X7P 七镜像工程包")
        info = json.loads(archive.read("inventory.json"))
        if (info["product"], info["board"], info["layout"]) != ("mogo-x7p", BOARD, LAYOUT):
            raise ValueError("机型或分区布局不匹配")
        for row in info["images"]:
            key = row["target"]
            name = Path(TARGETS[key]).name
            address, limit = regions[key]
            if (key in images or row["file"] != name or int(row["address"], 0) != address
                    or not 0 < archive.getinfo(name).file_size <= limit):
                raise ValueError(f"{key} 文件或分区不匹配")
            data = archive.read(name)
            if len(data) != row["bytes"] or sha(data) != row["sha256"]:
                raise ValueError(f"{key} 长度或 SHA-256 校验失败")
            images[key] = data
    if images.keys() != TARGETS.keys():
        raise ValueError("工程包缺少镜像")
    main = images.pop(MAIN)
    check_identity("main", main)
    words = [v for k in ("main:2", "acpu", "wave_table")
             for v in (len(images[k]), zlib.crc32(images[k]))]
    if BINDING.unpack_from(main, BINDING_OFFSET) != (LAYOUT.encode()+b"\0", *words):
        raise ValueError("主程序与资源、副核或波形不配套")
    if image_version(main) != parse_semver(info["version"])["version_code"]:
        raise ValueError("版本描述不匹配")
    return main, {key: sha(data) for key, data in images.items()}, info["version"]


def flash(args):
    cfg = json.loads(CONFIG.read_text()) if CONFIG.exists() else {}
    port = args.port or cfg.get("port")
    bundle = args.bundle or (ROOT / cfg["bundle"] if cfg.get("bundle") else None)
    if not bundle or not port:
        raise ValueError("请指定目标工程包、--port 串口和 --base 机内原版工程包")
    if args.port and port != cfg.get("port") and not args.base:
        raise ValueError("更换串口请用 --base 指定该机器已装的工程包")
    known = load_bundle(args.base)[1] if args.base else cfg["companions"]
    main, companions, version = load_bundle(bundle)
    if companions != known:
        raise ValueError("配套镜像变化，不能只刷主程序，请核对设备通道和工程包")
    if args.baud <= 0 or not port.startswith("/dev/"):
        raise ValueError("需要有效的串口路径和波特率")
    print(f"{bundle.name}  {version}  SHA-256 {sha(main)[:12]}", flush=True)
    print(f"{port}  {args.baud} baud  主程序 {len(main):,} B @ {ADDRESS:#x}  写后校验并重启", flush=True)
    if args.dry_run:
        print("预检通过，未打开串口")
        return
    if not Path(port).is_char_device():
        raise ValueError(f"未找到串口 {port}，请检查 USB 连接")
    tool = str(SDK_TOOL) if SDK_TOOL.is_file() else shutil.which("sftool")
    if not tool:
        raise ValueError("未找到 SiFli SDK 的 sftool")
    started = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="x7p-flash-") as work:
        # Use the exact bytes checked above. Never pass a ZIP-supplied path or address.
        Path(work, "main.bin").write_bytes(main)
        subprocess.run([tool, "-c", "SF32LB57", "-m", "nor", "-p", port, "-b", str(args.baud),
                        "--after", "soft_reset", "write_flash", "--verify",
                        f"main.bin@{ADDRESS:#x}"], cwd=work, check=True)
    print(f"主程序写入校验完成，用时 {time.monotonic()-started:.1f} 秒")


def main():
    parser = argparse.ArgumentParser(description="X7pro 同通道快速刷主程序，不备份 Flash。无参数时使用本机配置。")
    parser.add_argument("bundle", nargs="?", type=Path, help="目标七镜像工程包 ZIP")
    parser.add_argument("--base", type=Path, help="该机已装的七镜像工程包 ZIP，供本地比对")
    parser.add_argument("-p", "--port", help="USB 串口，例如 /dev/cu.usbmodem…")
    parser.add_argument("-b", "--baud", type=int, default=1000000, help="串口波特率，默认 1000000")
    parser.add_argument("--dry-run", action="store_true", help="只在本机检查工程包，不打开串口")
    try:
        flash(parser.parse_args())
    except subprocess.CalledProcessError as exc:
        sys.exit(f"sftool 退出码 {exc.returncode}，写入可能不完整。请保持供电，检查连接后重试。")
    except (OSError, ValueError, KeyError, TypeError, zipfile.BadZipFile, RuntimeError) as exc:
        sys.exit(f"快速刷机停止，{exc}")


if __name__ == "__main__":
    main()
