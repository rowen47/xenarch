"""Build shared freestanding workloads and compare native and reference outcomes."""

import os
from pathlib import Path
import subprocess
import sys

from freestanding import build_guest, expected_digest
from guest_toolchain import ROOT
from qemu_gdb import AARCH64_CPU, AARCH64_SHA256, verify_reference


def build_arm(directory, program):
    directory.mkdir(parents=True, exist_ok=True)
    root = ROOT / "build-tools/arm/usr"
    bin_dir = Path(os.environ.get("AARCH64_BINUTILS", root / "bin")).resolve()
    gcc = Path(os.environ.get("AARCH64_GCC", root / "bin/aarch64-linux-gnu-gcc-13")).resolve()
    source = ROOT / "tests/c_guest"
    env = dict(os.environ)
    lib = root / "lib/x86_64-linux-gnu"
    if lib.is_dir():
        env["LD_LIBRARY_PATH"] = str(lib) + (":" + env["LD_LIBRARY_PATH"] if env.get("LD_LIBRARY_PATH") else "")

    def run(tool, *args):
        subprocess.run([tool, *args], env=env, check=True, timeout=30)

    assembly = directory / f"{program}.s"
    code, start = directory / f"{program}.o", directory / "start.o"
    fixture = directory / f"{program}.elf"
    run(gcc, "-std=c11", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
        "-fno-pie", "-fno-pic", "-mgeneral-regs-only", "-mstrict-align", "-march=armv8-a",
        "-S", "-o", assembly, source / f"{program}.c")
    run(bin_dir / "aarch64-linux-gnu-as", "-march=armv8-a", "-o", code, assembly)
    run(bin_dir / "aarch64-linux-gnu-as", "-march=armv8-a", "-o", start, source / "start-aarch64.S")
    run(bin_dir / "aarch64-linux-gnu-ld", "-static", "-o", fixture, start, code)
    return fixture


def kernel_oracle():
    seed = 0x5a17e321
    mask = (1 << 64) - 1
    prime = 1099511628211
    for round_index in range(8):
        values = []
        for _ in range(256):
            seed = (1664525 * seed + 1013904223) & 0xffffffff
            values.append(seed)
        values.sort()
        if round_index == 0:
            rows = [values[i:i + 16] for i in range(0, len(values), 16)]
            product = [[sum((a & 255) * (b >> 24) for a, b in zip(row, other, strict=True))
                        for other in rows] for row in rows]
        seed ^= product[round_index][round_index]
    while len(values) > 1:
        values = [((values[i] * prime) & mask) ^ values[i + 1] for i in range(0, len(values), 2)]
    digest = values[0]
    for row in product:
        for value in row:
            digest = ((digest ^ value) * prime) & mask
    return f"{digest:016x}\n".encode()


def verify(executable, rv_reference, arm_reference, directory):
    verify_reference(rv_reference)
    verify_reference(arm_reference, AARCH64_SHA256)
    for program, expected in (("paths", expected_digest()), ("kernels", kernel_oracle())):
        for name, fixture, reference in (
            ("RV64IMC", build_guest(directory / "rv64imc", "rv64imc", program), [rv_reference, "-cpu", "rv64,c=true"]),
            ("AArch64", build_arm(directory / "aarch64", program), [arm_reference, "-cpu", AARCH64_CPU]),
        ):
            qemu = subprocess.run([*reference, fixture], check=True, capture_output=True, timeout=30)
            assert (qemu.stdout, qemu.stderr) == (expected, b""), qemu
            retirements = set()
            for backend in ("interpreter", "blocks", "native", "adaptive"):
                result = subprocess.run([executable, "--backend", backend, "--stats",
                                         "--max-instructions", "100000000", fixture],
                                        check=True, capture_output=True, timeout=30)
                assert result.stdout == expected, result
                stats = {key: int(value) for key, value in
                         (line.split("=") for line in result.stderr.decode().splitlines())}
                retirements.add(stats["retired"])
                if backend == "native":
                    assert stats["native-retired"] > 0 and stats["native-memory-retired"] > 0, stats
                    print(f"{program} {name} digest={expected.decode().strip()} {stats}")
            assert len(retirements) == 1, retirements


if __name__ == "__main__":
    verify(*(Path(argument).resolve() for argument in sys.argv[1:]))
