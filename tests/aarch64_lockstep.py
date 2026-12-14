"""Compare A64 state, budgets and native exits to checksum-pinned QEMU."""

import collections
import json
from pathlib import Path
import resource
import subprocess
import sys

from aarch64_fixtures import (MEMORY_SIZE, SVC, Case, add, branch, end, faults, floating_add_edges, floating_edges,
                              floating_extended_generated, floating_fused_edges, floating_generated,
                              floating_math_edges, floating_round_edges, generated, mem, mov, native_cases, setup,
                              scalar_lane_conversion, vector_case)
from fixtures import DATA, TEXT
from qemu_gdb import AARCH64_CPU, AARCH64_SHA256, reference, verify_reference


def snapshots(probe, fixture, address, budget, mode):
    result = subprocess.run([probe, fixture, str(address), str(MEMORY_SIZE), str(budget), mode],
                            check=True, capture_output=True, timeout=10)
    return [json.loads(line) for line in result.stdout.splitlines()]


def require(actual, expected, field):
    if actual != expected:
        raise AssertionError({"field": field, "actual": actual, "expected": expected})


def compare_state(actual, expected, retired=3):
    for key in ("pc", "memory"):
        require(actual[key], expected[key], key)
    if retired >= 3:
        require(actual["nzcv"], expected["nzcv"], "nzcv")
    registers = slice(None, 31 if retired < 2 else 32)
    require(actual["registers"][registers], expected["registers"][registers], "registers")


def check_syscall(word, state):
    if word != SVC:
        return
    regs = state["registers"]
    if regs[8] == 64:
        fd, address, size = regs[:3]
        if fd not in (1, 2) or not (0 <= size <= MEMORY_SIZE and DATA <= address <= DATA + MEMORY_SIZE - size):
            raise AssertionError("unsafe QEMU syscall arguments")
    elif regs[8] not in (93, 94):
        raise AssertionError("unsafe QEMU syscall number")


