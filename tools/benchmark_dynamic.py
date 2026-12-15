"""Compare static and staged dynamic sbase cat using existing verified fixtures."""

import argparse
import json
from pathlib import Path
import re
import statistics
import struct
import subprocess
import time

from qemu_gdb import AARCH64_SHA256, verify_reference
from runtime_app import BACKENDS, TARGETS


def measure(command, cwd, expected_status, expected_output):
    start = time.perf_counter_ns()
    run = subprocess.run(command, cwd=cwd, env={"LC_ALL": "C"}, capture_output=True, timeout=15)
    elapsed = (time.perf_counter_ns() - start) / 1_000_000
    assert (run.returncode, run.stdout) == (expected_status, expected_output), (command, run)
    return elapsed, run.stderr.decode()


def main(executable, baseline, rv_qemu, arm_qemu, build, output):
    verify_reference(rv_qemu)
    verify_reference(arm_qemu, AARCH64_SHA256)
    results = {}
    for target, qemu in zip(TARGETS, (rv_qemu, arm_qemu), strict=True):
        arch = target.arch
        work = build / "dynamic-app" / arch
        guest = "riscv64-sf" if arch == "riscv64" else arch
        interpreter = f"/lib/ld-musl-{guest}.so.1"
        loader = ["--file", interpreter, work / "root" / interpreter.lstrip("/")]
        static = build / "runtime-app" / arch / "cat.elf"
        dynamic = work / "cat.elf"
        name = "payload.bin"
        data = (work / name).read_bytes()
        common = ["--linux", "--file", name, work / name]
        dynamic_args = [*common, *loader, dynamic, name]

        # Count instructions to the application ELF entry in an untimed trace.
        # cat is linked as a PIE by tests/dynamic_app.py.
        entry = 0x100000000 + struct.unpack_from("<Q", dynamic.read_bytes(), 24)[0]
        _, trace = measure([executable, "--trace", "--stats", *dynamic_args], work, 0, data)
        startup = int(re.search(rf"^(\d+) pc=0x{entry:x} ", trace, re.MULTILINE)[1])
        retired = int(re.search(r"^retired=(\d+)$", trace, re.MULTILINE)[1])
        timings = {
            "qemu-static": ([qemu, "-cpu", target.cpu, static, name], 0, data),
            "qemu-dynamic": ([qemu, "-cpu", target.cpu, "-L", work / "root", dynamic, name], 0, data),
        }
        for backend in BACKENDS:
            timings[f"v0.3-static-{backend}"] = ([baseline, "--backend", backend, *common, static, name], 0, data)
            timings[f"static-{backend}"] = ([executable, "--backend", backend, *common, static, name], 0, data)
            timings[f"dynamic-{backend}"] = ([executable, "--backend", backend, *dynamic_args], 0, data)
            timings[f"loader-{backend}"] = (
                [executable, "--backend", backend, "--max-instructions", str(startup), *dynamic_args], 124, b"")
        samples = {mode: [] for mode in timings}
        keys = list(timings)
        for command, status, stdout in timings.values():
            measure(command, work, status, stdout)
        for index in range(9):
            for mode in keys[index:] + keys[:index]:
                command, status, stdout = timings[mode]
                elapsed, stderr = measure(command, work, status, stdout)
                if mode.startswith("loader-"):
                    assert f"pc=0x{entry:x}" in stderr, stderr
                samples[mode].append(elapsed)
        results[arch] = {"loader_instructions": startup, "total_instructions": retired, "samples_ms": samples}
        print(arch, f"loader {startup}/{retired} instructions")
        for mode, series in samples.items():
            print(mode, f"{statistics.median(series):.2f} [{min(series):.2f}, {max(series):.2f}]")
    output.write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("executable", "baseline", "rv_qemu", "arm_qemu", "build", "output"):
        parser.add_argument(field, type=lambda value: Path(value).resolve())
    main(**vars(parser.parse_args()))
