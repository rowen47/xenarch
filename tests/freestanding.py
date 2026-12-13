"""Cross-build and verify a freestanding C shortest-path program."""

import heapq
from pathlib import Path
import subprocess
import sys

from guest_toolchain import GCC, ROOT, assemble, link, tool
from qemu_gdb import CPU, verify_reference


def expected_digest():
    nodes = 96
    edges = [[((u + stride) % nodes, 1 + ((u + 11) * (i + 5) + u % 7) % 29)
              for i, stride in enumerate((1, 7, 19, 43))] for u in range(nodes)]
    digest = 14695981039346656037
    for round_index in range(256):
        source = (round_index * 37 + 11) % nodes
        queue = [(0, source)]
        distances = {}
        while queue:
            length, u = heapq.heappop(queue)
            if u in distances:
                continue
            distances[u] = length
            for v, weight in edges[u]:
                if v not in distances:
                    heapq.heappush(queue, (length + weight, v))
        for u in range(nodes):
            digest = ((digest ^ distances[u]) * 1099511628211) % (1 << 64)
    return f"{digest:016x}\n".encode()


def build_guest(directory, isa="rv64im", program="paths"):
    directory.mkdir(parents=True, exist_ok=True)
    source = ROOT / "tests/c_guest"
    assembly, code, start = (directory / name for name in (f"{program}.s", f"{program}.o", "start.o"))
    tool(GCC, "-std=c11", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
         "-fno-pic", "-fno-pie", "-msmall-data-limit=0", "-mno-relax", f"-march={isa}", "-mabi=lp64",
         "-S", "-o", assembly, source / f"{program}.c")
    assemble(assembly, code, isa)
    assemble(source / "start.S", start, isa)
    fixture = directory / f"{program}.elf"
    link([start, code], fixture)
    return fixture


def verify(executable, qemu, directory, compressed=False):
    verify_reference(qemu)
    fixture = build_guest(directory, "rv64imc" if compressed else "rv64im")
    expected = expected_digest()
    commands = [[executable, "--backend", name, "--max-instructions", "100000000", "--stats", fixture]
                for name in ("interpreter", "blocks", "native")]
    commands += [[qemu, "-cpu", "rv64,c=true" if compressed else CPU, fixture]]
    retired = set()
    for command in commands:
        result = subprocess.run(command, check=True, timeout=20, capture_output=True)
        if result.stdout != expected:
            raise AssertionError((command, expected, result.stdout))
        if result.stderr:
            stats = dict(line.split(b"=", 1) for line in result.stderr.splitlines())
            retired.add(int(stats[b"retired"]))
            print(command[2], result.stderr.decode().strip().replace("\n", " "))
    assert len(retired) == 1
    print(f"All four engines matched the heap-based Python oracle: {expected.decode().strip()}")


if __name__ == "__main__":
    try:
        executable, qemu, directory = (Path(arg).resolve() for arg in sys.argv[1:])
        verify(executable, qemu, directory)
        verify(executable, qemu, directory / "compressed", compressed=True)
    except subprocess.CalledProcessError as error:
        sys.exit(f"{error}: {error.stderr.decode(errors='replace')}")
