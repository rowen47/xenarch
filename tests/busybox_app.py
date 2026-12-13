"""Build and check selected applets from a small, pinned static BusyBox."""

import argparse
import os
from pathlib import Path
import resource
import shlex
import signal
import subprocess
import tarfile

from guest_toolchain import ROOT
from qemu_gdb import AARCH64_SHA256, verify_reference
from runtime_app import BACKENDS, TARGETS, extract_runtime, inputs, outcome, verify_archive
from static_app import build_runtime

BUSYBOX_SHA256 = "b8cc24c9574d809e7279c3be349795c5d5ceb6fdf19ca709f80cde50e47de314"
UAPI = {
    "riscv64": ("rv-uapi.deb", "d21675d3b0b8865733f03eb50408d776d8d8da4ec71409ac7238ffeaf08b56bc"),
    "aarch64": ("arm-uapi.deb", "6a5a00b8ba8de66862e05493def87a5cbbb23b949601e45a5e3cbde56505cb6b"),
}
APPLETS = ("ECHO", "CAT", "CKSUM")


def build_busybox(target, source, work, runtime, packages, stock_arm):
    work.mkdir(parents=True, exist_ok=True)
    tools = ROOT / "build-tools"
    prefix = target.arch + "-linux-gnu"
    compiler = tools / target.compiler / "usr"
    binutils = tools / target.binutils / "usr"
    env = dict(os.environ, LC_ALL="C", TMPDIR=str(work),
               LD_LIBRARY_PATH=str(binutils / "lib/x86_64-linux-gnu"))
    # Xenarch's recursive sanitizer build passes host linker flags via make.
    for name in ("MAKEFLAGS", "MAKEOVERRIDES", "MFLAGS", "CFLAGS", "CPPFLAGS", "LDFLAGS"):
        env.pop(name, None)

    def run(args, input_bytes=None):
        with (work / "busybox.log").open("ab") as log:
            subprocess.run(args, env=env, check=True, timeout=300, cwd=work,
                           stdout=log, stderr=subprocess.STDOUT, input=input_bytes)

    local = runtime / "local"
    run(["make", "-C", runtime, "-j4", "install"])
    uapi, digest = UAPI[target.arch]
    verify_archive(packages / uapi, digest)
    headers = work / "uapi"
    run(["dpkg-deb", "-x", packages / uapi, headers])

    lib = work / "compiler-runtime"
    lib.mkdir(exist_ok=True)
    rv = target.arch == "riscv64"
    suffix = "" if rv else "S"
    compiler_files = ("libgcc.a", f"crtbegin{suffix}.o", f"crtend{suffix}.o")
    lib_base = Path(target.libgcc).parent
    extract_runtime(packages / target.package, target.checksum,
                    {str(lib_base / file): lib / file for file in compiler_files})

    musl = runtime.parent / "musl-1.2.5"
    spec_text = subprocess.check_output(["sh", musl / "tools/musl-gcc.specs.sh",
                                         local / "include", local / "lib",
                                         f"/lib/ld-musl-{target.arch}.so.1"], text=True)
    spec_text = spec_text.replace("Scrt1.o", "crt1.o")
    if rv:
        spec_text = spec_text.replace("crtbeginS.o", "crtbegin.o").replace("crtendS.o", "crtend.o")
    specs = work / "musl.specs"
    specs.write_text(spec_text)

    command = [str(compiler / f"bin/{prefix}-gcc-13"), *target.flags, "-fno-pie", "-no-pie",
               f"-B{binutils}/{prefix}/bin/", f"-B{lib}/", f"-L{lib}",
               "-isystem", str(headers / f"usr/{prefix}/include"), f"-specs={specs}"]
    wrapper = work / "cc"
    script = "#!/bin/sh\n"
    if not rv and not stock_arm:
        # The unmodified generic musl routines were also linked by runtime-app.
        memory = shlex.join([str(runtime / f"runtime-{name}.o") for name in ("memcpy", "memset")])
        script += (f'for arg do\n  if [ "$arg" = busybox_unstripped ]; then\n'
                   f'    set -- "$@" {memory}\n    break\n  fi\ndone\n')
    wrapper.write_text(script + shlex.join(command) + ' "$@"\n')
    wrapper.chmod(0o700)

    make = ["make", "-C", source, f"O={work}"]
    run([*make, "allnoconfig"])
    config = work / ".config"
    original = config.read_text().splitlines()
    enable = ("STATIC", "BUSYBOX", "SH_IS_NONE", "BASH_IS_NONE", *APPLETS)
    settings = {f"# CONFIG_{name} is not set": f"CONFIG_{name}=y" for name in enable}
    settings.update({"CONFIG_SH_IS_ASH=y": "# CONFIG_SH_IS_ASH is not set",
                     "CONFIG_BASH_IS_ASH=y": "# CONFIG_BASH_IS_ASH is not set"})
    config.write_text("\n".join(settings.get(line, line) for line in original) + "\n")
    run([*make, "oldconfig"], input_bytes=b"\n" * 2048)
    actual_config = set(config.read_text().splitlines())
    missing = {f"CONFIG_{name}=y" for name in enable} - actual_config
    assert not missing, missing
    run([*make, "-j4", f"CC={wrapper}", f"CROSS_COMPILE={binutils}/bin/{prefix}-"])
    return work / "busybox"


