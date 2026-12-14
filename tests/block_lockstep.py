"""Compare materialized native block exits to pinned QEMU single-step state."""

from collections import defaultdict
import json
from pathlib import Path
import resource
import subprocess
import sys

from fixtures import DATA, TEXT, addi, branch, elf_text, immediate, lui, store, terminate
from lockstep import Case, MEMORY_SIZE, SIGNALS, directed, fields, generated_i, generated_m, jal, safe_boundary
from qemu_gdb import CPU, ConnectionClosed, exception_dump, reference, verify_reference, REFERENCE_SHA256


class MixedCase(Case):
    """Known compressed and full-width words, including an unaligned 32-bit PC."""

    def chunks(self):
        # C.BNEZ x9,-10 uses the same PC as the reference GDB branch stop.
        offset = -10 & 0x1ff
        loop = (0xe081 | (offset & 0x100) << 4 | (offset & 0xc0) >> 1 |
                (offset & 0x20) >> 3 | (offset & 0x18) << 7 | (offset & 6) << 2)
        return [
            (4, lui(2, DATA)), (2, 0x0001), (4, lui(8, DATA)), (2, 0x4495),  # C.LI x9,5
            (2, 0x6008), (4, addi(10, 10, 7)), (2, 0xe008), (2, 0x14fd), (2, loop),
            *((4, word) for word in terminate(37)),
        ]


def corpus():
    for case in directed():
        if not case.policy:
            yield case, 1024
    for seed in range(0x58454e01, 0x58454e09):
        yield generated_i(seed), 1024
        yield generated_m(seed), 1024
    loop = Case("cached-budget", (addi(5, 0, 9), addi(6, 6, 1),
                                  addi(5, 5, -1), branch(1, 5, 0, -8)))
    for budget in (0, 1, 17, 30, 31, 32, 40, 41, 45, 1024):
        yield loop, budget
    # The target address changes after translation, so a cached store must bail
    # out without writing into the executable mapping.
    yield Case("write-permission-transition", (
        addi(5, 31, 0), jal(0, 4), store(3, 6, 5, 0), lui(5, TEXT), branch(0, 0, 0, -8),
    ), terminal=True), 1024
    yield Case("read-unmapped-transition", (
        addi(5, 31, 0), jal(0, 4), immediate(0x03, 6, 3, 5, 0), lui(5, 0x40000), branch(0, 0, 0, -8),
    ), terminal=True), 1024


    for budget in (5, 12, 23, 1024):
        yield MixedCase("mixed-width-loop", ()), budget

    # The loop repeatedly enters the same store block. On the fourth pass,
    # jump to the block 256 words away, which replaces that store in the
    # compact cache. Return via the original jump and observe a fifth store
    # and then a precise illegal-instruction fault.
    collide = 260
    words = (
        addi(6, 0, 0), addi(7, 0, 4), jal(0, 4),
        jal(0, 4),
        addi(6, 6, 1), store(3, 6, 31, 0), branch(4, 6, 7, -12),
        branch(0, 6, 7, (collide - 7) * 4),
        0,
        *((0,) * (collide - 9)),
        addi(14, 14, 1), jal(0, (3 - collide - 1) * 4),
    )
    yield Case("reused-successor-collision", words, terminal=True), 1024


def failure(kind, actual, expected):
    raise AssertionError({"kind": kind, "xenarch": actual, "qemu": expected})


def same(actual, expected, initial=False):
    if diff := fields(actual, expected, initial):
        failure("state", actual, diff)


def memory_word(word):
    if word is None:
        return False
    quadrant = word & 3
    if quadrant == 3:
        return (word & 0x7f) in (0x03, 0x23)
    return quadrant in (0, 2) and (word >> 13) in (2, 3, 6, 7)


