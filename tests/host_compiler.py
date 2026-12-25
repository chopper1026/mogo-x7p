"""SiFli host-test compiler selection for Windows, Linux and macOS."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True


def compiler_environment(requested):
    env = os.environ.copy()
    if os.name != "nt":
        env.setdefault("ASAN_OPTIONS", "detect_leaks=1:halt_on_error=1")
        env.setdefault("UBSAN_OPTIONS", "print_stacktrace=1:halt_on_error=1")
    if requested and Path(requested).stem.lower() != "cl":
        return requested, env
    compiler = shutil.which(requested or "cl")
    if compiler:
        return compiler, env
    if os.name == "nt":
        vswhere = Path(os.environ.get("ProgramFiles(x86)", "C:/Program Files (x86)")) / (
            "Microsoft Visual Studio/Installer/vswhere.exe"
        )
        if vswhere.is_file():
            install = subprocess.check_output(
                [str(vswhere), "-latest", "-products", "*", "-requires",
                 "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
                text=True, timeout=30,
            ).strip()
            vcvars = Path(install) / "VC/Auxiliary/Build/vcvars64.bat"
            if install and vcvars.is_file():
                output = subprocess.check_output(
                    f'cmd.exe /d /s /c ""{vcvars}" >nul && set"',
                    text=True, errors="replace", timeout=30,
                )
                for line in output.splitlines():
                    key, sep, value = line.partition("=")
                    if sep and key:
                        env[key.upper()] = value
                compiler = shutil.which("cl", path=env.get("PATH"))
                if compiler:
                    return compiler, env
    if requested:
        raise SystemExit(f"Cannot find compiler: {requested}")
    for name in ("cc", "clang", "gcc"):
        compiler = shutil.which(name)
        if compiler:
            return compiler, env
    raise SystemExit("Set CC, use --cc, or install an MSVC C toolchain.")