def verify_guard(executable, qemu, target, runtime):
    tools = ROOT / "build-tools"
    musl = runtime.parent / "musl-1.2.5"
    build = build_runtime(runtime, musl, target.arch, tools / target.compiler / "usr",
                          tools / target.binutils / "usr", target.flags)
    image = build("heap-guard", [ROOT / "tests/c_guest/heap-guard.c"], runtime / "libgcc.a")
    status, output, _ = outcome([qemu, "-cpu", target.cpu, image], runtime)
    assert (status, output) == (-signal.SIGSEGV, b"guard installed\n"), (status, output)
    for backend in BACKENDS:
        status, output, errors = outcome([executable, "--backend", backend, "--linux", image], runtime)
        assert (status, output) == (125, b"guard installed\n") and b"store-access-fault" in errors


def main(args):
    verify_reference(args.rv_qemu)
    verify_reference(args.arm_qemu, AARCH64_SHA256)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    archive = args.packages / "busybox-1.36.1.tar.bz2"
    verify_archive(archive, BUSYBOX_SHA256)
    args.directory.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive) as package:
        package.extractall(args.directory, filter="data")
    source = args.directory / "busybox-1.36.1"
    for target, qemu in zip(TARGETS, (args.rv_qemu, args.arm_qemu), strict=True):
        if args.stock_arm and target.arch != "aarch64":
            continue
        runtime = args.runtime / target.arch
        work = args.directory / (target.arch + ("-stock" if args.stock_arm else ""))
        app = build_busybox(target, source, work, runtime, args.packages, args.stock_arm)
        staging = inputs(work)
        for arguments in (("echo", "xenarch"), ("cat", "payload.bin", "other.txt"),
                          ("cksum", "payload.bin", "other.txt")):
            expected = outcome([qemu, "-cpu", target.cpu, app.name, *arguments], work)
            assert expected[0] == 0, (arguments, expected)
            for backend in BACKENDS:
                actual = outcome([args.executable, "--backend", backend, "--linux", *staging,
                                  app, *arguments], work)
                assert actual == expected, (target.arch, arguments, backend, actual[0], actual[2])
            print(f"{target.arch}: BusyBox {arguments[0]} matched QEMU on all three backends", flush=True)
        verify_guard(args.executable, qemu, target, runtime)
        print(f"{target.arch}: heap guard fault matched the QEMU outcome", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("executable", "rv_qemu", "arm_qemu", "runtime", "packages", "directory"):
        parser.add_argument(field, type=lambda value: Path(value).resolve())
    parser.add_argument("--stock-arm", action="store_true", help="reproduce the stock AArch64 SIMD blocker")
    main(parser.parse_args())
