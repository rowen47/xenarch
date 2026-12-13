"""Interleave end-to-end timings for the two verified guest workload families."""

from pathlib import Path
import json
import statistics
import sys

from benchmark import execution, measure
from freestanding import expected_digest
from multiarch_workloads import kernel_oracle
from qemu_gdb import AARCH64_CPU, AARCH64_SHA256, verify_reference


def evaluate(commands, output, count):
    samples = {key: [] for key in commands}
    for key, command in commands.items():
        measure(command, 0, output, count)
    order = list(commands)
    for offset in range(5):
        for key in order[offset % len(order):] + order[:offset % len(order)]:
            seconds, stats = measure(commands[key], 0, output, count)
            if key != "qemu":
                assert stats["retired"] == count
            samples[key].append({"seconds": seconds, **stats})
    return samples


def main(executable, baseline, qemu_rv, qemu_arm, directory, previous=None):
    verify_reference(qemu_rv)
    verify_reference(qemu_arm, AARCH64_SHA256)
    results = {}
    backends = ("interpreter", "blocks", "native")
    for program, expected in (("paths", expected_digest()), ("kernels", kernel_oracle())):
        for arch, qemu, cpu in (("rv64imc", qemu_rv, "rv64,c=true"), ("aarch64", qemu_arm, AARCH64_CPU)):
            fixture = directory / arch / f"{program}.elf"
            _, stats = measure(execution(executable, fixture, "interpreter", 100_000_000), 0, expected)
            count = stats["retired"]
            commands = {name: execution(executable, fixture, name, count) for name in backends}
            if arch == "rv64imc":
                commands.update({f"v0.1-{name}": execution(baseline, fixture, name, count) for name in backends})
            if previous is not None:
                commands["previous-native"] = execution(previous, fixture, "native", count)
            commands["qemu"] = [qemu, "-cpu", cpu, fixture]
            samples = evaluate(commands, expected, count)
            results[f"{program}-{arch}"] = {"retired": count, "samples": samples}
            print(program, arch, count)
            for name, rows in samples.items():
                times = [row["seconds"] * 1000 for row in rows]
                print(f"  {name:18s} {statistics.median(times):7.2f} ms [{min(times):.2f}, {max(times):.2f}]",
                      flush=True)
    (directory / "performance.json").write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
