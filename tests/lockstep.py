"""Generate and compare controlled guest sequences instruction by instruction."""

import argparse
from dataclasses import dataclass, replace
import errno
import json
from pathlib import Path
import random
import resource
import struct
import subprocess
import sys

from fixtures import DATA, ECALL, MASK, TEXT, addi, branch, elf, immediate, lui, register, store, terminate, write
from qemu_gdb import (
    CPU, REFERENCE_SHA256, REFERENCE_VERSION, ConnectionClosed, exception_dump, reference, verify_reference,
)

NOP = 0x00000013
MEMORY_SIZE = 512
STEPS = 1024
EDGE = (0, 1, MASK, 1 << 63, (1 << 63) - 1, 1 << 31, (1 << 31) - 1, 32, 63, 64)
SIGNALS = {
    "illegal-instruction": {4},
    "breakpoint": {5},
    "instruction-address-misaligned": {4, 10},
    "instruction-access-fault": {11},
    "load-access-fault": {11},
    "store-access-fault": {11},
}


@dataclass(frozen=True)
class Case:
    name: str
    body: tuple
    seed: int = 0
    terminal: bool = False
    policy: str | None = None

    def data(self):
        rng = random.Random(self.seed)
        return struct.pack("<64Q", *EDGE, *(rng.getrandbits(64) for _ in range(64 - len(EDGE))))

    def setup(self):
        # Normalize the Linux loader's SP before comparing it architecturally.
        return [lui(2, DATA), lui(31, DATA)] + [
            immediate(0x03, rd, 3, 31, 8 * ((rd - 1) % 64)) for rd in range(1, 31) if rd != 2
        ]

    def words(self):
        suffix = [] if self.terminal else write(1, 16, 31) + terminate(37)
        return self.setup() + list(self.body) + suffix


def jal(rd, offset):
    offset %= 1 << 21
    return ((offset & 0x100000) << 11 | (offset & 0x7fe) << 20 | (offset & 0x800) << 9 |
            offset & 0xff000 | rd << 7 | 0x6f)