def compare(case, budget, probe, qemu, directory, mode):
    fixture = directory / f"{case.name}-{budget}.elf"
    fixture.write_bytes(case.elf())
    fixture.chmod(0o700)
    watch_offset = len(case.data) - MEMORY_SIZE
    watch_address = DATA + watch_offset
    initial, *steps = snapshots(probe, fixture, watch_address, budget, "interpreter")
    _, *events, final = snapshots(probe, fixture, watch_address, budget, mode)
    checkpoints = collections.defaultdict(list)
    num_multi = 0
    guards = 0
    previous = 0
    previous_native = 0
    for event in events:
        native_delta = event["native_retired"] - previous_native
        assert 0 <= native_delta <= min(16, event["retired"] - previous), event
        assert native_delta > 0 or event["guard_miss"], event
        guards += event["guard_miss"]
        assert previous <= event["retired"] <= budget, event
        checkpoints[event["retired"]].append(event)
        previous, previous_native = event["retired"], event["native_retired"]
        num_multi += native_delta > 1
    if case.name.startswith("guard-"):
        require(guards, 1, "native memory guard")
    require(final["native_retired"], previous_native, "native-retirements")
    if case.name == "native-conditions" and budget in (4, 1024):
        require(previous_native, final["retired"] - int(final["exit"] is not None), "fully native condition path")
    if case.name == "native-indexed" and budget == 1024:
        require(final["native_memory_retired"], 4, "indexed native transfers")
    if case.name == "native-writeback" and budget == 1024:
        require(final["native_memory_retired"], 12, "writeback and pair native transfers")
    if mode == "adaptive-blocks":
        assert num_multi and events[0]["retired"] > events[0]["native_retired"], events
    require(final["retired"], sum(step["retired"] for step in steps), "retirement")
    with reference(qemu, fixture, directory, AARCH64_CPU) as (rsp, process):
        def state():
            return rsp.state(watch_address, MEMORY_SIZE, aarch64=True)

        before = state()
        compare_state(initial, before, retired=0)
        retired = 0
        for expected in steps:
            offset = before["pc"] - TEXT
            assert offset % 4 == 0 and 0 <= offset < 4 * len(case.words), before
            word = case.words[offset // 4]
            check_syscall(word, before)
            # A64 QEMU handles SVC outside the translated instruction and then
            # single-steps its successor. Stop at the return boundary instead.
            stop = rsp.continue_to(before["pc"] + 4) if word == SVC and before["registers"][8] == 64 else rsp.step()
            if expected["fault"]:
                cause = {"illegal-instruction": 4, "breakpoint": 5, "load-access-fault": 11,
                         "store-access-fault": 11}[case.fault]
                require(stop["kind"] in "ST" and stop["code"] == cause, True, "fault-stop")
                require(final["fault"], expected["fault"], "native-fault")
                require(expected["fault"]["cause"], case.fault, "cause")
                if case.fault_address is not None:
                    require(expected["fault"]["value"], case.fault_address, "fault address")
                fault_state = state()
                compare_state(expected, fault_state)
                compare_state(final, fault_state)
                if case.partial_store:
                    offset, stored = case.partial_store
                    offset -= watch_offset
                    memory = bytearray.fromhex(before["memory"])
                    memory[offset:offset + len(stored)] = stored
                    before["memory"] = memory.hex()
                compare_state(before, fault_state)
                break
            retired += 1
            if expected["exit"] is not None:
                require(stop, {"kind": "W", "code": expected["exit"]}, "exit")
                stdout, stderr = process.communicate(timeout=4)
                emitted = [bytearray(), bytearray()]
                for fd, payload in final["output"]:
                    emitted[fd - 1].extend(bytes.fromhex(payload))
                require((stdout, stderr, process.returncode), (*emitted, final["exit"]), "output")
                if case.output is not None:
                    require((stdout, process.returncode), (case.output, case.status), "oracle")
                break
            require(stop["kind"] in "ST" and stop["code"] == 5, True, "single-step")
            before = state()
            compare_state(expected, before, retired)
            for event in checkpoints.pop(retired, []):
                compare_state(event, before, retired)
        else:
            require(retired, budget, "instruction-budget")
            compare_state(final, before, retired)
        assert not checkpoints, checkpoints
    return {"retired": retired, "native": final["native_retired"], "native_memory": final["native_memory_retired"],
            "multi_exits": num_multi, "guards": guards, "fault": int(final["fault"] is not None)}


def main(probe, qemu, directory):
    verify_reference(qemu, AARCH64_SHA256)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    directory.mkdir(parents=True, exist_ok=True)
    loop = Case("budget", tuple(setup() + [mov(6, 9),
        mem(7, 28, 0), add(7, 7, 1), mem(7, 28, 0, load=False),
        add(6, 6, 1, sub=True, flags=True), branch(-16, 1), *end(0)]), bytes(MEMORY_SIZE))
    fault_cases = list(faults())
    cases = [(case, 1024) for case in [vector_case(), *fault_cases, *(generated(0x4100 + i) for i in range(12))]]
    cases.extend((fixture(), 1024) for fixture in
                 (floating_edges, floating_add_edges, floating_math_edges, floating_round_edges, floating_fused_edges,
                  scalar_lane_conversion))
    cases.extend((floating_generated(0x6200 + i, wide), 1024) for wide in (False, True) for i in range(4))
    cases.extend((floating_extended_generated(0x6300 + i, wide), 1024) for wide in (False, True) for i in range(4))
    cases.extend((case, budget) for case in native_cases() for budget in (4, 10, 1024))
    cases.extend((loop, budget) for budget in (0, 1, 4, 9, 27, 1024))
    results = {}
    totals = collections.Counter()
    native = [(case, budget, "native-blocks") for case, budget in cases]
    adaptive = [(loop, budget, "adaptive-blocks") for budget in (27, 1024)]
    for case, budget, mode in native + adaptive:
        name = f"{case.name}-{budget}" + ("-adaptive" if mode == "adaptive-blocks" else "")
        try:
            results[name] = compare(case, budget, probe, qemu, directory, mode)
        except (AssertionError, RuntimeError, KeyError) as error:
            (directory / "mismatch.json").write_text(json.dumps(
                {"case": name, "error": str(error)}, indent=2) + "\n")
            raise
        totals.update(results[name])
    assert totals["multi_exits"] and totals["native_memory"] and totals["fault"] == len(fault_cases) and totals["guards"]
    (directory / "verified.json").write_text(json.dumps(
        {"qemu_sha256": AARCH64_SHA256, "totals": totals, "cases": results}, indent=2) + "\n")
    print(f"AArch64 {len(results)} cases: {dict(totals)}")


if __name__ == "__main__":
    main(*(Path(value).resolve() for value in sys.argv[1:]))
