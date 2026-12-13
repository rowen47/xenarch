"""Compare Xenarch backends and pinned QEMU on a checked lexical sort."""

import json
from pathlib import Path
import random
import statistics
import subprocess
import sys
import time

from qemu_gdb import AARCH64_SHA256, verify_reference
from runtime_app import BACKENDS, TARGETS


def main(executable, rv_qemu, arm_qemu, directory, previous=None):
    verify_reference(rv_qemu)
    verify_reference(arm_qemu, AARCH64_SHA256)
    randomizer = random.Random(4102)
    lines = [f"row-{randomizer.randrange(2048):04d} field-{randomizer.randrange(100):02d}\n".encode()
             for _ in range(256)]
    expected = b"".join(sorted(set(lines)))
    measurements = {}
    for target, qemu in zip(TARGETS, (rv_qemu, arm_qemu), strict=True):
        work = directory / target.arch
        input_file = work / "benchmark-lines.txt"
        input_file.write_bytes(b"".join(lines))
        commands = {
            name: [executable, "--backend", name, "--stats", "--max-instructions", "30000000",
                   "--linux", "--file", input_file.name, input_file, work / "sort.elf", "-u", input_file.name]
            for name in BACKENDS
        }
        if previous is not None:
            commands["previous"] = [previous, *commands["native"][1:]]
        commands["qemu"] = [qemu, "-cpu", target.cpu, work / "sort.elf", "-u", input_file.name]

        def run(name):
            start = time.perf_counter()
            result = subprocess.run(commands[name], cwd=work, capture_output=True,
                                    env={"LC_ALL": "C"}, timeout=20)
            seconds = time.perf_counter() - start
            assert result.returncode == 0 and result.stdout == expected, (name, result.stderr)
            stats = dict(line.split("=") for line in result.stderr.decode().splitlines())
            return {"ms": seconds * 1000, **{key: int(value) for key, value in stats.items()}}

        names = list(commands)
        samples = {name: [] for name in names}
        for name in names:
            run(name)
        for turn in range(5):
            offset = turn % len(names)
            for name in names[offset:] + names[:offset]:
                samples[name].append(run(name))
        assert len({row["retired"] for name in BACKENDS for row in samples[name]}) == 1
        measurements[target.arch] = samples
        for name, rows in samples.items():
            times = [row["ms"] for row in rows]
            print(f"{target.arch:8s} {name:11s} {statistics.median(times):8.2f} ms "
                  f"[{min(times):.2f}, {max(times):.2f}] {rows[0]}")
    (directory / "sort-performance.json").write_text(json.dumps(measurements, indent=2) + "\n")


if __name__ == "__main__":
    main(*(Path(value).resolve() for value in sys.argv[1:]))