def generated_i(seed):
    rng = random.Random(seed)
    words = []
    for _ in range(80):
        rd, rs1, rs2 = (rng.randrange(31) for _ in range(3))
        kind = rng.randrange(9)
        f3 = rng.randrange(8)
        if kind == 0:
            f7 = rng.choice((0, 32)) if f3 in (0, 5) else 0
            words.append(register(0x33, rd, f3, rs1, rs2, f7))
        elif kind == 1:
            f3 = rng.choice((0, 1, 5))
            f7 = rng.choice((0, 32)) if f3 != 1 else 0
            words.append(register(0x3b, rd, f3, rs1, rs2, f7))
        elif kind in (2, 3):
            opcode, width = (0x13, 64) if kind == 2 else (0x1b, 32)
            if width == 32:
                f3 = rng.choice((0, 1, 5))
            imm = rng.choice((0, 1, -1, -2048, 2047, rng.randrange(-2048, 2048)))
            if f3 in (1, 5):
                imm = imm % width | (0x400 if f3 == 5 and rng.randrange(2) else 0)
            words.append(immediate(opcode, rd, f3, rs1, imm))
        elif kind in (4, 5):
            width = 1 << (f3 & 3)
            offset = rng.randrange(MEMORY_SIZE // width) * width
            words.append(store(f3 & 3, rs2, 31, offset) if kind == 4 else
                         immediate(0x03, rd, f3 % 7, 31, offset if f3 < 7 else offset & ~7))
        elif kind in (6, 7):
            if kind == 6:
                words.append(branch(rng.choice((0, 1, 4, 5, 6, 7)), rs1, rs2, 8))
            else:
                words.append(jal(rd, 8))
            words.append(addi(rd, rs1, 42))
        else:
            words.append(rng.randrange(2**20) & 0xfffff000 | rd << 7 |
                         rng.choice((0x17, 0x37)))
    return Case(f"rv64i-{seed:016x}", tuple(words), seed)


def generated_m(seed):
    rng = random.Random(seed)
    words = []
    for opcode, functions in ((0x33, range(8)), (0x3b, (0, 4, 5, 6, 7))):
        for f3 in functions:
            for left, right in ((3, 0), (2, 0), (3, 2), (5, 2), (2, 2), (5, 5),
                                (rng.randrange(64), rng.randrange(64))):
                words += [immediate(0x03, 4, 3, 31, left * 8), immediate(0x03, 5, 3, 31, right * 8)]
                words.append(register(opcode, rng.choice((0, 4, 5, 6)), f3, 4, 5, 1))
                words.append(store(3, 6, 31, 504))
    return Case(f"rv64m-{seed:016x}", tuple(words), seed)


def directed():
    # The loop branches backwards three times. JALR uses an odd input address.
    yield Case("control", (
        addi(5, 0, 4), addi(5, 5, -1), branch(1, 5, 0, -4), 0x00000317,
        immediate(0x67, 6, 0, 6, 13), addi(5, 0, 99), 0x0ff0000f, 0x8330000f,
    ))
    yield Case("illegal", (0xffffffff,), terminal=True)
    yield Case("breakpoint", (0x00100073,), terminal=True)
    yield Case("unaligned-jump", (jal(4, 2),), terminal=True)
    yield Case("unaligned-branch", (branch(0, 0, 0, 2),), terminal=True)
    yield Case("fetch-unmapped", (lui(5, 0x40000), immediate(0x67, 4, 0, 5, 0)), terminal=True)
    yield Case("load-unmapped", (lui(5, 0x40000), immediate(0x03, 4, 3, 5, 0)), terminal=True)
    yield Case("store-rx", (lui(5, TEXT), store(3, 6, 5, 0)), terminal=True)
    yield Case("misaligned-load-policy", (immediate(0x03, 4, 3, 31, 1),), policy="load-address-misaligned")
    yield Case("misaligned-store-policy", (store(3, 6, 31, 1),), policy="store-address-misaligned")
    yield Case("unknown-syscall-policy", (addi(17, 0, 2047), ECALL), policy="unsupported-syscall")
    yield Case("syscall-errors", tuple(write(-1, 1, 31) + write(1, 5, 0) + write(2, 2, 31)))


def fields(xenarch, qemu, initial=False):
    changes = {}
    for key in ("pc", "memory"):
        if key in qemu and xenarch[key] != qemu[key]:
            changes[key] = [xenarch[key], qemu[key]]
    registers = {f"x{i}": [left, right] for i, (left, right) in
                 enumerate(zip(xenarch["registers"], qemu["registers"], strict=True))
                 if left != right and not (initial and i == 2)}
    if registers:
        changes["registers"] = registers
    return changes


def safe_boundary(word, state, fault):
    """Only permit known fixture instructions and allowlisted reference syscalls."""
    if word is None:
        return state["pc"] == 0x40000 and fault and fault["cause"] == "instruction-access-fault"
    if word != ECALL:
        return True
    registers = state["registers"]
    if registers[17] in (93, 94, 2047):
        return True
    if registers[17] == 64:
        fd, address, size = registers[10:13]
        return (fd in (1, 2, MASK) and size <= MEMORY_SIZE and
                (address == 0 or DATA <= address <= DATA + MEMORY_SIZE - size))
    return False


def compare(case, fixture, probe, qemu, directory, backend):
    words = case.words()
    fixture.write_bytes(elf(words, case.data()))
    fixture.chmod(0o700)
    run = subprocess.run([probe, fixture, str(DATA), str(MEMORY_SIZE), str(STEPS), backend],
                         capture_output=True, check=True, timeout=8)
    states = [json.loads(line) for line in run.stdout.splitlines()]
    totals = {"steps": 0, "exits": 0, "faults": 0, "policy": 0, "syscalls": 0, "memory_changes": 0,
              "native_steps": 0}
    captured = {1: bytearray(), 2: bytearray()}
    with reference(qemu, fixture, directory) as (rsp, process):
        old = rsp.state(DATA, MEMORY_SIZE)
        if changes := fields(states[0], old, initial=True):
            return {"pc": old["pc"], "step": 0, "differences": changes}, totals
        for step, actual in enumerate(states[1:], start=1):
            before = states[step - 1]
            pc = before["pc"]
            index = (pc - TEXT) // 4
            word = words[index] if 0 <= index < len(words) else None
            if not safe_boundary(word, old, actual["fault"]):
                return {"pc": pc, "step": step, "differences": {"unsafe-reference-boundary": old}}, totals
            try:
                stop = rsp.step()
                done = stop["kind"] in "WX"
                expected = None if done else rsp.state(DATA, MEMORY_SIZE)
            except ConnectionClosed:
                _, stderr = process.communicate(timeout=3)
                stop, expected = exception_dump(stderr)
                if stop is None:
                    raise RuntimeError(f"{case.name} at 0x{pc:x}: QEMU closed GDB: {stderr!r}")
                done = True
            differences = {}
            cause = actual["fault"]["cause"] if actual["fault"] else None
            for fd, data in actual["output"]:
                captured[fd].extend(bytes.fromhex(data))
            if word == ECALL:
                totals["syscalls"] += 1
            if case.policy and index == len(case.setup()) + len(case.body) - 1:
                observed = expected is not None and stop["code"] == 5 and expected["pc"] == pc + 4
                if case.policy == "unsupported-syscall":
                    observed = observed and expected["registers"][10] == (-errno.ENOSYS & MASK)
                value = 2047 if case.policy == "unsupported-syscall" else DATA + 1
                if (observed and cause == case.policy and actual["fault"]["value"] == value and
                        actual["retired"] == 0 and not fields(before, actual)):
                    totals["policy"] += 1
                    return None, totals
                differences["profile-policy"] = [case.policy, cause, stop, expected]
            elif actual["exit"] is not None:
                totals["exits"] += 1
                if stop != {"kind": "W", "code": actual["exit"]} or actual["retired"] != 1:
                    differences["exit"] = [actual["exit"], actual["retired"], stop]
                if done:
                    stdout, stderr = process.communicate(timeout=3)
                    if process.returncode != actual["exit"]:
                        differences["process-status"] = [actual["exit"], process.returncode]
                    if (stdout, stderr) != (captured[1], captured[2]):
                        differences["syscall-output"] = [
                            [value.hex() for value in captured.values()], [stdout.hex(), stderr.hex()]
                        ]
            elif cause:
                signals = SIGNALS.get(cause, set())
                # QEMU 8.2 user-mode aborts for IALIGN violations and dumps state.
                # Its CPU exception 0 is the architectural instruction-address trap.
                matches = (not done and stop["code"] in signals) or (
                    cause == "instruction-address-misaligned" and stop == {"kind": "exception", "code": 0}
                )
                if not matches or actual["retired"] != 0:
                    differences["trap"] = [actual["fault"], actual["retired"], stop]
                # GDB stop packets omit tval. The directed operands provide a separate oracle.
                fault_value = {
                    "illegal": 0xffffffff, "breakpoint": pc, "unaligned-jump": pc + 2,
                    "unaligned-branch": pc + 2, "fetch-unmapped": 0x40000, "load-unmapped": 0x40000,
                    "store-rx": TEXT,
                }.get(case.name)
                if fault_value is not None and actual["fault"]["value"] != fault_value:
                    differences["fault-value"] = [actual["fault"]["value"], fault_value]
                totals["faults"] += 1
            else:
                if done or stop["code"] != 5 or actual["retired"] != 1:
                    differences["retirement"] = [actual["retired"], stop]
                totals["steps"] += 1
                totals["native_steps"] += actual["native_retired"]
                totals["memory_changes"] += actual["memory"] != before["memory"]
            if expected is not None:
                differences.update(fields(actual, expected))
            if differences:
                return {"pc": pc, "step": step, "word": word, "differences": differences,
                        "xenarch": actual, "qemu": expected, "qemu_stop": stop}, totals
            if actual["exit"] is not None or cause:
                return None, totals
            old = expected
    return {"pc": states[-1]["pc"], "step": STEPS, "differences": {"fixture-did-not-stop": []}}, totals


def mismatch_signature(mismatch):
    differences = mismatch["differences"]
    return mismatch["pc"], set(differences), set(differences.get("registers", {}))


def minimize(case, mismatch, verify, max_trials=32):
    """Delta-debug by replacing words with NOPs, preserving branch displacements."""
    active = [i for i, word in enumerate(case.body) if word != NOP]
    width, trials = 2, 0
    signature = mismatch_signature(mismatch)
    # Preserve fixed JALR and fault setup to keep all reruns inside the controlled corpus.
    if case.terminal or case.policy or case.name == "control":
        return case, mismatch, trials
    while active and trials < max_trials:
        chunk = (len(active) + width - 1) // width
        for start in range(0, len(active), chunk):
            removed = active[start:start + chunk]
            words = list(case.body)
            for index in removed:
                words[index] = NOP
            candidate = replace(case, body=tuple(words))
            result, _ = verify(candidate)
            trials += 1
            if result and mismatch_signature(result) == signature:
                case, mismatch = candidate, result
                del active[start:start + chunk]
                width = max(2, width - 1)
                break
            if trials >= max_trials:
                return case, mismatch, trials
        else:
            if width >= len(active):
                break
            width = min(len(active), width * 2)
    return case, mismatch, trials


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("probe", type=Path)
    args.add_argument("qemu", type=Path)
    args.add_argument("directory", type=Path)
    args.add_argument("--seeds", type=int, default=12, help="number of consecutive generated seeds")
    args.add_argument("--seed", type=lambda value: int(value, 0), default=0x58454e01)
    args.add_argument("--case", help="only run the named fixture")
    args.add_argument("--backend", choices=("interpreter", "native"), default="interpreter")
    args.add_argument("--rv64i-only", action="store_true", help="exclude the RV64M fixtures")
    options = args.parse_args()
    probe, qemu, directory = (path.resolve() for path in (options.probe, options.qemu, options.directory))
    verify_reference(qemu)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    directory.mkdir(parents=True, exist_ok=True)
    selected = [*directed(), *(generated_i(options.seed + i) for i in range(options.seeds))]
    if not options.rv64i_only:
        selected += [generated_m(options.seed + i) for i in range(options.seeds)]
    selected = [case for case in selected if not options.case or options.case == case.name]
    if not selected:
        args.error("no fixtures selected")
    summary = {}
    for case in selected:
        fixture = directory / f"{case.name}.elf"
        verify = lambda candidate: compare(candidate, fixture, probe, qemu, directory, options.backend)
        mismatch, summary[case.name] = verify(case)
        if mismatch:
            minimized, reduced, trials = minimize(case, mismatch, verify)
            fixture.write_bytes(elf(minimized.words(), minimized.data()))
            report = {
                "schema": 1, "case": case.name, "seed": case.seed, "backend": options.backend,
                "reference": {"version": REFERENCE_VERSION, "sha256": REFERENCE_SHA256, "cpu": CPU},
                "mismatch": mismatch, "minimized_mismatch": reduced, "minimization_trials": trials,
                "fixture": fixture.name, "original_words": case.words(), "minimized_words": minimized.words(),
                "initial_data": case.data().hex(),
            }
            path = directory / f"mismatch-{options.backend}-{case.name}.json"
            path.write_text(json.dumps(report, indent=2) + "\n")
            raise SystemExit(f"lockstep mismatch in {case.name} at 0x{mismatch['pc']:x}: {path}")
    report = {
        "schema": 1, "reference": {"version": REFERENCE_VERSION, "sha256": REFERENCE_SHA256, "cpu": CPU},
        "backend": options.backend, "cases": summary,
    }
    if options.backend == "native" and not any(case["native_steps"] for case in summary.values()):
        raise RuntimeError("no guest instructions executed as generated host machine code")
    suffix = "-native" if options.backend == "native" else ""
    (directory / f"verified{suffix}.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"{len(summary)} fixtures: " + ", ".join(
        f"{sum(case[key] for case in summary.values())} {key.replace('_', ' ')}"
        for key in next(iter(summary.values()))
    ))


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(f"lockstep infrastructure error: {error}")
