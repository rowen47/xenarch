"""Cross-build the upstream Lua CLI and compare controlled executions to QEMU."""

from pathlib import Path
import sys

from guest_toolchain import ROOT
from qemu_gdb import AARCH64_SHA256, verify_reference
from runtime_app import BACKENDS, TARGETS, extract_runtime, outcome
from static_app import build_runtime, extract_source, musl_source

LUA_RELEASE = "lua-5.4.9"
LUA_SHA256 = "2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6"
SCRIPT_DIR = ROOT / "tests/c_guest"
FILES = {"fixture.txt": b"staged input\nsecond line\n", "module.lua": b'return "staged module"\n'}


def verify(executable, qemu, target, lua, process_probe, *, sysroot=None, staged_loader=(),
           reference_only=False):
    work = lua.parent
    scripts = ("lua-runtime.lua", "lua-numeric.lua")
    files = {**FILES, **{name: (SCRIPT_DIR / name).read_bytes() for name in scripts}}
    staging = list(staged_loader)
    for name, contents in files.items():
        path = work / name
        path.write_bytes(contents)
        staging.extend(("--file", name, path))
    cases = (
        (lua, ("-E", "-e", "print(1 + 2)"), (0, b"3\n", b"")),
        (lua, ("-E", "lua-runtime.lua", "xenarch"),
         (0, b"recursion\t144\ttable\t2799\nstrings and coroutines\t42\tdone\n"
             b"staged files ok\nallocation and collection ok\n", b"")),
        (lua, ("-E", "-e", "os.exit(7)"), (7, b"", b"")),
        (lua, ("-E", "lua-numeric.lua"), (0, b"numeric 18.75 3.00 1.50 62\n", b"")),
        (process_probe, (), (0, b"", b"")),
    )
    reference_args = ["-L", sysroot] if sysroot is not None else []
    for program, args, expected in cases:
        reference = outcome([qemu, "-cpu", target.cpu, *reference_args, program, *args], work)
        assert reference == expected, (target.arch, args, reference, expected)
        for backend in () if reference_only else BACKENDS:
            command = [executable, "--backend", backend, "--max-instructions", "30000000", "--linux"]
            actual = outcome([*command, *staging, program, *args], work)
            assert actual == expected, (target.arch, backend, args, actual, expected)

    if reference_only:
        print(f"{target.arch}: upstream {LUA_RELEASE} matched pinned QEMU", flush=True)
        return
    # Run denial cases only through Xenarch. QEMU has the real Linux filesystem.
    denied = ('assert(not io.open("unstaged.lua", "r")); '
              'assert(not io.open("fixture.txt", "w")); print("access denied")')
    (work / "unstaged.lua").write_text('error("this host fixture was never staged")\n')
    for backend in BACKENDS:
        command = [executable, "--backend", backend, "--linux", *staging, lua, "-E", "-e"]
        assert outcome([*command, denied], work) == (0, b"access denied\n", b"")
        status, stdout, stderr = outcome([*command, 'os.execute("exit 0")'], work)
        assert (status, stdout) == (125, b"") and b"unsupported-syscall" in stderr, (status, stdout, stderr)
        status, stdout, stderr = outcome([*command, 'io.popen("printf denied")'], work)
        assert (status, stdout) == (1, b"") and b"'popen' not supported" in stderr, (status, stdout, stderr)
    assert (work / "fixture.txt").read_bytes() == FILES["fixture.txt"]
    print(f"{target.arch}: upstream {LUA_RELEASE} matched QEMU on all backends, with staged I/O only", flush=True)


def main(executable, rv_qemu, arm_qemu, archives, packages, directory):
    verify_reference(rv_qemu)
    verify_reference(arm_qemu, AARCH64_SHA256)
    directory.mkdir(parents=True, exist_ok=True)
    musl = musl_source(archives, directory)
    sources = extract_source(archives, directory, LUA_RELEASE, LUA_SHA256) / "src"
    sources = sorted(source for source in sources.glob("*.c") if source.name != "luac.c")
    tools = ROOT / "build-tools"
    for target, qemu in zip(TARGETS, (rv_qemu, arm_qemu), strict=True):
        work = directory / target.arch
        build = build_runtime(work, musl, target.arch, tools / target.compiler / "usr",
                              tools / target.binutils / "usr", target.flags)
        libgcc = work / "libgcc.a"
        extract_runtime(packages / target.package, target.checksum, {target.libgcc: libgcc})
        lua = build("lua", sources, libgcc, scalar_memory=False)
        probe = build("lua-process", [SCRIPT_DIR / "lua-process.c"], libgcc, scalar_memory=False)
        verify(executable, qemu, target, lua, probe)


if __name__ == "__main__":
    main(*(Path(value).resolve() for value in sys.argv[1:]))
