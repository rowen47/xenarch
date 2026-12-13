"""Controlled A64 encodings used by portable regressions and QEMU comparison."""

from dataclasses import dataclass
import random
import struct

from fixtures import DATA, MASK, elf_text

SVC = 0xD4000001
MEMORY_SIZE = 512


def mov(rd, imm, half=0):
    return 0xD2800000 | half << 21 | imm << 5 | rd


def add(rd, rn, imm, *, sf=1, sub=False, flags=False):
    return 0x11000000 | sf << 31 | sub << 30 | flags << 29 | imm << 10 | rn << 5 | rd


def mem(rt, rn, offset, *, size=3, load=True):
    return 0x39000000 | size << 30 | load << 22 | (offset >> size) << 10 | rn << 5 | rt


def indexed(rt, rn, rm, *, option=3, scaled=False, size=3, load=True):
    return (0x38200800 | size << 30 | load << 22 | rm << 16 | option << 13 |
            scaled << 12 | rn << 5 | rt)


def branch(offset, condition=None):
    if condition is None:
        return 0x14000000 | ((offset // 4) & 0x3FFFFFF)
    return 0x54000000 | (((offset // 4) & 0x7FFFF) << 5) | condition


def div(rd, rn, rm, *, sf=1, signed=False):
    return 0x1AC00800 | sf << 31 | rm << 16 | signed << 10 | rn << 5 | rd


def select(rd, rn, rm, cond, *, sf=1, else_op=0):
    return (0x1A800000 | sf << 31 | (else_op >> 1) << 30 | rm << 16 |
            cond << 12 | (else_op & 1) << 10 | rn << 5 | rd)


def end(status):
    return [mov(0, status), mov(8, 93), SVC]


def write(length):
    return [mov(0, 1), add(1, 28, 0), mov(2, length), mov(8, 64), SVC]


@dataclass(frozen=True)
class Case:
    name: str
    words: tuple
    data: bytes
    output: bytes | None = None
    status: int = 0
    fault: str | None = None

    def elf(self):
        code = struct.pack(f"<{len(self.words)}I", *self.words)
        return elf_text(code, self.data, compressed=False, machine=183)


def setup():
    # Linux-user initial SP and NZCV are environment choices. Normalize both.
    return [mov(28, DATA >> 16, 1), add(31, 28, MEMORY_SIZE), 0xAB1F03FF]


def vector_case():
    # Build independently specified arithmetic/flag outcomes directly.
    operands = (1 << 63, MASK, 0x80000000, 0xffffffff)
    words = setup()
    words += [mem(i + 3, 28, i * 8) for i in range(4)]
    words += [
        div(7, 3, 4, signed=True),         # INT64_MIN / -1
        div(8, 5, 6, sf=0, signed=True),   # INT32_MIN / -1 zero-extends
        div(9, 3, 31, signed=True),        # zero divisor
        add(10, 6, 1, sf=0, flags=True),   # W carry and zero
        select(11, 31, 31, 2, else_op=1), # CS true
        add(12, 5, 1, sf=0, sub=True, flags=True),
        select(13, 4, 31, 6),             # VS true
        add(31, 31, 16, sub=True),        # SP
        mem(13, 31, 8, load=False),
        mem(14, 31, 8),
        add(31, 31, 16),
    ]
    values = (1 << 63, 0x80000000, 0, 0, 0, 0x7fffffff, MASK, MASK)
    words += [mem(i + 7, 28, i * 8, load=False) for i in range(len(values))]
    words += write(len(values) * 8) + end(37)
    data = struct.pack("<4Q", *operands).ljust(MEMORY_SIZE, b"\x00")
    return Case("vectors", tuple(words), data, struct.pack("<8Q", *values), 37)


def generated(seed):
    rng = random.Random(seed)
    words = setup()
    values = [0, 1, MASK, 1 << 63, 0x80000000] + [rng.getrandbits(64) for _ in range(59)]
    words += [mem(i, 28, i * 8) for i in range(20)]
    for _ in range(72):
        rd, rn, rm = [rng.randrange(20) for _ in range(3)]
        sf = rng.randrange(2)
        choice = rng.randrange(8)
        if choice == 0:
            words.append(add(rd, rn, rng.randrange(4096), sf=sf, sub=rng.choice((0, 1)), flags=True))
        elif choice == 1:
            words.append(div(rd, rn, rm, sf=sf, signed=rng.choice((0, 1))))
        elif choice == 2:
            words.append(select(rd, rn, rm, rng.randrange(16), sf=sf, else_op=rng.randrange(4)))
        elif choice == 3:
            words.append(0x0A000000 | sf << 31 | rng.randrange(4) << 29 | rng.randrange(4) << 22 |
                         rng.randrange(2) << 21 | rm << 16 | rng.randrange(32 << sf) << 10 | rn << 5 | rd)
        elif choice == 4:
            words.append(0x1B000000 | sf << 31 | rm << 16 | rng.randrange(20) << 10 | rn << 5 | rd)
        elif choice in (5, 6):
            size = rng.randrange(4)
            words.append(mem(rd, 28, rng.randrange(MEMORY_SIZE >> size) << size, size=size, load=choice == 5))
        else:
            words.extend((branch(8, rng.randrange(16)), add(rd, rn, 1, sf=sf)))
    words.extend(write(32) + end(0))
    return Case(f"generated-{seed:x}", tuple(words), struct.pack("<64Q", *values))


def native_cases():
    # Exercise flag preservation, ordinary and inverted conditions, and W results.
    condition_words = setup() + [
        mov(4, 1), add(31, 4, 2, sub=True, flags=True),  # N, borrow, no overflow
        select(5, 4, 31, 3), branch(8, 4), mov(5, 99),
        add(5, 5, 1, sf=0, sub=True, flags=True),       # Z, no borrow
        select(6, 4, 31, 1, sf=0, else_op=2),
        select(7, 31, 4, 1, sf=0, else_op=3),
        0xEA04009F,                                   # ANDS XZR,X4,X4 clears C and V.
        0xB5000047, mov(7, 99),                        # CBNZ X7,+8
    ]
    yield Case("native-conditions", tuple(condition_words + end(0)), bytes(MEMORY_SIZE))

    index_words = setup() + [mov(4, 2), 0x92800005, add(9, 28, 8), mov(7, 19), branch(4)]
    index_words += [
        indexed(7, 28, 4, option=2, scaled=True, load=False),  # UXTW
        indexed(10, 9, 5, option=6, scaled=True),             # SXTW -1
        indexed(11, 28, 4, scaled=True),                      # X index
        indexed(12, 31, 5, option=7, scaled=True),            # SXTX and SP
    ]
    yield Case("native-indexed", tuple(index_words + end(0)), bytes([31]) * MEMORY_SIZE)


def faults():
    data = bytes(MEMORY_SIZE)
    prefix = setup()
    yield Case("illegal", tuple(prefix + [0xffffffff]), data, fault="illegal-instruction")
    yield Case("breakpoint", tuple(prefix + [0xd4200000]), data, fault="breakpoint")
    yield Case("write-rx", tuple(prefix + [mov(1, 1, 1), mem(0, 1, 0, load=False)]), data,
               fault="store-access-fault")
    yield Case("read-gap", tuple(prefix + [mov(1, 4, 1), mem(0, 1, 0)]), data,
               fault="load-access-fault")
    yield Case("guard-write-rx", tuple(prefix + [mov(1, DATA >> 16, 1), branch(4),
        mem(0, 1, 0, load=False), mov(1, 1, 1), branch(-8)]), data,
        fault="store-access-fault")
    yield Case("guard-index-unmapped", tuple(prefix + [mov(4, 0), mov(7, 7), branch(4),
        indexed(7, 28, 4, option=2, scaled=True, load=False), mov(4, 0x8000), branch(-8)]),
        data, fault="store-access-fault")


def integration(executable, directory):
    import subprocess
    directory.mkdir(parents=True, exist_ok=True)
    for case in [vector_case(), *faults()]:
        fixture = directory / (case.name + ".elf")
        fixture.write_bytes(case.elf())
        for backend in ("interpreter", "blocks", "native"):
            result = subprocess.run([executable, "--backend", backend, "--stats", fixture],
                                    capture_output=True, timeout=10)
            if case.fault:
                assert result.returncode == 125 and case.fault.encode() in result.stderr, result
            else:
                assert (result.returncode, result.stdout) == (case.status, case.output), result
            if backend == "native":
                assert b"native-retired=0\n" not in result.stderr, result
    print("AArch64 arithmetic vectors and six fault cases passed on all three backends")


if __name__ == "__main__":
    import sys
    from pathlib import Path
    integration(Path(sys.argv[1]).resolve(), Path(sys.argv[2]))
