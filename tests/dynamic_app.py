"""Build stock musl dynamic fixtures and compare them with pinned QEMU."""

import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess

from qemu_gdb import AARCH64_SHA256, verify_reference
from runtime_app import BACKENDS, TARGETS, extract_runtime, upstream
from static_app import ROOT, extract_source, musl_source


def run_build(target, musl, packages, work):
    work.mkdir(parents=True, exist_ok=True)
    sysroot = work / "root"
    libdir = sysroot / "lib"
    libdir.mkdir(parents=True, exist_ok=True)
    libgcc = work / "libgcc.a"
    extract_runtime(packages / target.package, target.checksum, {target.libgcc: libgcc})
    compiler = ROOT / "build-tools" / target.compiler / "usr"
    tools = ROOT / "build-tools" / target.binutils / "usr"
    prefix = f"{target.arch}-linux-gnu"
    gcc = compiler / "bin" / f"{prefix}-gcc-13"
    cross_bin = f"-B{tools}/{prefix}/bin/"
    flags = ["-O2", "-fno-tree-vectorize", *target.flags]

    def build(*args):
        env = dict(os.environ, LC_ALL="C", TMPDIR=str(work),
                   LD_LIBRARY_PATH=str(tools / "lib/x86_64-linux-gnu"))
        with (work / "build.log").open("ab") as log:
            subprocess.run(args, cwd=work, env=env, check=True, timeout=300,
                           stdout=log, stderr=subprocess.STDOUT)

    build(musl / "configure", f"--target={target.arch}-linux-musl",
          f"--prefix={work / 'local'}", f"CC={gcc} {cross_bin}",
          "CFLAGS=" + " ".join(flags), f"LIBCC={libgcc}")
    build("make", "-j4", "lib/libc.so", "obj/crt/Scrt1.o", "obj/crt/crti.o", "obj/crt/crtn.o")
    suffix = "-sf" if target.arch == "riscv64" else ""
    interpreter = f"/lib/ld-musl-{target.arch}{suffix}.so.1"
    shutil.copyfile(work / "lib/libc.so", sysroot / interpreter.lstrip("/"))

    def compile_objects(name, sources):
        objects = []
        for index, source in enumerate(sources):
            obj = work / f"{name}-{index}.o"
            build(gcc, cross_bin, *flags, "-fPIC", "-fno-stack-protector", "-nostdinc",
                  "-isystem", musl / "arch" / target.arch, "-isystem", musl / "arch/generic",
                  "-isystem", "obj/include", "-isystem", musl / "include",
                  "-D_DEFAULT_SOURCE", "-c", "-o", obj, source)
            objects.append(obj)
        return objects

    ld = tools / "bin" / f"{prefix}-ld"
    libc = ["-L", work / "lib", "-l:libc.so"]
    fixtures = ROOT / "tests/c_guest/dynamic"
    for name, deps in (("leaf", []), ("chain", [libdir / "libleaf.so"])):
        output = f"lib{name}.so"
        build(ld, "-shared", "-z", "max-page-size=4096", "-soname", output, "-o", libdir / output,
              *compile_objects(name, [fixtures / f"{name}.c"]), *deps, *libc, libgcc)

    def link(name, sources, deps=()):
        fixture = work / f"{name}.elf"
        build(ld, "-pie", "-z", "max-page-size=4096", "--dynamic-linker", interpreter, "-rpath-link", libdir,
              "-o", fixture, "obj/crt/Scrt1.o", "obj/crt/crti.o",
              *compile_objects(name, sources), *deps, *libc, libgcc, "obj/crt/crtn.o")
        return fixture

    return sysroot, interpreter, link


def outcome(command, work):
    env = {"LC_ALL": "C"}
    if "ASAN_OPTIONS" in os.environ:
        env["ASAN_OPTIONS"] = os.environ["ASAN_OPTIONS"]
    result = subprocess.run(command, cwd=work, env=env, capture_output=True, timeout=20)
    return result.returncode, result.stdout, result.stderr


