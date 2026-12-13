"""Workspace-local RV64 cross-toolchain for controlled freestanding tests."""

import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parent.parent
TOOL_DIR = ROOT / "build-tools"
GCC = Path(os.environ.get("RISCV_GCC", TOOL_DIR / "cross/usr/bin/riscv64-linux-gnu-gcc-13")).resolve()
BINUTILS = Path(os.environ.get("RISCV_BINUTILS", TOOL_DIR / "binutils/usr/bin")).resolve()
LOCAL_LIBS = TOOL_DIR / "binutils/usr/lib/x86_64-linux-gnu"


def tool(command, *args):
    env = dict(os.environ, LC_ALL="C")
    if LOCAL_LIBS.is_dir():
        env["LD_LIBRARY_PATH"] = str(LOCAL_LIBS) + (
            ":" + env["LD_LIBRARY_PATH"] if env.get("LD_LIBRARY_PATH") else ""
        )
    return subprocess.run([command, *args], check=True, timeout=30, env=env, capture_output=True)


def assemble(source, output, isa="rv64im"):
    tool(BINUTILS / "riscv64-linux-gnu-as", f"-march={isa}", "-mabi=lp64", "-mno-relax",
         "-o", output, source)


def link(objects, output, *args):
    tool(BINUTILS / "riscv64-linux-gnu-ld", "-m", "elf64lriscv", "-static", "--no-relax",
         *args, "-o", output, *objects)
