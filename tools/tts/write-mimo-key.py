"""把用户授权的本机钥匙串条目复制到指定 TF 卡。/ Copy one Keychain entry to a selected TF volume."""
import hmac
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys

def volume(path):
    return plistlib.loads(subprocess.check_output(["/usr/sbin/diskutil","info","-plist",path],timeout=10))

def main():
    if len(sys.argv)!=2:
        sys.exit("请指定 TF 卡的挂载目录")
    root=Path(sys.argv[1]).resolve(strict=True)
    info=volume(root)
    if (root.parent!=Path("/Volumes") or info.get("MountPoint")!=str(root)
        or info.get("Internal",True) or info.get("BusProtocol")!="USB"
        or info.get("FilesystemType") not in ("msdos","exfat")):
        sys.exit("目标必须是已挂载的外置 USB FAT 卡")
    # 保持目录句柄，防止等待解锁时挂载点被换卡。/ Pin the volume while waiting for Keychain.
    directory=os.open(root,os.O_RDONLY|os.O_DIRECTORY)
    try:
        name="mimo.key"
        if os.path.lexists(root/name):
            sys.exit("已有 mimo.key，未覆盖")
        key=subprocess.run(["/usr/bin/security","find-generic-password","-s","mogo-e4p.mimo-tts",
                            "-a","MIMO_API_KEY","-w"],capture_output=True,timeout=180,check=True).stdout.strip()
        if not re.fullmatch(rb"sk-[A-Za-z0-9._-]{8,240}",key):
            sys.exit("密钥格式无效")
        if volume(root)["DeviceIdentifier"]!=info["DeviceIdentifier"]:
            sys.exit("TF 卡已变更")
        fd=os.open(name,os.O_CREAT|os.O_EXCL|os.O_WRONLY|os.O_NOFOLLOW,0o600,dir_fd=directory)
        with os.fdopen(fd,"wb") as f:
            f.write(key)
            f.flush()
            os.fsync(f.fileno())
        with os.fdopen(os.open(name,os.O_RDONLY|os.O_NOFOLLOW,dir_fd=directory),"rb") as f:
            if not hmac.compare_digest(key,f.read(257)):
                sys.exit("TF 卡回读不符")
        print("mimo.key 写入及回读核对成功")
    finally:
        os.close(directory)

if __name__=="__main__":
    main()
