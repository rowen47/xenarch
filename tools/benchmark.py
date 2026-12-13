"""Measure end-to-end CLI throughput on a controlled RV64I counting loop."""

from pathlib import Path
import statistics
import subprocess
import sys
import time


def measure(executable, fixture, backend):
    start = time.perf_counter()
    result = subprocess.run(
        [executable, "--backend", backend, "--max-instructions", "50000000", "--stats", fixture],
        capture_output=True, timeout=60, check=True,
    )
    seconds = time.perf_counter() - start
    assert result.stdout == b"" and result.stderr == b"retired=40000005\n", result
    return seconds


def main(executable, fixture):
    samples = {"interpreter": [], "blocks": []}
    for backend in samples:
        measure(executable, fixture, backend)
    for index in range(5):
        order = tuple(samples) if index % 2 == 0 else tuple(reversed(samples))
        for backend in order:
            samples[backend].append(measure(executable, fixture, backend))
    for backend, times in samples.items():
        median = statistics.median(times)
        values = ", ".join(f"{seconds:.4f}" for seconds in times)
        print(f"{backend}: {values} s; median {median:.4f} s; {40.000005 / median:.2f} M guest insn/s")


if __name__ == "__main__":
    main(*(Path(value).resolve() for value in sys.argv[1:]))