def verify_rejections(executable, work, sysroot, interpreter):
    startup = work / "startup.elf"
    loader = sysroot / interpreter.lstrip("/")
    command = [executable, "--linux", "--max-instructions", "1000000"]

    def reject(fixture, diagnostic, staged=None):
        files = ["--file", interpreter, staged] if staged else []
        actual = outcome([*command, *files, fixture, "guest"], work)
        if actual[:2] != (125, b"") or diagnostic not in actual[2]:
            raise RuntimeError((fixture, diagnostic, actual))

    reject(startup, b"guest interpreter was not staged")
    invalid_loader = work / "invalid-loader.elf"
    image = bytearray(loader.read_bytes())
    struct.pack_into("<H", image, 18, 62)  # EM_X86_64
    invalid_loader.write_bytes(image)
    reject(startup, b"unsupported ELF type, architecture or ABI flags", invalid_loader)

    image = startup.read_bytes()
    offset = struct.unpack_from("<Q", image, 32)[0]
    headers = [offset + 56 * i for i in range(struct.unpack_from("<H", image, 56)[0])]
    interp = next(p for p in headers if struct.unpack_from("<I", image, p)[0] == 3)
    load = next(p for p in headers if struct.unpack_from("<I", image, p)[0] == 1)
    for field, code, value, diagnostic in (
        (interp + 8, "<Q", len(image), b"invalid PT_INTERP"),
        (struct.unpack_from("<Q", image, interp + 8)[0] + 1, "<B", ord("x"), b"unsupported guest interpreter"),
        (24, "<Q", (1 << 64) - 1, b"entry overflows"),
        (load + 16, "<Q", (1 << 64) - 4096, b"segment address overflows"),
    ):
        malformed = bytearray(image)
        struct.pack_into(code, malformed, field, value)
        fixture = work / f"malformed-{field}.elf"
        fixture.write_bytes(malformed)
        reject(fixture, diagnostic, loader)

    chain = sysroot / "lib/libchain.so"
    source = sysroot / "lib/libleaf.so"
    invalid = work / "invalid-leaf.so"
    data = bytearray(source.read_bytes())
    struct.pack_into("<H", data, 18, 62)
    invalid.write_bytes(data)
    files = ["--file", interpreter, loader, "--file", "/lib/libchain.so", chain]
    fixture = work / "dependencies.elf"
    for leaf in ([], ["--file", "/lib/libleaf.so", invalid]):
        actual = outcome([*command, *files, *leaf, fixture], work)
        if actual[:2] != (127, b"") or b"Error loading shared library libleaf.so" not in actual[2]:
            raise RuntimeError((leaf, actual))


def main(args):
    rv, arm = args.rv_qemu.resolve(), args.arm_qemu.resolve()
    verify_reference(rv)
    verify_reference(arm, AARCH64_SHA256)
    directory = args.directory.resolve()
    directory.mkdir(parents=True, exist_ok=True)
    musl = musl_source(args.archives, directory) if not args.reuse else None
    for target, qemu in zip(TARGETS, (rv, arm), strict=True):
        work = directory / target.arch
        if args.reuse:
            sysroot = work / "root"
            arch = "riscv64-sf" if target.arch == "riscv64" else target.arch
            interpreter = f"/lib/ld-musl-{arch}.so.1"

            def link(name, _sources, _deps=()):
                return work / f"{name}.elf"
        else:
            sysroot, interpreter, link = run_build(target, musl, args.packages.resolve(), work)
        fixtures = ROOT / "tests/c_guest/dynamic"
        (work / "mapping.bin").write_bytes(bytes(4096) + bytes([42]) * 17)
        cases = [
            (link("startup", [fixtures / "startup.c"]), ["guest"], b"dynamic startup: guest\n", []),
            (link("dependencies", [fixtures / "main.c"], [sysroot / "lib/libchain.so"]), [],
             b"leaf init\nchain init\nmain: 8 17 42\nchain fini\n",
             ["/lib/libchain.so", "/lib/libleaf.so"]),
            (link("mapping", [fixtures / "mapping.c"]), [], b"dynamic mapping: ok\n", ["mapping.bin"]),
        ]
        if args.sbase:
            sbase = directory / "sbase-0.1" if args.reuse else extract_source(args.archives, directory, "sbase-0.1",
                                   "86f6bb67bcc7df3ba7a3f11da72eaeb2cf58c23e9a35a7dbcd316395d934c634")
            name, sources = next((name, sources) for name, sources in upstream(sbase) if name == "cat")
            (work / "input.txt").write_bytes(b"upstream dynamic cat\n")
            cases.append((link(name, sources), ["input.txt"], b"upstream dynamic cat\n", ["input.txt"]))
        for fixture, argv, expected, libraries in cases:
            ref = outcome([qemu, "-cpu", target.cpu, "-L", sysroot, fixture, *argv], work)
            if ref != (0, expected, b""):
                raise RuntimeError((target.arch, fixture.name, "QEMU", ref))
            if args.reference_only:
                print(f"{target.arch} {fixture.name}: pinned QEMU matched", flush=True)
                continue
            staged = []
            for guest in [interpreter, *libraries]:
                host = sysroot / guest.lstrip("/") if guest.startswith("/") else work / guest
                staged.extend(("--file", guest, host))
            for backend in BACKENDS:
                command = [args.executable.resolve(), "--backend", backend, "--linux",
                           "--max-instructions", "10000000", *staged, fixture, *argv]
                actual = outcome(command, work)
                if actual != ref:
                    raise RuntimeError((target.arch, fixture.name, backend, actual, command))
            print(f"{target.arch} {fixture.name}: all four backends matched pinned QEMU", flush=True)
        if not args.reference_only:
            verify_rejections(args.executable.resolve(), work, sysroot, interpreter)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("executable", "rv_qemu", "arm_qemu", "archives", "packages", "directory"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--reference-only", action="store_true")
    parser.add_argument("--sbase", action="store_true")
    parser.add_argument("--reuse", action="store_true", help="verify existing build fixtures")
    main(parser.parse_args())