def compare(case, budget, probe, qemu, directory, mode):
    mixed = isinstance(case, MixedCase)
    chunks = case.chunks() if mixed else [(4, word) for word in case.words()]
    words, code = {}, bytearray()
    for length, word in chunks:
        words[TEXT + len(code)] = word
        code.extend(word.to_bytes(length, "little"))
    fixture = directory / f"{case.name}-{budget}.elf"
    fixture.write_bytes(elf_text(code, case.data(), compressed=mixed))
    fixture.chmod(0o700)
    call = subprocess.run([probe, fixture, str(DATA), str(MEMORY_SIZE), str(budget), mode],
                          capture_output=True, check=True, timeout=10)
    initial, *events, final = [json.loads(line) for line in call.stdout.splitlines()]
    checkpoints = defaultdict(list)
    previous, previous_memory, count, multi, guards = 0, 0, 0, 0, 0
    for event in events:
        delta = event["native_retired"] - previous
        assert 0 <= delta <= 16 and (delta > 0 or event["guard_miss"]), event
        assert count <= event["retired"] <= budget, event
        assert delta <= event["retired"] - count, event
        if delta > 1:
            multi += 1
        guards += event["guard_miss"]
        event["delta"] = delta
        event["memory_delta"] = event["native_memory_retired"] - previous_memory
        assert 0 <= event["memory_delta"] <= delta, event
        previous_memory = event["native_memory_retired"]
        checkpoints[event["retired"]].append(event)
        count, previous = event["retired"], event["native_retired"]
    assert (final["native_retired"], final["native_memory_retired"]) == (previous, previous_memory)
    if case.name in ("write-permission-transition", "read-unmapped-transition"):
        assert guards == 1 and final["native_memory_retired"] > 0, final
    if mode == "adaptive-blocks":
        assert multi and events[0]["retired"] > events[0]["native_retired"], events
    if case.name == "adaptive-guard":
        assert guards == 1 and final["fault"] == {"cause": "load-access-fault", "value": DATA - 8}, final
    if case.name == "reused-successor-collision":
        assert final["fault"] == {"cause": "illegal-instruction", "value": 0}, final
        assert final["pc"] == TEXT + 4 * (len(case.setup()) + 8), final
        assert final["registers"][6] == 5 and bytes.fromhex(final["memory"])[:8] == b"\x05" + bytes(7), final
    assert budget == final["retired"] or final["fault"] or final["exit"] is not None, final

    with reference(qemu, fixture, directory, "rv64,c=true" if mixed else CPU) as (rsp, process):
        state = rsp.state(DATA, MEMORY_SIZE)
        same(initial, state, initial=True)
        changes = 0
        history = []
        for retired in range(final["retired"] + 1):
            for event in checkpoints.pop(retired, []):
                same(event, state, initial=retired == 0)
                delta = event["delta"]
                start_pc = history[-delta][0] if delta else state["pc"]
                memory_ops = sum(memory_word(op) for _, op in (history[-delta:] if delta else ()))
                assert (event["start_pc"], event["memory_delta"]) == (start_pc, memory_ops), event
                if event["guard_miss"]:
                    assert memory_word(words.get(state["pc"])), event
            if retired == final["retired"]:
                break
            word = words.get(state["pc"])
            if not safe_boundary(word, state, final["fault"]):
                failure("unsafe-reference-boundary", state, word)
            history.append((state["pc"], word))
            stop = rsp.step()
            if retired + 1 == final["retired"] and final["exit"] is not None:
                stdout, stderr = process.communicate(timeout=3)
                output = {1: bytearray(), 2: bytearray()}
                for fd, data in final["output"]:
                    output[fd].extend(bytes.fromhex(data))
                if (stop, process.returncode, stdout, stderr) != (
                    {"kind": "W", "code": final["exit"]}, final["exit"], output[1], output[2]
                ):
                    failure("exit", final, [stop, process.returncode, stdout.hex(), stderr.hex()])
                assert not checkpoints
                return {"exits": len(events), "multi": multi, "guards": guards, "changes": changes, "faults": 0,
                        "native_memory": previous_memory}
            if stop["kind"] not in "ST" or stop["code"] != 5:
                failure("retirement", final, stop)
            next_state = rsp.state(DATA, MEMORY_SIZE)
            changes += next_state["memory"] != state["memory"]
            state = next_state
        assert not checkpoints
        if final["fault"]:
            word = words.get(state["pc"])
            if not safe_boundary(word, state, final["fault"]):
                failure("unsafe-reference-fault", state, word)
            cause = final["fault"]["cause"]
            if case.name in ("store-rx", "write-permission-transition"):
                assert (cause, final["fault"]["value"]) == ("store-access-fault", TEXT), final
            elif case.name in ("load-unmapped", "read-unmapped-transition"):
                assert (cause, final["fault"]["value"]) == ("load-access-fault", 0x40000), final
            try:
                stop = rsp.step()
                after = rsp.state(DATA, MEMORY_SIZE)
                matches = stop["kind"] in "ST" and stop["code"] in SIGNALS.get(cause, set())
            except ConnectionClosed:
                _, stderr = process.communicate(timeout=3)
                stop, after = exception_dump(stderr)
                matches = cause == "instruction-address-misaligned" and stop == {"kind": "exception", "code": 0}
            if not matches:
                failure("fault", final, stop)
            same(final, after)
            # A fault must leave the state of the attempted instruction untouched.
            same(final, state)
        else:
            same(final, state, initial=budget == 0)
    return {"exits": len(events), "multi": multi, "guards": guards, "changes": changes,
            "faults": int(final["fault"] is not None), "native_memory": previous_memory}


def main(probe, qemu, directory):
    verify_reference(qemu)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    directory.mkdir(parents=True, exist_ok=True)
    totals = defaultdict(int)
    cases = {}
    fixtures = list(corpus())
    native = [(case, budget, "native-blocks") for case, budget in fixtures]
    adaptive = [(case, budget, "adaptive-blocks") for case, budget in fixtures
                if (case.name == "cached-budget" and budget in (45, 1024)) or
                (case.name == "mixed-width-loop" and budget in (23, 1024)) or
                case.name == "reused-successor-collision"]
    guard = Case("adaptive-guard", (
        addi(5, 31, 8), jal(0, 4), immediate(0x03, 6, 3, 5, 0), addi(5, 5, -8), jal(0, -8),
    ), terminal=True)
    adaptive.append((guard, 1024, "adaptive-blocks"))
    for seed in range(0x58454e01, 0x58454e05):
        body = generated_m(seed).body[:96]
        loop = (*body, addi(7, 7, -1), branch(1, 7, 0, -4 * (len(body) + 1)))
        case = Case(f"adaptive-m-{seed:08x}", (addi(7, 0, 6), *loop), seed)
        adaptive.append((case, 512 + (seed & 0x3f), "adaptive-blocks"))
    for case, budget, mode in native + adaptive:
        name = f"{case.name}-{budget}" + ("-adaptive" if mode == "adaptive-blocks" else "")
        try:
            cases[name] = compare(case, budget, probe, qemu, directory, mode)
        except AssertionError as error:
            report = {"case": name, "budget": budget, "mismatch": error.args}
            (directory / "mismatch.json").write_text(json.dumps(report, indent=2) + "\n")
            raise
        for key, count in cases[name].items():
            totals[key] += count
    assert totals["multi"] and totals["faults"] and totals["guards"] and totals["native_memory"]
    (directory / "verified.json").write_text(json.dumps(
        {"qemu_sha256": REFERENCE_SHA256, "cases": cases, "totals": dict(totals)}, indent=2) + "\n")
    print(f"{len(cases)} runs: {dict(totals)}")


if __name__ == "__main__":
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
