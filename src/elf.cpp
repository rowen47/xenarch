#include "xenarch/elf.hpp"

#include "xenarch/bits.hpp"

#include <algorithm>
#include <bit>
#include <elf.h>
#include <limits>
#include <utility>

namespace xenarch {
namespace {

constexpr std::size_t elf_header_size = 64;
constexpr std::size_t program_header_size = 56;
constexpr unsigned max_program_headers = 128;
constexpr std::uint64_t max_static_tls = 1024U * 1024U;

struct FileMapping { std::uint64_t offset, address, size; };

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

bool initialize_stack(Machine& machine, const ProcessConfig& config, std::uint64_t phdr, std::uint64_t phnum) {
    constexpr auto floor = stack_top - stack_size;
    constexpr std::size_t max_strings = 256;
    if (config.arguments.empty() || config.arguments.size() > max_strings ||
        config.environment.size() > max_strings) return false;
    std::vector<std::uint8_t> bytes(stack_size);
    auto cursor = bytes.size();
    const auto string_address = [&](const std::string& value) -> std::uint64_t {
        if (value.size() >= cursor || value.find('\0') != std::string::npos) return 0;
        cursor -= value.size() + 1;
        std::ranges::copy(value, bytes.begin() + static_cast<std::ptrdiff_t>(cursor));
        return floor + cursor;
    };
    std::vector<std::uint64_t> frame{config.arguments.size()};
    for (const auto& argument : config.arguments) {
        const auto address = string_address(argument);
        if (address == 0) return false;
        frame.push_back(address);
    }
    frame.push_back(0);
    for (const auto& setting : config.environment) {
        const auto equals = setting.find('=');
        const auto address = string_address(setting);
        if (address == 0 || equals == 0 || equals == std::string::npos) return false;
        frame.push_back(address);
    }
    frame.push_back(0);
    // Reproducible bytes for controlled static runtimes. They are public.
    constexpr std::array<std::uint8_t, 16> startup_bytes{
        0x5b, 0xc4, 0xe1, 0xd3, 0x36, 0x4a, 0x9b, 0x15, 0x81, 0xf0, 0xa7, 0x52, 0x62, 0xcd, 0x47, 0xe8};
    if (cursor < startup_bytes.size()) return false;
    cursor = (cursor - startup_bytes.size()) & ~std::size_t{15};
    std::ranges::copy(startup_bytes, bytes.begin() + static_cast<std::ptrdiff_t>(cursor));
    const std::array<std::uint64_t, 34> auxiliary{
        AT_PHDR, phdr, AT_PHENT, program_header_size, AT_PHNUM, phnum,
        AT_PAGESZ, guest_page_size, AT_BASE, 0, AT_ENTRY, machine.cpu.pc,
        AT_UID, 1000, AT_EUID, 1000, AT_GID, 1000, AT_EGID, 1000,
        AT_FLAGS, 0, AT_HWCAP, 0, AT_HWCAP2, 0,
        AT_SECURE, 0, AT_RANDOM, floor + cursor, AT_EXECFN, frame[1], AT_NULL, 0};
    frame.insert(frame.end(), auxiliary.begin(), auxiliary.end());
    if (cursor < frame.size() * sizeof(std::uint64_t)) return false;
    cursor = (cursor - frame.size() * sizeof(std::uint64_t)) & ~std::size_t{15};
    for (std::size_t i = 0; i < frame.size(); ++i) {
        for (unsigned byte = 0; byte < 8; ++byte) {
            bytes[cursor + i * 8 + byte] = static_cast<std::uint8_t>(frame[i] >> (8 * byte));
        }
    }
    if (!machine.memory.write(floor + cursor, std::span(bytes).subspan(cursor))) return false;
    machine.cpu.set_reg(frontend(machine.profile).linux_registers.stack_pointer, floor + cursor);
    return true;
}

bool valid_files(const std::vector<GuestFile>& files) {
    if (files.size() > max_guest_files) return false;
    std::size_t remaining = max_guest_file_bytes;
    for (auto it = files.begin(); it != files.end(); ++it) {
        if (it->name.empty() || it->name.size() > 255 || it->name.find('\0') != std::string::npos ||
            it->bytes.size() > remaining || std::any_of(files.begin(), it, [&](const GuestFile& other) {
                return other.name == it->name;
            })) return false;
        remaining -= it->bytes.size();
    }
    return true;
}

Image load(std::span<const std::uint8_t> file, ProcessConfig* process) {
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
    std::optional<std::uint64_t> program_headers;
    std::optional<std::uint64_t> declared_program_headers;
    std::optional<FileMapping> tls;
    std::vector<FileMapping> readable_loads;
    bool saw_load = false;
    std::uint64_t image_end{};
    for (std::size_t index = 0; index < phnum; ++index) {
        const auto header = file.subspan(phoff + index * program_header_size, program_header_size);
        const auto type = field(header, 0, 4);
        const auto flags = field(header, 4, 4);
        const auto offset = field(header, 8, 8);
        const auto filesz = field(header, 32, 8);
        const auto address = field(header, 16, 8);
        const auto memsz = field(header, 40, 8);
        const auto align = field(header, 48, 8);
        if (type == PT_NULL) continue;
        if (process && type == PT_TLS) {
            if (tls || filesz > memsz || memsz > max_static_tls || !contains(file.size(), offset, filesz) ||
                !std::has_single_bit(align) || align > guest_page_size ||
                address >= stack_top - stack_size || memsz > stack_top - stack_size - address) {
                return LoadError{"invalid or unsupported static TLS template"};
            }
            // The guest C runtime uses this template to initialize its TCB
            // and thread pointer. The zero-filled tail need not be in PT_LOAD.
            tls = FileMapping{offset, address, filesz};
            continue;
        }
        if (type == PT_GNU_STACK) {
            if ((flags & PF_X) != 0) return LoadError{"executable stack is unsupported"};
            continue;
        }
        if (process && type == PT_PHDR) {
            const auto table_size = phnum * program_header_size;
            if (declared_program_headers || saw_load || offset != phoff ||
                filesz != table_size || memsz != table_size) {
                return LoadError{"invalid PT_PHDR declaration"};
            }
            declared_program_headers = address;
            continue;
        }
        if (type == PT_NOTE || type == PT_PHDR || type == PT_GNU_EH_FRAME ||
            type == PT_RISCV_ATTRIBUTES || (process && type == PT_GNU_RELRO)) {
            if (!contains(file.size(), offset, filesz)) {
                return LoadError{"metadata program header exceeds file"};
            }
            continue;
        }
        if (type != PT_LOAD) return LoadError{"unsupported program header type"};
        saw_load = true;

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
        image_end = std::max(image_end, address + memsz);
        if (process && (flags & PF_R) != 0) {
            readable_loads.push_back({offset, address, filesz});
            if (phoff >= offset && contains(filesz, phoff - offset, phnum * program_header_size)) {
                const auto mapped = address + (phoff - offset);
                if (!declared_program_headers || mapped == *declared_program_headers) program_headers = mapped;
            }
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
    if (process) {
        if (!program_headers || image_end > stack_top - stack_size - guest_page_size) {
            return LoadError{"Linux process requires mapped ELF headers and an image below the stack"};
        }
        if (tls && tls->size != 0 && std::ranges::none_of(readable_loads, [&](const FileMapping& mapping) {
                        return tls->offset >= mapping.offset &&
                               contains(mapping.size, tls->offset - mapping.offset, tls->size) &&
                               tls->address == mapping.address + (tls->offset - mapping.offset);
                    })) {
            return LoadError{"static TLS template is outside its readable file mapping"};
        }
        if (!valid_files(process->files) || !initialize_stack(machine, *process, *program_headers, phnum)) {
            return LoadError{"Linux process arguments, environment or input files exceed the supported profile"};
        }
        auto& state = machine.process.emplace();
        state.files = std::move(process->files);
        state.heap_base = (image_end + guest_page_size - 1) & ~(guest_page_size - 1);
        state.program_break = state.heap_base;
    }
    return machine;
}

}

Image load_elf(std::span<const std::uint8_t> file) { return load(file, nullptr); }

Image load_elf(std::span<const std::uint8_t> file, ProcessConfig process) { return load(file, &process); }

}
