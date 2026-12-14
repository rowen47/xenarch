"""Build pinned upstream utilities with musl and compare controlled scenarios."""

from dataclasses import dataclass
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tarfile

from guest_toolchain import ROOT
from qemu_gdb import AARCH64_CPU, AARCH64_SHA256, verify_reference
from static_app import build_runtime, sources

RV_COMPILER = "47d4670801c391c65513e2002a19280c6bbdba158f5a467ac5100bff813de0e3"
ARM_LIBGCC = "e580b964106811c952a0fe39401b36518ca4e651a0306b8d8a9e48cfeb5abc2c"
BACKENDS = ("interpreter", "blocks", "native", "adaptive")


def verify_archive(path, expected):
    with path.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != expected:
            raise RuntimeError(f"archive checksum mismatch for {path.name}")


def extract_runtime(package, expected, members):
    verify_archive(package, expected)
    with subprocess.Popen(["dpkg-deb", "--fsys-tarfile", package], stdout=subprocess.PIPE) as unpack:
        found = set()
        with tarfile.open(fileobj=unpack.stdout, mode="r|") as archive:
            for entry in archive:
                name = entry.name.removeprefix("./")
                if name in members:
                    if not entry.isfile():
                        raise RuntimeError("expected a regular compiler runtime file")
                    members[name].write_bytes(archive.extractfile(entry).read())
                    found.add(name)
        if unpack.wait() or members.keys() != found:
            raise RuntimeError(f"missing compiler runtime files in {package.name}")


@dataclass(frozen=True)
class Target:
    arch: str
    cpu: str
    compiler: str
    binutils: str
    flags: tuple
    package: str
    checksum: str
    libgcc: str


TARGETS = (
    Target("riscv64", "rv64,c=true", "cross", "binutils",
           ("-march=rv64imac", "-mabi=lp64", "-mno-relax"), "rv-compiler.deb", RV_COMPILER,
           "usr/lib/gcc/riscv64-unknown-elf/13.2.0/rv64imac/lp64/libgcc.a"),
    Target("aarch64", AARCH64_CPU, "arm", "arm",
           ("-march=armv8-a", "-mstrict-align", "-mno-outline-atomics"), "arm-libgcc.deb", ARM_LIBGCC,
           "usr/lib/gcc-cross/aarch64-linux-gnu/13/libgcc.a"),
)


def upstream(sbase):
    formatters = ("eprintf", "fshut")
    utf = sorted((sbase / "libutf").glob("*.c"))
    for name, helpers, uses_utf in (
        ("cat", ("concat", "writeall"), False),
        ("cksum", (), False),
        ("wc", (), True),
        ("sort", ("ealloc", "getlines", "memmem", "estrtod", "linecmp", "unescape", "reallocarray"), True),
    ):
        files = [sbase / (name + ".c"), *(sbase / "libutil" / (src + ".c") for src in formatters + helpers)]
        yield name, files + (utf if uses_utf else [])


def outcome(command, directory):
    env = {"LC_ALL": "C"}
    if "ASAN_OPTIONS" in os.environ:
        env["ASAN_OPTIONS"] = os.environ["ASAN_OPTIONS"]
    result = subprocess.run(command, cwd=directory, env=env, stdin=subprocess.DEVNULL,
                            capture_output=True, timeout=15)
    return result.returncode, result.stdout, result.stderr


def inputs(directory):
    files = {
        "lines.txt": b"zebra\napple\npear\napple\n",
        "other.txt": b"orange\n",
        "payload.bin": bytes(range(256)) * 9,
        "number.txt": b"42 citrus\n",
        "numbers.txt": b"23\n5\n-11\n",
        "fractions.txt": b"6.25\n-2.5\n4e-2\n-1e2\n0.1\n",
        "hexadecimal.txt": b"0x1.ffp2\n0x1.1p-2\n-0x1.fp0\n",
        "long-decimal.txt": b"1.0000000000000000003\n1.0000000000000000001\n-9999999999999999999.5\n",
        "subnormal-decimal.txt": b"2.5e-310\n1e-320\n-1e-315\n",
    }
    staging = []
    for name, data in files.items():
        path = directory / name
        path.write_bytes(data)
        staging.extend(("--file", name, path))
    return staging


def scenarios():
    numeric_inputs = ("numbers", "fractions", "hexadecimal", "long-decimal", "subnormal-decimal")
    numeric_sort = [(("-n", name + ".txt"), 0) for name in numeric_inputs]
    return {
        "cat": [(("-u", "--", "payload.bin", "other.txt"), 0), (("missing", "other.txt"), 1)],
        "cksum": [(("payload.bin", "other.txt"), 0), (("missing",), 1)],
        "wc": [(("-lwc", "lines.txt", "other.txt"), 0), (("missing",), 1)],
        "sort": [(("-ru", "lines.txt"), 0), (("-c", "lines.txt"), 1), *numeric_sort],
        "runtime": [(("number.txt",), 0)],
        "stock-memory": [((), 0)],
        "anonymous-remap": [((), 0)],
    }


def verify(executable, qemu, target, fixture, staging, cases):
    for arguments, status in cases:
        expected = outcome([qemu, "-cpu", target.cpu, fixture.name, *arguments], fixture.parent)
        assert expected[0] == status, (fixture, arguments, expected)
        for backend in BACKENDS:
            command = [executable, "--backend", backend, "--max-instructions", "8000000",
                       "--linux", *staging, fixture, *arguments]
            actual = outcome(command, fixture.parent)
            assert actual == expected, (fixture, arguments, backend, actual[0], expected[0],
                                        len(actual[1]), len(expected[1]), actual[2], expected[2])


def main(executable, rv_qemu, arm_qemu, archives, packages, directory):
    verify_reference(rv_qemu)
    verify_reference(arm_qemu, AARCH64_SHA256)
    directory.mkdir(parents=True, exist_ok=True)
    musl, sbase = sources(archives, directory)
    for target, qemu in zip(TARGETS, (rv_qemu, arm_qemu), strict=True):
        work = directory / target.arch
        tools = ROOT / "build-tools"
        build = build_runtime(work, musl, target.arch, tools / target.compiler / "usr",
                              tools / target.binutils / "usr", target.flags)
        libgcc = work / "libgcc.a"
        extract_runtime(packages / target.package, target.checksum, {target.libgcc: libgcc})
        staging = inputs(work)
        cases = scenarios()
        guest_tests = ROOT / "tests/c_guest"
        programs = [*upstream(sbase), ("runtime", [guest_tests / "musl-runtime.c"]),
                    ("stock-memory", [guest_tests / "stock-memory.c"]),
                    ("anonymous-remap", [guest_tests / "anonymous-remap.c"])]
        for name, source in programs:
            fixture = build(name, source, libgcc, scalar_memory=False)
            verify(executable, qemu, target, fixture, staging, cases[name])
            print(f"{target.arch}: {name} matched pinned QEMU on all four backends", flush=True)


if __name__ == "__main__":
    main(*(Path(value).resolve() for value in sys.argv[1:]))
