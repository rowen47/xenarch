"""Cross-build an in-memory probe against the pinned upstream SQLite library."""

import hashlib
from pathlib import Path
import sys
import zipfile

from guest_toolchain import ROOT
from qemu_gdb import AARCH64_SHA256, verify_reference
from runtime_app import BACKENDS, TARGETS, extract_runtime, outcome
from static_app import build_runtime, musl_source

SQLITE = "sqlite-amalgamation-3530400"
SQLITE_SHA3_256 = "628a44cfe82c66aed1ccbbe85a562d2e33ebe64b3288981ed76285612227934e"
OPTIONS = ("-DSQLITE_THREADSAFE=0", "-DSQLITE_OMIT_LOAD_EXTENSION", "-DSQLITE_TEMP_STORE=3")
EXPECTED = (0, b"lemon|8\npear|8\n3|19|6.333333333333333\n", b"")


def sqlite_source(archives, directory):
    archive = archives / (SQLITE + ".zip")
    with archive.open("rb") as bundle:
        if hashlib.file_digest(bundle, "sha3_256").hexdigest() != SQLITE_SHA3_256:
            raise RuntimeError(f"SQLite archive checksum mismatch for {archive.name}")
    sources = directory / SQLITE
    sources.mkdir(exist_ok=True)
    with zipfile.ZipFile(archive) as bundle:
        for name in ("sqlite3.c", "sqlite3.h"):
            (sources / name).write_bytes(bundle.read(f"{SQLITE}/{name}"))
    return sources


def main(executable, rv_qemu, arm_qemu, archives, packages, directory):
    verify_reference(rv_qemu)
    verify_reference(arm_qemu, AARCH64_SHA256)
    directory.mkdir(parents=True, exist_ok=True)
    sources = sqlite_source(archives, directory)
    musl = musl_source(archives, directory)
    tools = ROOT / "build-tools"
    for target, qemu in zip(TARGETS, (rv_qemu, arm_qemu), strict=True):
        work = directory / target.arch
        build = build_runtime(work, musl, target.arch, tools / target.compiler / "usr",
                              tools / target.binutils / "usr", target.flags)
        libgcc = work / "libgcc.a"
        extract_runtime(packages / target.package, target.checksum, {target.libgcc: libgcc})
        image = build("sqlite-memory", [sources / "sqlite3.c", ROOT / "tests/c_guest/sqlite-memory.c"], libgcc,
                      scalar_memory=False, extra_flags=(f"-I{sources}", *OPTIONS))
        reference = outcome([qemu, "-cpu", target.cpu, image], work)
        assert reference == EXPECTED, (target.arch, reference, EXPECTED)
        for backend in BACKENDS:
            result = outcome([executable, "--backend", backend, "--linux", "--max-instructions", "50000000",
                              image], work)
            assert result == EXPECTED, (target.arch, backend, result, EXPECTED)
        print(f"{target.arch}: SQLite in-memory queries and transactions matched QEMU on all backends", flush=True)


if __name__ == "__main__":
    main(*(Path(value).resolve() for value in sys.argv[1:]))
