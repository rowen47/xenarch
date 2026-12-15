"""Build stock musl dynamic fixtures and compare them with pinned QEMU."""

import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tarfile

from busybox_app import BUSYBOX_SHA256, SCENARIOS as BUSYBOX_CASES, build_busybox
from lua_app import LUA_RELEASE, LUA_SHA256, SCRIPT_DIR, verify as verify_lua
from qemu_gdb import AARCH64_SHA256, verify_reference
from runtime_app import BACKENDS, TARGETS, extract_runtime, inputs, scenarios, upstream, verify_archive
from sqlite_app import EXPECTED as SQLITE_EXPECTED, OPTIONS as SQLITE_OPTIONS, sqlite_source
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
          f"AR={tools / 'bin' / (prefix + '-ar')}", f"RANLIB={tools / 'bin' / (prefix + '-ranlib')}",
          "CFLAGS=" + " ".join(flags), f"LIBCC={libgcc}")
    build("make", "-j4", "lib/libc.so", "obj/crt/Scrt1.o", "obj/crt/crti.o", "obj/crt/crtn.o")
    suffix = "-sf" if target.arch == "riscv64" else ""
    interpreter = f"/lib/ld-musl-{target.arch}{suffix}.so.1"
    shutil.copyfile(work / "lib/libc.so", sysroot / interpreter.lstrip("/"))

    def compile_objects(name, sources, extra_flags=()):
        objects = []
        for index, source in enumerate(sources):
            obj = work / f"{name}-{index}.o"
            build(gcc, cross_bin, *flags, *extra_flags, "-fPIC", "-fno-stack-protector", "-nostdinc",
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

    def link(name, sources, deps=(), *, extra_flags=()):
        fixture = work / f"{name}.elf"
        build(ld, "-pie", "-z", "max-page-size=4096", "--dynamic-linker", interpreter, "-rpath-link", libdir,
              "-o", fixture, "obj/crt/Scrt1.o", "obj/crt/crti.o",
              *compile_objects(name, sources, extra_flags), *deps, *libc, libgcc, "obj/crt/crtn.o")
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
    misplaced = bytearray(image)
    misplaced[interp:interp + 56] = image[load:load + 56]
    misplaced[load:load + 56] = image[interp:interp + 56]
    fixture = work / "late-interpreter.elf"
    fixture.write_bytes(misplaced)
    reject(fixture, b"invalid PT_INTERP", loader)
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

    # Pin the current compatibility boundary without running an unknown loader.
    riscv = struct.unpack_from("<H", image, 18)[0] == 243
    glibc_name = b"/lib/ld-linux-riscv64-lp64d.so.1\0" if riscv else b"/lib/ld-linux-aarch64.so.1\0"
    glibc = bytearray(image)
    struct.pack_into("<Q", glibc, interp + 8, len(glibc))
    struct.pack_into("<QQ", glibc, interp + 32, len(glibc_name), len(glibc_name))
    fixture = work / "glibc-interpreter-policy.elf"
    fixture.write_bytes(glibc + glibc_name)
    reject(fixture, b"unsupported guest interpreter", loader)
    if riscv:
        hard_float = bytearray(image)
        struct.pack_into("<I", hard_float, 48, struct.unpack_from("<I", image, 48)[0] | 4)
        fixture = work / "rv64-hard-float-policy.elf"
        fixture.write_bytes(hard_float)
        reject(fixture, b"unsupported ELF type, architecture or ABI flags", loader)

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


def verify_cases(args, target, qemu, sysroot, interpreter, fixture, cases, staging=()):
    work = fixture.parent
    elf = fixture.read_bytes()
    table = struct.unpack_from("<Q", elf, 32)[0]
    entry_size, count = struct.unpack_from("<HH", elf, 54)
    for index in range(count):
        kind, _, offset, _, _, length = struct.unpack_from("<IIQQQQ", elf, table + index * entry_size)
        if kind == 3:  # PT_INTERP
            assert elf[offset:offset + length] == interpreter.encode() + b"\0", fixture
            break
    else:
        raise RuntimeError(f"{fixture.name} has no guest interpreter")
    loader = ["--file", interpreter, sysroot / interpreter.lstrip("/")]
    for argv, expected in cases:
        # Match argv[0] so original application diagnostics compare byte for byte.
        ref = outcome([qemu, "-cpu", target.cpu, "-L", sysroot, "-0", fixture.name, fixture, *argv], work)
        if isinstance(expected, int):
            assert ref[0] == expected, (target.arch, fixture.name, argv, ref)
        else:
            assert ref == expected, (target.arch, fixture.name, argv, ref)
        if args.reference_only:
            continue
        for backend in BACKENDS:
            command = [args.executable.resolve(), "--backend", backend, "--linux",
                       "--max-instructions", "50000000", *loader, *staging, fixture, *argv]
            actual = outcome(command, work)
            if actual != ref:
                raise RuntimeError((target.arch, fixture.name, argv, backend, actual, ref))
    oracle = "pinned QEMU" if args.reference_only else "all four backends matched pinned QEMU"
    print(f"{target.arch} {fixture.name}: {len(cases)} cases, {oracle}", flush=True)


def main(args):
    rv, arm = args.rv_qemu.resolve(), args.arm_qemu.resolve()
    verify_reference(rv)
    verify_reference(arm, AARCH64_SHA256)
    directory = args.directory.resolve()
    directory.mkdir(parents=True, exist_ok=True)
    musl = musl_source(args.archives, directory) if not args.reuse else None
    if args.sbase:
        sbase = directory / "sbase-0.1" if args.reuse else extract_source(
            args.archives, directory, "sbase-0.1",
            "86f6bb67bcc7df3ba7a3f11da72eaeb2cf58c23e9a35a7dbcd316395d934c634")
    if args.full:
        busybox = directory / "busybox-1.36.1"
        if not args.reuse:
            archive = args.packages / "busybox-1.36.1.tar.bz2"
            verify_archive(archive, BUSYBOX_SHA256)
            with tarfile.open(archive) as package:
                package.extractall(directory, filter="data")
            sqlite = sqlite_source(args.archives, directory)
            lua_dir = extract_source(args.archives, directory, LUA_RELEASE, LUA_SHA256) / "src"
            lua_files = sorted(path for path in lua_dir.glob("*.c") if path.name != "luac.c")
        else:
            sqlite, lua_files = directory, []
    for target, qemu in zip(TARGETS, (rv, arm), strict=True):
        work = directory / target.arch
        if args.reuse:
            sysroot = work / "root"
            arch = "riscv64-sf" if target.arch == "riscv64" else target.arch
            interpreter = f"/lib/ld-musl-{arch}.so.1"

            def link(name, _sources, _deps=(), *, extra_flags=()):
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
            (link("runtime-loading", [fixtures / "runtime-loading.c"]), [],
             b"before dlopen\nleaf init\nchain init\nafter dlclose\nruntime loading: ok\nchain fini\n",
             ["/lib/libchain.so", "/lib/libleaf.so"]),
        ]
        for fixture, argv, expected, libraries in cases:
            staged = []
            for guest in libraries:
                host = sysroot / guest.lstrip("/") if guest.startswith("/") else work / guest
                staged.extend(("--file", guest, host))
            verify_cases(args, target, qemu, sysroot, interpreter, fixture, [(argv, (0, expected, b""))], staged)
        if args.sbase:
            staging = inputs(work)
            for name, files in upstream(sbase):
                verify_cases(args, target, qemu, sysroot, interpreter, link(name, files),
                             scenarios()[name], staging)
        if args.full:
            image = link("sqlite-memory", [sqlite / "sqlite3.c", SCRIPT_DIR / "sqlite-memory.c"],
                         extra_flags=(f"-I{sqlite}", *SQLITE_OPTIONS))
            verify_cases(args, target, qemu, sysroot, interpreter, image, [((), SQLITE_EXPECTED)])
            lua = link("lua", lua_files)
            process_probe = link("lua-process", [SCRIPT_DIR / "lua-process.c"])
            verify_lua(args.executable.resolve(), qemu, target, lua, process_probe, sysroot=sysroot,
                       staged_loader=("--file", interpreter, sysroot / interpreter.lstrip("/")),
                       reference_only=args.reference_only)
            box_dir = directory / f"busybox-{target.arch}"
            app = box_dir / "busybox" if args.reuse else build_busybox(
                target, busybox, box_dir, work, args.packages.resolve(), dynamic_interpreter=interpreter)
            verify_cases(args, target, qemu, sysroot, interpreter, app, BUSYBOX_CASES, inputs(box_dir))
        if not args.reference_only:
            verify_rejections(args.executable.resolve(), work, sysroot, interpreter)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("executable", "rv_qemu", "arm_qemu", "archives", "packages", "directory"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--reference-only", action="store_true")
    parser.add_argument("--sbase", action="store_true")
    parser.add_argument("--full", action="store_true", help="include Lua, SQLite and BusyBox")
    parser.add_argument("--reuse", action="store_true", help="verify existing build fixtures")
    main(parser.parse_args())
