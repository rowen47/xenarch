"""Run pinned upstream RV64I/M architectural signatures on the Linux test EEI."""

from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tarfile

from guest_toolchain import GCC, ROOT, assemble, link, tool
from qemu_gdb import CPU, REFERENCE_SHA256, verify_reference

ARCHIVE_SHA256 = "6f2a12ffc5442244b3bc3079315b0996b5dcfbbaf8398fe860e203738587965c"
PREFIX = "riscv-arch-test-3.9.1/riscv-test-suite"
SKIPS = {
    name + "-01.S": "requires the upstream privileged trap handler"
    for name in ("misalign1-jalr", "misalign1-cjalr", "misalign1-cjr", "cebreak")
}
SKIPS.update({
    name + "-01.S": "requires an unsupported Zc extension"
    for name in ("clbu", "clh", "clhu", "cmul", "cnot", "csb", "csext.b", "csext.h",
                 "csh", "czext.b", "czext.h", "czext.w")
})


def prepare(archive, directory):
    with archive.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != ARCHIVE_SHA256:
            raise RuntimeError("architectural-test archive digest differs from the pinned archive")
    sources, headers = [], directory / "headers"
    headers.mkdir(exist_ok=True)
    with tarfile.open(archive, "r:gz") as tar:
        for member in tar:
            if not member.isfile() or not member.name.startswith(PREFIX + "/"):
                continue
            path = Path(member.name.removeprefix(PREFIX + "/"))
            if path.parent == Path("env"):
                destination = headers / path.name
            elif (path.parent in (Path("rv64i_m/I/src"), Path("rv64i_m/M/src"), Path("rv64i_m/C/src"))
                  and path.suffix == ".S"):
                destination = directory / path.parent.parent.name / path.name
                sources.append(destination)
            else:
                continue
            destination.parent.mkdir(exist_ok=True)
            with tar.extractfile(member) as stream:
                destination.write_bytes(stream.read())
    header = headers / "arch_test.h"
    # The upstream harness temporarily enables RVC for alignment padding.
    # These RV64IM tests use the equivalent 4-byte padding and clear RVC ELF flags.
    im_headers = directory / "headers-im"
    im_headers.mkdir(exist_ok=True)
    (im_headers / header.name).write_text(re.sub(r"(\.option[ \t]+)rvc\b", r"\1norvc", header.read_text()))
    return sorted(sources), headers, im_headers


def run_case(source, headers, im_headers, emulator, qemu):
    adapter = ROOT / "tests/act"
    asm, obj, fixture = (source.with_suffix(suffix) for suffix in (".s", ".o", ".elf"))
    compressed = source.parent.name == "C"
    isa = "rv64imc" if compressed else "rv64im"
    try:
        tool(GCC, "-E", "-P", "-x", "assembler-with-cpp", f"-march={isa}", "-mabi=lp64",
             "-DXLEN=64", "-DTEST_CASE_1", "-I", adapter,
             "-I", headers if compressed else im_headers, "-I", headers, source, "-o", asm)
        assemble(asm, obj, isa)
        link([obj], fixture, "-T", adapter / "rv64.ld")
    except subprocess.CalledProcessError as error:
        return {"error": error.stderr.decode(errors="replace")[:2000]}

    def guest(command):
        return subprocess.run([*command, fixture], capture_output=True, timeout=15)

    oracle = guest([qemu, "-cpu", "rv64,c=true" if compressed else CPU])
    if oracle.returncode or oracle.stderr or not oracle.stdout:
        return {"error": "QEMU oracle failed", "status": oracle.returncode, "stderr": oracle.stderr.decode()}
    fixture.with_suffix(".qemu.signature").write_bytes(oracle.stdout)
    for backend in ("interpreter", "blocks", "native", "adaptive"):
        result = guest([emulator, "--backend", backend, "--max-instructions", "2000000"])
        if result.returncode or result.stderr or result.stdout != oracle.stdout:
            fixture.with_suffix(f".{backend}.signature").write_bytes(result.stdout)
            return {"error": "signature mismatch", "backend": backend, "status": result.returncode,
                    "stderr": result.stderr.decode()}
    return {"bytes": len(oracle.stdout), "signature_sha256": hashlib.sha256(oracle.stdout).hexdigest()}


def main(emulator, qemu, archive, directory):
    verify_reference(qemu)
    directory.mkdir(parents=True, exist_ok=True)
    sources, headers, im_headers = prepare(archive, directory)
    selected = [source for source in sources if source.name not in SKIPS]
    if not selected:
        raise RuntimeError("no upstream architecture tests found")
    with ThreadPoolExecutor(max_workers=4) as pool:
        results = dict(zip(
            [f"{file.parent.name}/{file.name}" for file in selected],
            pool.map(lambda file: run_case(file, headers, im_headers, emulator, qemu), selected),
            strict=True,
        ))
    skipped = {source.name: SKIPS[source.name] for source in sources if source.name in SKIPS}
    report = {"archive_sha256": ARCHIVE_SHA256, "qemu_sha256": REFERENCE_SHA256,
              "results": results, "skipped": skipped}
    (directory / "results.json").write_text(json.dumps(report, indent=2) + "\n")
    failures = {case: result for case, result in results.items() if "error" in result}
    print(f"{len(results) - len(failures)}/{len(results)} signatures matched on all four backends, "
          f"{len(skipped)} excluded")
    if failures:
        print(json.dumps(failures, indent=2), file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
