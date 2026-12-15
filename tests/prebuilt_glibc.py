"""Probe Debian's unmodified guest glibc runtime and basic coreutils."""

import argparse
import json
import os
from pathlib import Path
import subprocess

from qemu_gdb import AARCH64_SHA256, verify_reference
from runtime_app import BACKENDS, TARGETS, extract_runtime

LIBC = "2.41-12+deb13u6"
COREUTILS = "9.7-3"
PACKAGES = {
    "riscv64": (
        "d82056bfd3e668550347d868a215da1a781ccedc3a284aae26931a44c8f611c3",
        "47b00d78d09c7921296f1b849cd04e5cdda7fd948abf17d8659efb906ac386d7",
        "ld-linux-riscv64-lp64d.so.1",
        "unsupported ELF type, architecture or ABI flags",
    ),
    "arm64": (
        "ebcfd639bfc151e63d4826ea573aebc2a1cda2e0558b544fe712ea0fbd58ac30",
        "99b2531e8d16e4f2d3f239ae3cb57913ec1f43764d2d6cd5c69154cbb1e57f3e",
        "ld-linux-aarch64.so.1",
        "unsupported guest interpreter name",
    ),
}
COMMANDS = (
    ("true", (), b""),
    ("echo", ("staged", "glibc"), b"staged glibc\n"),
    ("cat", ("input.txt",), b"prebuilt cat input\n"),
)


def run(command, cwd):
    env = {"LC_ALL": "C"}
    if "ASAN_OPTIONS" in os.environ:
        env["ASAN_OPTIONS"] = os.environ["ASAN_OPTIONS"]
    return subprocess.run(command, cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                          capture_output=True, timeout=20)


def setup(packages, arch, target, work):
    libc_hash, coreutils_hash, interpreter, _ = PACKAGES[arch]
    triplet = target.arch + "-linux-gnu"
    loader = work / "lib" / interpreter
    libc = work / "lib" / triplet / "libc.so.6"
    (work / "bin").mkdir(parents=True, exist_ok=True)
    libc.parent.mkdir(parents=True, exist_ok=True)
    extract_runtime(packages / f"libc6_{LIBC}_{arch}.deb", libc_hash, {
        f"usr/lib/{triplet}/{interpreter}": loader,
        f"usr/lib/{triplet}/libc.so.6": libc,
    })
    extract_runtime(packages / f"coreutils_{COREUTILS}_{arch}.deb", coreutils_hash,
                    {f"usr/bin/{name}": work / "bin" / name for name, _, _ in COMMANDS})
    for name, _, _ in COMMANDS:
        (work / "bin" / name).chmod(0o700)
    loader.chmod(0o700)
    (work / "input.txt").write_bytes(COMMANDS[-1][2])
    # QEMU can otherwise fall back to the host path for files missing in
    # its prefix. Supply controlled files for glibc's startup probes.
    (work / "etc").mkdir(exist_ok=True)
    (work / "etc/ld.so.preload").write_bytes(b"")
    (work / "etc/ld.so.cache").write_bytes(b"")
    return loader, libc


def inspect_rv(decoder, trace, loader):
    lines = [line for line in trace.read_text().splitlines() if line.startswith("0x")]
    codes = [line.split()[1] for line in lines]
    reply = subprocess.run([decoder], input="\n".join(codes), text=True, check=True,
                           capture_output=True, timeout=15)
    entry = int.from_bytes(loader.read_bytes()[24:32], "little")
    base = int(lines[0].split(":")[0], 16) - entry
    unsupported = [line for line, decoded in zip(lines, reply.stdout.splitlines(), strict=True) if decoded == "0"]
    first = unsupported[0] if unsupported else None
    return {"unsupported_translations": len(unsupported),
            "first_instruction": first,
            "first_loader_offset": int(first.split(":")[0], 16) - base if first else None}


def main(executable, rv_qemu, arm_qemu, packages, directory, rv_decoder):
    verify_reference(rv_qemu)
    verify_reference(arm_qemu, AARCH64_SHA256)
    results = {}
    for arch, target, qemu in zip(PACKAGES, TARGETS, (rv_qemu, arm_qemu), strict=True):
        work = directory / arch
        loader, libc = setup(packages, arch, target, work)
        _, _, interpreter, blocker = PACKAGES[arch]
        results[arch] = {"loader_bytes": loader.stat().st_size, "libc_bytes": libc.stat().st_size, "programs": {}}
        for binary in (loader, libc, *(work / "bin" / name for name, _, _ in COMMANDS)):
            info = subprocess.check_output(["readelf", "-hlAdrVW", binary])
            (work / (binary.name + ".readelf")).write_bytes(info)
        for name, argv, expected in COMMANDS:
            program = work / "bin" / name
            ref = [qemu, "-cpu", target.cpu, "-L", work, program, *argv]
            outcome = run(ref, work)
            assert (outcome.returncode, outcome.stdout, outcome.stderr) == (0, expected, b""), outcome
            traced = run([*ref[:3], "-strace", *ref[3:]], work)
            assert (traced.returncode, traced.stdout) == (0, expected), traced
            (work / f"{name}.qemu-strace").write_bytes(traced.stderr)
            if name == "true":
                instructions = run([*ref[:3], "-one-insn-per-tb", "-d", "in_asm",
                                    "-D", work / "true.qemu-instructions", *ref[3:]], work)
                assert (instructions.returncode, instructions.stdout, instructions.stderr) == (0, b"", b""), instructions
                if arch == "riscv64" and rv_decoder is not None:
                    results[arch]["rv64_decoder"] = inspect_rv(rv_decoder, work / "true.qemu-instructions", loader)
            row = {"qemu_status": outcome.returncode, "qemu_stdout": outcome.stdout.decode(), "xenarch": {}}
            staging = ["--linux", "--file", f"/lib/{interpreter}", loader, "--file", "input.txt", work / "input.txt"]
            for mode in BACKENDS:
                outcome = run([executable, "--backend", mode, *staging, program, *argv], work)
                assert (outcome.returncode, outcome.stdout) == (125, b"") and blocker.encode() in outcome.stderr, outcome
                row["xenarch"][mode] = outcome.stderr.decode().strip()
            full = run([executable, *staging, "--file", f"/lib/{target.arch}-linux-gnu/libc.so.6", libc,
                        program, *argv], work)
            assert (full.returncode, full.stdout) == (125, b"") and b"guest input" in full.stderr, full
            row["full_staging"] = full.stderr.decode().strip()
            results[arch]["programs"][name] = row
            print(f"{arch} {name}: QEMU passed, Xenarch stopped at {blocker}", flush=True)
    (directory / "results.json").write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("executable", "rv_qemu", "arm_qemu", "packages", "directory"):
        parser.add_argument(field, type=lambda value: Path(value).resolve())
    parser.add_argument("--rv-decoder", type=lambda value: Path(value).resolve())
    main(**vars(parser.parse_args()))
