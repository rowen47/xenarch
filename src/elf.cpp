#include "xenarch/elf.hpp"

#include "xenarch/bits.hpp"

#include <bit>
#include <elf.h>
#include <limits>

namespace xenarch {
namespace {

constexpr std::size_t elf_header_size = 64;
constexpr std::size_t program_header_size = 56;
constexpr unsigned max_program_headers = 128;

bool contains(std::uint64_t length, std::uint64_t offset, std::uint64_t size) {
    return offset <= length && size <= length - offset;
}

std::uint64_t field(std::span<const std::uint8_t> bytes, std::size_t offset, std::size_t size) {
    return little_endian(bytes.subspan(offset, size));
}

unsigned permissions(std::uint64_t flags) {
    return ((flags & PF_R) ? static_cast<unsigned>(Access::read) : 0U) |
           ((flags & PF_W) ? static_cast<unsigned>(Access::write) : 0U) |
           ((flags & PF_X) ? static_cast<unsigned>(Access::execute) : 0U);
}

}

Image load_elf(std::span<const std::uint8_t> file) {
    if (file.size() < elf_header_size || file.size() > max_image_size) {
        return LoadError{"ELF file size outside supported range"};
    }
    if (file[EI_MAG0] != ELFMAG0 || file[EI_MAG1] != ELFMAG1 ||
        file[EI_MAG2] != ELFMAG2 || file[EI_MAG3] != ELFMAG3) {
        return LoadError{"wrong ELF magic"};
    }
    if (file[EI_CLASS] != ELFCLASS64 || file[EI_DATA] != ELFDATA2LSB ||
        file[EI_VERSION] != EV_CURRENT ||
        (file[EI_OSABI] != ELFOSABI_NONE && file[EI_OSABI] != ELFOSABI_LINUX) ||
        file[EI_ABIVERSION] != 0) {
        return LoadError{"expected little-endian ELF64 with a supported ABI"};
    }
    const auto elf_flags = field(file, 48, 4);
    const auto elf_machine = field(file, 18, 2);
    std::optional<GuestProfile> profile;
    if (elf_machine == EM_RISCV && (elf_flags & ~std::uint64_t{EF_RISCV_RVC}) == 0) {
        profile = (elf_flags & EF_RISCV_RVC) != 0 ? GuestProfile::rv64imc : GuestProfile::rv64im;
    } else if (elf_machine == EM_AARCH64 && elf_flags == 0) {
        profile = GuestProfile::aarch64;
    }
    if (field(file, 16, 2) != ET_EXEC || !profile ||
        field(file, 20, 4) != EV_CURRENT ||
        field(file, 52, 2) != elf_header_size || field(file, 54, 2) != program_header_size) {
        return LoadError{"expected static RV64 or AArch64 ET_EXEC with supported ABI flags"};
    }
    const auto entry = field(file, 24, 8);
    const auto phoff = field(file, 32, 8);
    const auto phnum = field(file, 56, 2);
    if (phoff < elf_header_size || phnum == 0 || phnum > max_program_headers ||
        !contains(file.size(), phoff, phnum * program_header_size)) {
        return LoadError{"invalid program header table"};
    }
    Machine machine;
    machine.profile = *profile;
    const auto alignment = machine.instruction_alignment();
    if (entry % alignment != 0) return LoadError{"misaligned entry point"};
    bool entry_backed = false;
    for (std::size_t index = 0; index < phnum; ++index) {
        const auto header = file.subspan(phoff + index * program_header_size, program_header_size);
        const auto type = field(header, 0, 4);
        const auto flags = field(header, 4, 4);
        const auto offset = field(header, 8, 8);
        const auto filesz = field(header, 32, 8);
        if (type == PT_NULL) continue;
        if (type == PT_GNU_STACK) {
            if ((flags & PF_X) != 0) return LoadError{"executable stack is unsupported"};
            continue;
        }
        if (type == PT_NOTE || type == PT_PHDR || type == PT_GNU_EH_FRAME ||
            type == PT_RISCV_ATTRIBUTES) {
            if (!contains(file.size(), offset, filesz)) {
                return LoadError{"metadata program header exceeds file"};
            }
            continue;
        }
        if (type != PT_LOAD) return LoadError{"unsupported program header type"};

        const auto address = field(header, 16, 8);
        const auto memsz = field(header, 40, 8);
        const auto align = field(header, 48, 8);
        if (flags > (PF_R | PF_W | PF_X) || (flags & (PF_W | PF_X)) == (PF_W | PF_X)) {
            return LoadError{"invalid or writable-executable load segment"};
        }
        if (filesz > memsz || (filesz != 0 && !contains(file.size(), offset, filesz)) ||
            memsz > std::numeric_limits<std::uint64_t>::max() - address ||
            (align > 1 && (!std::has_single_bit(align) || address % align != offset % align))) {
            return LoadError{"invalid load segment size, range or alignment"};
        }
        if (memsz == 0) continue;
        const auto initial = filesz == 0 ? std::span<const std::uint8_t>{} : file.subspan(offset, filesz);
        if (!machine.memory.map(address, memsz, permissions(flags), initial)) {
            return LoadError{"load segment overlaps another mapping or exceeds the memory cap"};
        }
        if ((flags & PF_X) != 0 && entry >= address && contains(filesz, entry - address, alignment)) {
            const auto instruction_offset = entry - address;
            const bool short_entry = alignment == 2 && (file[offset + instruction_offset] & 3) != 3;
            entry_backed = short_entry || contains(filesz, instruction_offset, 4);
        }
    }
    if (!entry_backed) return LoadError{"entry point is outside executable file-backed bytes"};
    if (!machine.memory.map(stack_top - stack_size, stack_size, permissions(PF_R | PF_W))) {
        return LoadError{"stack overlaps an ELF segment or exceeds the memory cap"};
    }
    machine.cpu.pc = entry;
    machine.cpu.set_reg(frontend(machine.profile).linux_registers.stack_pointer, stack_top);
    return machine;
}

}
