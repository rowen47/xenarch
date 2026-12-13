"""Build controlled freestanding ELF binaries with no cross-toolchain dependencies."""

import struct

TEXT = 0x11000
DATA = 0x20000
MASK = (1 << 64) - 1
ECALL = 0x73


def immediate(opcode, rd, funct3, rs1, value):
    return (value % 4096) << 20 | rs1 << 15 | funct3 << 12 | rd << 7 | opcode


def addi(rd, rs1, value):
    return immediate(0x13, rd, 0, rs1, value)


def lui(rd, value):
    return value & 0xFFFFF000 | rd << 7 | 0x37


def register(opcode, rd, funct3, rs1, rs2, funct7=0):
    return funct7 << 25 | rs2 << 20 | rs1 << 15 | funct3 << 12 | rd << 7 | opcode


def store(funct3, source, base, offset):
    return register(0x23, offset & 31, funct3, base, source, (offset >> 5) & 127)


def branch(funct3, rs1, rs2, offset):
    offset %= 8192
    return (offset >> 12) << 31 | ((offset >> 5) & 63) << 25 | rs2 << 20 | rs1 << 15 | (
        funct3 << 12) | ((offset >> 1) & 15) << 8 | ((offset >> 11) & 1) << 7 | 0x63


def elf(words, data=b"", bss=0):
    return elf_text(struct.pack(f"<{len(words)}I", *words), data, bss)


def elf_text(text, data=b"", bss=0, compressed=False, machine=243):
    text_offset = 4096
    data_offset = (text_offset + len(text) + 4095) & ~4095
    ident = b"\x7fELF" + bytes([2, 1, 1]) + bytes(9)
    header = struct.pack("<16sHHIQQQIHHHHHH", ident, 2, machine, 1, TEXT, 64, 0, int(compressed),
                         64, 56, 2 if data or bss else 1, 0, 0, 0)
    # Include the ELF and program headers in the first mapping so reference
    # Linux user-mode loaders can locate the in-memory program header table.
    first_size = text_offset + len(text)
    header += struct.pack("<IIQQQQQQ", 1, 5, 0, TEXT - text_offset, TEXT - text_offset,
                          first_size, first_size, 4096)
    if data or bss:
        assert TEXT + len(text) <= DATA
        header += struct.pack("<IIQQQQQQ", 1, 6, data_offset, DATA, DATA,
                              len(data), len(data) + bss, 4096)
    image = header.ljust(text_offset, b"\x00") + text
    return image.ljust(data_offset, b"\x00") + data if data or bss else image


def terminate(status, syscall=93):
    return [addi(10, 0, status), addi(17, 0, syscall), ECALL]


def write(fd, length, address_register=11):
    words = [] if address_register == 11 else [addi(11, address_register, 0)]
    return words + [addi(10, 0, fd), addi(12, 0, length), addi(17, 0, 64), ECALL]


def hello():
    data = b"hello from RV64I\n"
    words = [lui(11, DATA)] + write(1, len(data)) + terminate(42)
    return words, elf(words, data)


def branch_and_bss():
    words = [
        lui(5, DATA),
        immediate(0x03, 6, 3, 5, 0),  # ld t1,0(t0), BSS starts at DATA
        addi(7, 0, 10),
        register(0x33, 6, 0, 6, 7),
        addi(7, 7, -1),
        branch(1, 7, 0, -8),
        store(3, 6, 5, 0),
        store(3, 6, 2, -8),
        immediate(0x03, 10, 3, 2, -8),
        addi(17, 0, 94),
        ECALL,
    ]
    return words, elf(words, bss=8)


def benchmark():
    count = 20_000_000
    # ADDI sign-extends the low 12 bits, so round up the LUI part.
    words = [lui(5, count + 2048), addi(5, 5, count % 4096),
             addi(5, 5, -1), branch(1, 5, 0, -4)] + terminate(0)
    return elf(words)


def benchmark_alu():
    count = 2_000_000
    words = [lui(5, count + 2048), addi(5, 5, count % 4096)]
    words += [
        addi(6, 6, 7),
        immediate(0x13, 7, 1, 6, 3),
        register(0x33, 8, 4, 7, 6),
        register(0x3b, 9, 0, 8, 7),
        addi(5, 5, -1),
        branch(1, 5, 0, -20),
        addi(10, 9, 0),
        addi(17, 0, 93),
        ECALL,
    ]
    total = count * 7
    status = ((total << 3) + ((total << 3) ^ total)) & 255
    return elf(words), count * 6 + 5, status, b""


def benchmark_memory():
    count = 2_000_000
    words = [lui(5, count + 2048), addi(5, 5, count % 4096), lui(6, DATA)]
    words += [
        addi(5, 5, -1),
        immediate(0x03, 7, 3, 6, 0),
        addi(7, 7, 7),
        store(3, 7, 6, 0),
        branch(1, 5, 0, -16),
        lui(11, DATA),
    ] + write(1, 8) + terminate(0)
    return elf(words, bss=8), count * 5 + 11, 0, struct.pack("<Q", count * 7)
