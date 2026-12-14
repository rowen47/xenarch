"""Compare v0.2 and current execution with prebuilt, controlled guest fixtures."""

import argparse
import json
from pathlib import Path
import random
import statistics
import subprocess
import time

from qemu_gdb import AARCH64_SHA256, verify_reference
from runtime_app import TARGETS


def run(command, cwd, expected=None):
    start = time.perf_counter_ns()
    result = subprocess.run(command, cwd=cwd, env={"LC_ALL": "C"}, capture_output=True, timeout=60)
    elapsed = (time.perf_counter_ns() - start) / 1_000_000
    if result.returncode != 0 or (expected is not None and result.stdout != expected):
        raise RuntimeError((command, result.returncode, result.stdout, result.stderr))
    stats = dict(row.split("=") for row in result.stderr.decode().splitlines())
    return result.stdout, {"ms": elapsed, **{key: int(value) for key, value in stats.items()}}


def cases(build, arch, work):
    for name in ("paths", "kernels"):
        yield name, build / "multiarch-workloads" / ("rv64imc" if arch == "riscv64" else arch) / f"{name}.elf", [], None
    lua = build / "lua-app" / arch
    sustained = work / "sustained.lua"
    sustained.write_text(
        "local a,t = 0.25, {}\n"
        "for n=1,6000 do\n"
        "  local i = n % 101\n"
        "  t[i] = (t[i] or 0) + n\n"
        "  if i % 2 == 0 then a = a + n / 8 else a = a - n / 16 end\n"
        "end\n"
        "print(string.format('%.2f %d', a, t[17]))\n"
    )
    yield "lua", lua / "lua.elf", ["-E", "lua-numeric.lua"], lua / "lua-numeric.lua"
    yield "lua-sustained", lua / "lua.elf", ["-E", sustained.name], sustained
    yield "sqlite", build / "sqlite-app" / arch / "sqlite-memory.elf", [], None
    sample = work / "sort-input.txt"
    rng = random.Random(4102)
    sample.write_text("".join(f"row-{rng.randrange(2048):04d} field-{rng.randrange(100):02d}\n" for _ in range(256)))
    yield "sort", build / "runtime-app" / arch / "sort.elf", ["-u", sample.name], sample


def main(args):
    binary, baseline, rv_qemu, arm_qemu, build = (
        path.resolve() for path in (args.binary, args.baseline, args.rv_qemu, args.arm_qemu, args.build)
    )
    verify_reference(rv_qemu)
    verify_reference(arm_qemu, AARCH64_SHA256)
    results = {}
    profiles = {}
    for target, qemu in zip(TARGETS, (rv_qemu, arm_qemu), strict=True):
        work = build / "adaptive-benchmark" / target.arch
        work.mkdir(parents=True, exist_ok=True)
        for name, elf, argv, staged in cases(build, target.arch, work):
            if args.workloads and name not in args.workloads:
                continue
            if staged is not None and staged.parent != work:
                local = work / staged.name
                local.write_bytes(staged.read_bytes())
                staged = local
            process = [] if name in ("paths", "kernels") else ["--linux"]
            if staged is not None:
                process += ["--file", staged.name, staged]
            ref = [qemu, "-cpu", target.cpu, elf, *argv]
            expected, _ = run(ref, work)
            limit = ["--max-instructions", "100000000", "--stats"]
            tail = [*limit, *process, elf, *argv]
            commands = {"v0.2-native": [baseline, "--backend", "native", *tail], "qemu": ref}
            for label, checkpoint in (("checkpoint", args.checkpoint), ("previous", args.previous_checkpoint)):
                if checkpoint:
                    for mode in ("native", "blocks", "adaptive"):
                        commands[f"{label}-{mode}"] = [checkpoint.resolve(), "--backend", mode, *tail]
            for backend in args.backends:
                commands[backend] = [binary, "--backend", backend, *tail]
            for threshold in args.threshold:
                commands[f"adaptive-{threshold}"] = [binary, "--backend", "adaptive", "--hot-threshold", str(threshold), *tail]
            key = f"{target.arch}-{name}"
            profiles[key] = {}
            for mode in ("native", *(x for x in commands if x.startswith("adaptive") or x.endswith("-native"))):
                if mode == "v0.2-native":
                    continue  # The release predates profiling.
                command = commands.get(mode, [binary, "--backend", mode, *tail])
                profiles[key][mode] = run([command[0], "--profile", *command[1:]], work, expected)[1]
            results[key] = {mode: [] for mode in commands}
            if args.samples:
                for command in commands.values():
                    run(command, work, expected)
                modes = list(commands)
                for index in range(args.samples):
                    offset = index % len(modes)
                    for mode in modes[offset:] + modes[:offset]:
                        results[key][mode].append(run(commands[mode], work, expected)[1])
                assert len({sample["retired"] for mode, rows in results[key].items() if mode != "qemu"
                            for sample in rows}) == 1, key
            for mode, rows in results[key].items():
                if rows:
                    times = [row["ms"] for row in rows]
                    print(key, mode, f"{statistics.median(times):.2f} [{min(times):.2f}, {max(times):.2f}]")
            for mode, row in profiles[key].items():
                print(key, mode, "profile", row["compile-attempts"], round(row["compile-ns"] / 1e6, 2),
                      row["mapping-changes"], row["native-invalidations"], flush=True)
    args.output.write_text(json.dumps({"samples": results, "profiles": profiles}, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("binary", "baseline", "rv_qemu", "arm_qemu", "build", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--samples", type=int, default=3)
    parser.add_argument("--backends", nargs="+", default=["interpreter", "blocks", "native"])
    parser.add_argument("--checkpoint", type=Path)
    parser.add_argument("--previous-checkpoint", type=Path)
    parser.add_argument("--workloads", nargs="+", choices=["paths", "kernels", "lua", "lua-sustained", "sqlite", "sort"])
    parser.add_argument("--threshold", type=int, action="append", default=[])
    main(parser.parse_args())
