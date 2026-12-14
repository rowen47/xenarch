"""Compare complete reservation sequences outside QEMU debugger single-step."""

from pathlib import Path
import struct
import subprocess
import sys

from aarch64_fixtures import Case, add, end, mem, mov, setup, write
from fixtures import DATA, addi, elf, lui, register, store, terminate, write as rv_write
from qemu_gdb import AARCH64_CPU, AARCH64_SHA256, CPU, verify_reference


def riscv():
    def op(function, width, rd, addr, src=0):
        return register(0x2f, rd, width, addr, src, (function << 2) | 3)

    words = [lui(31, DATA), addi(4, 31, 0), addi(7, 0, 77),
             op(2, 2, 5, 4), addi(11, 5, 0), op(3, 2, 6, 4, 7), op(3, 2, 8, 4, 7),
             addi(4, 31, 8), op(2, 3, 0, 4), op(3, 3, 9, 4, 7),
             op(2, 3, 5, 4), addi(4, 4, 8), op(3, 3, 10, 4, 7)]
    for i, reg in enumerate((6, 8, 9, 10, 5, 11)):
        words.append(store(3, reg, 31, 16 + i * 8))
    expected = struct.pack("<8Q", 77, 77, 0, 1, 0, 1, 77, 0xffffffff80000000)
    return elf(words + rv_write(1, len(expected), 31) + terminate(0),
               struct.pack("<Q", 0x80000000) + bytes(504)), expected


def arm():
    words = setup() + [
        mov(4, 0x1234), 0x885fff85, 0x8806ff84, 0x8808ff84,
        add(9, 28, 8), 0xc85f7d25, 0xc8077d24, add(10, 7, 0),
        mov(4, 0x4567), 0xc85f7d25, 0xd5033f5f, 0xc8077d24, add(11, 7, 0),
        mov(9, 4, 1), 0xc8077d24, 0xd5033bbf,
    ]
    for i, reg in enumerate((6, 8, 10, 11, 7)):
        words.append(mem(reg, 28, 16 + i * 8, load=False))
    expected = struct.pack("<7Q", 0x1234, 0x1234, 0, 1, 0, 1, 1)
    return Case("exclusives", tuple(words + write(len(expected)) + end(0)), bytes(512)).elf(), expected


def main(executable, rv_qemu, arm_qemu, directory):
    verify_reference(rv_qemu)
    verify_reference(arm_qemu, AARCH64_SHA256)
    directory.mkdir(parents=True, exist_ok=True)
    for name, qemu, cpu, fixture in (
        ("riscv64", rv_qemu, CPU, riscv()), ("aarch64", arm_qemu, AARCH64_CPU, arm()),
    ):
        image, expected = fixture
        program = directory / (name + ".elf")
        program.write_bytes(image)
        program.chmod(0o700)
        commands = [[qemu, "-cpu", cpu, program]]
        commands.extend([executable, "--backend", backend, program]
                        for backend in ("interpreter", "blocks", "native", "adaptive"))
        for command in commands:
            result = subprocess.run(command, capture_output=True, timeout=10)
            assert (result.returncode, result.stdout, result.stderr) == (0, expected, b""), result
        print(f"{name}: reservation success, failure, status and memory matched QEMU")


if __name__ == "__main__":
    main(*(Path(value).resolve() for value in sys.argv[1:]))
