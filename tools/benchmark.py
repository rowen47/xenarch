"""Measure end-to-end CLI throughput on three controlled RV64I workloads."""

from pathlib import Path
import statistics
import subprocess
import sys
import time

from fixtures import benchmark_alu, benchmark_memory

BACKENDS = ("interpreter", "blocks", "native")


def measure(executable, fixture, backend, count, status, stdout):
    start = time.perf_counter()
    result = subprocess.run(
        [executable, "--backend", backend, "--max-instructions", str(count), "--stats", fixture],
        capture_output=True, timeout=60,
    )
    seconds = time.perf_counter() - start
    assert (result.returncode, result.stdout) == (status, stdout), result
    stats = dict(line.decode().split("=", 1) for line in result.stderr.splitlines())
    assert int(stats["retired"]) == count, result
    native = int(stats.get("native-retired", 0))
    if backend == "native":
        assert 0 < native < count, result
    return seconds, native


def benchmark_case(executable, fixture, count, status, stdout):
    samples = {backend: [] for backend in BACKENDS}
    native_counts = set()
    for backend in BACKENDS:
        measure(executable, fixture, backend, count, status, stdout)
    for index in range(5):
        order = BACKENDS[index % 3:] + BACKENDS[:index % 3]
        for backend in order:
            seconds, native = measure(executable, fixture, backend, count, status, stdout)
            samples[backend].append(seconds)
            if native:
                native_counts.add(native)
    assert len(native_counts) == 1, native_counts
    print(f"{fixture.stem} ({count} guest instructions, {native_counts.pop()} native)")
    for backend, times in samples.items():
        median = statistics.median(times)
        values = ", ".join(f"{seconds:.4f}" for seconds in times)
        print(f"  {backend}: {values} s; median {median:.4f} s; {count / median / 1e6:.2f} M guest insn/s")


def main(executable, fixture):
    benchmark_case(executable, fixture, 40_000_005, 0, b"")
    for name, make in (("integer-mix", benchmark_alu), ("load-store", benchmark_memory)):
        path = fixture.with_name(f"benchmark-{name}.elf")
        image, count, status, stdout = make()
        path.write_bytes(image)
        benchmark_case(executable, path, count, status, stdout)


if __name__ == "__main__":
    main(*(Path(value).resolve() for value in sys.argv[1:]))
