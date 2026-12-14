"""Reproduce the static sbase cat demonstration with workspace-local tools."""

import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tarfile

from guest_toolchain import ROOT
from qemu_gdb import AARCH64_CPU, AARCH64_SHA256, verify_reference


def extract_source(archives, directory, name, expected):
    path = archives / (name + ".tar.gz")
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        raise RuntimeError(f"source archive checksum mismatch for {path.name}")
    with tarfile.open(path) as archive:
        archive.extractall(directory, filter="data")
    return directory / name


def musl_source(archives, directory):
    return extract_source(archives, directory, "musl-1.2.5",
                          "a9a118bbe84d8764da0ea0d28b3ab3fae8477fc7e4085d90102b8596fc7c75e4")


def sources(archives, directory):
    return musl_source(archives, directory), extract_source(archives, directory, "sbase-0.1",
                          "86f6bb67bcc7df3ba7a3f11da72eaeb2cf58c23e9a35a7dbcd316395d934c634")


def build_runtime(directory, musl, arch, compiler_dir, binutils_dir, flags):
    directory.mkdir(parents=True, exist_ok=True)
    prefix = f"{arch}-linux-gnu"
    gcc = compiler_dir / f"bin/{prefix}-gcc-13"
    ar = binutils_dir / f"bin/{prefix}-ar"
    ranlib = binutils_dir / f"bin/{prefix}-ranlib"
    cross_bin = f"-B{binutils_dir}/{prefix}/bin/"
    env = dict(os.environ, LC_ALL="C", TMPDIR=str(directory),
               LD_LIBRARY_PATH=str(binutils_dir / "lib/x86_64-linux-gnu"))

    def run(args, log):
        with (directory / log).open("ab") as output:
            subprocess.run(args, cwd=directory, env=env, check=True, timeout=300,
                           stdout=output, stderr=subprocess.STDOUT)

    run([musl / "configure", f"--target={arch}-linux-musl", "--disable-shared",
         f"--prefix={directory / 'local'}", f"CC={gcc} {cross_bin}", f"AR={ar}",
         f"RANLIB={ranlib}", "CFLAGS=" + " ".join(["-O2", "-fno-tree-vectorize", *flags])], "libc.log")
    run(["make", "-j4", "lib/libc.a", "obj/crt/crt1.o", "obj/crt/crti.o", "obj/crt/crtn.o"], "libc.log")

    def build(name, inputs, compiler_runtime=None, scalar_memory=True, extra_flags=()):
        inputs = list(inputs)
        scalar_inputs = []
        if arch == "aarch64" and scalar_memory:
            # Use musl's own C implementations in place of its SIMD assembly.
            scalar_inputs = [musl / "src/string" / file for file in ("memcpy.c", "memset.c")]
        objects = []
        for source in inputs + scalar_inputs:
            scalar = ["-mgeneral-regs-only"] if source in scalar_inputs else []
            obj = name + "-" + source.with_suffix(".o").name
            run([gcc, cross_bin, "-O2", "-ffreestanding", "-fno-pie", "-fno-stack-protector",
                 "-fno-tree-loop-distribute-patterns", "-fno-tree-vectorize", *scalar, *flags, *extra_flags, "-nostdinc",
                 "-isystem", musl / f"arch/{arch}", "-isystem", musl / "arch/generic",
                 "-isystem", "obj/include", "-isystem", musl / "include",
                 "-D_DEFAULT_SOURCE", "-c", "-o", obj, source], name + ".log")
            objects.append(obj)
        fixture = directory / (name + ".elf")
        libs = [] if compiler_runtime is None else [compiler_runtime]
        run([binutils_dir / f"bin/{prefix}-ld", "--gc-sections", "-static", "-o", fixture,
             "obj/crt/crt1.o", "obj/crt/crti.o", *objects, "--start-group", "lib/libc.a", *libs,
             "--end-group", "obj/crt/crtn.o"], name + ".log")
        return fixture

    return build


def verify(executable, qemu, cpu, fixture):
    directory = fixture.parent
    inputs = {"input.bin": bytes(range(256)) * 9, "other.txt": b"independent second input\n"}
    staging = []
    for name, data in inputs.items():
        path = directory / name
        path.write_bytes(data)
        staging.extend(("--file", name, path))
    scenarios = [
        (("-u", "--", "input.bin", "other.txt", "input.bin"), 0,
         inputs["input.bin"] + inputs["other.txt"] + inputs["input.bin"], b""),
        (("unlisted", "other.txt"), 1, inputs["other.txt"], b"cat: operation failed\n"),
    ]
    for arguments, status, output, errors in scenarios:
        expected = (status, output, errors)
        # The reference runs only locally built programs on these local inputs.
        result = subprocess.run([qemu, "-cpu", cpu, fixture, *arguments], cwd=directory,
                                env={"LC_ALL": "C"}, capture_output=True, timeout=10)
        assert (result.returncode, result.stdout, result.stderr) == expected, result
        for backend in ("interpreter", "blocks", "native", "adaptive"):
            command = [executable, "--backend", backend, "--linux", *staging, fixture, *arguments]
            result = subprocess.run(command, capture_output=True, timeout=10)
            assert (result.returncode, result.stdout, result.stderr) == expected, result
    # The host file is present at the exact guest path, but no input was staged.
    result = subprocess.run([executable, "--linux", fixture, directory / "input.bin"],
                            capture_output=True, timeout=10)
    assert (result.returncode, result.stdout, result.stderr) == (1, b"", b"cat: operation failed\n")


def main(executable, rv_qemu, arm_qemu, archives, directory):
    verify_reference(rv_qemu)
    verify_reference(arm_qemu, AARCH64_SHA256)
    directory.mkdir(parents=True, exist_ok=True)
    musl, sbase = sources(archives, directory)
    tools = ROOT / "build-tools"
    for arch, cpu, qemu, compiler, binutils, flags in (
        ("riscv64", "rv64,c=true", rv_qemu, "cross", "binutils",
         ["-march=rv64imac", "-mabi=lp64", "-mno-relax"]),
        ("aarch64", AARCH64_CPU, arm_qemu, "arm", "arm",
         ["-march=armv8-a", "-mstrict-align", "-mno-outline-atomics"]),
    ):
        build = build_runtime(directory / arch, musl, arch, tools / compiler / "usr",
                              tools / binutils / "usr", flags)
        cat = [sbase / path for path in ("cat.c", "libutil/concat.c", "libutil/writeall.c")]
        fixture = build("cat", [*cat, ROOT / "tests/c_guest/cat-diagnostics.c"])
        verify(executable, qemu, cpu, fixture)
        print(f"{arch}: sbase cat matched both oracles and rejected unstaged host input")
        tls = build("tls", [ROOT / "tests/c_guest/static-tls.c"])
        commands = [[qemu, "-cpu", cpu, tls]]
        commands.extend([executable, "--backend", backend, "--linux", tls]
                        for backend in ("interpreter", "blocks", "native", "adaptive"))
        env = {"LC_ALL": "C"}
        if "ASAN_OPTIONS" in os.environ:
            env["ASAN_OPTIONS"] = os.environ["ASAN_OPTIONS"]
        for command in commands:
            result = subprocess.run(command, capture_output=True, timeout=10, env=env)
            assert (result.returncode, result.stdout, result.stderr) == (0, b"static TLS ok\n", b""), result
        print(f"{arch}: static TLS startup matched QEMU")


if __name__ == "__main__":
    main(*(Path(value).resolve() for value in sys.argv[1:]))
