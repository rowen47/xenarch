"""Compare engines end to end on controlled RV64 ELF inputs."""

import argparse
import json
from pathlib import Path
import statistics
import subprocess
import time

from fixtures import benchmark_alu, benchmark_memory
from freestanding import expected_digest
from qemu_gdb import CPU, REFERENCE_SHA256, verify_reference

BACKENDS = ("interpreter", "blocks", "native")
SAMPLES = 7


def execution(executable, fixture, backend, limit):
    return [executable, "--backend", backend, "--max-instructions", str(limit), "--stats", fixture]


def measure(command, status, stdout, count=None):
    start = time.perf_counter()
    result = subprocess.run(command, capture_output=True, timeout=60)
    seconds = time.perf_counter() - start
    if (result.returncode, result.stdout) != (status, stdout):
        raise RuntimeError(f"unexpected benchmark outcome: {command}, {result}")
    stats = dict(line.decode().split("=", 1) for line in result.stderr.splitlines())
    if count is not None and "retired" in stats and int(stats["retired"]) != count:
        raise RuntimeError(f"unexpected retirement count: {command}, {stats}")
    return seconds, {key: int(value) for key, value in stats.items()}


def benchmark_case(executable, fixture, count, status, stdout, qemu=None,
                   baseline=None, compressed=False):
    commands = {backend: execution(executable, fixture, backend, count) for backend in BACKENDS}
    if baseline:
        commands["native-629ab68"] = execution(baseline, fixture, "native", count)
    if qemu:
        commands["qemu"] = [qemu, "-cpu", "rv64,c=true" if compressed else CPU, fixture]
        fixture.chmod(0o700)
    names = tuple(commands)
    samples = {name: [] for name in names}
    for name in names:
        measure(commands[name], status, stdout, count)
    for i in range(SAMPLES):
        for name in names[i % len(names):] + names[:i % len(names)]:
            sample, stats = measure(commands[name], status, stdout, count)
            if name != "qemu" and stats.get("retired") != count:
                raise RuntimeError(f"{name} failed to report its retirement count")
            if name == "native" and not stats.get("native-retired", 0):
                raise RuntimeError("native benchmark executed no generated code")
            if name == "qemu" and stats:
                raise RuntimeError(f"unexpected QEMU diagnostics: {stats}")
            samples[name].append({"seconds": sample, **stats})
    print(f"{fixture.name} ({count} guest instructions)", flush=True)
    for name, measured in samples.items():
        values = [sample["seconds"] for sample in measured]
        median = statistics.median(values)
        print(f"  {name:15} {median:.6f} s [{min(values):.6f}, {max(values):.6f}]  "
              f"{count / median / 1e6:.2f} M guest insn/s", flush=True)
    return {"instructions": count, "samples": samples}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("counting_fixture", type=Path)
    parser.add_argument("--qemu", type=Path)
    parser.add_argument("--c-guest", type=Path, help="directory with paths.elf and compressed/paths.elf")
    parser.add_argument("--baseline", type=Path)
    options = parser.parse_args()
    executable, fixture = options.executable.resolve(), options.counting_fixture.resolve()
    qemu = options.qemu.resolve() if options.qemu else None
    if qemu:
        verify_reference(qemu)
    baseline = options.baseline.resolve() if options.baseline else None
    results = {"counting": benchmark_case(executable, fixture, 40_000_005, 0, b"", qemu)}
    for name, make in (("integer-mix", benchmark_alu), ("load-store", benchmark_memory)):
        path = fixture.with_name(f"benchmark-{name}.elf")
        image, count, status, stdout = make()
        path.write_bytes(image)
        results[name] = benchmark_case(executable, path, count, status, stdout, qemu,
                                       baseline if name == "load-store" else None)
    if options.c_guest:
        expected = expected_digest()
        for name, path, compressed in (
            ("paths-im", options.c_guest.resolve() / "paths.elf", False),
            ("paths-imc", options.c_guest.resolve() / "compressed/paths.elf", True),
        ):
            _, stats = measure(execution(executable, path, "interpreter", 100_000_000), 0, expected)
            results[name] = benchmark_case(executable, path, stats["retired"], 0, expected, qemu,
                                           baseline if not compressed else None, compressed)
    fixture.with_name("benchmark-results.json").write_text(json.dumps({
        "sample_count": SAMPLES, "qemu_sha256": REFERENCE_SHA256 if qemu else None, "workloads": results,
    }, indent=2) + "\n")


if __name__ == "__main__":
    main()
