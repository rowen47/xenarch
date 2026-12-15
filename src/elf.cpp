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
enum class ImageRole { freestanding, program, interpreter };

struct MappedImage {
    GuestProfile profile;
    std::uint64_t entry, phdr, phnum, end, bias;
    std::string interpreter;
};

constexpr std::uint64_t pie_base = 0x100000000ULL;
constexpr std::uint64_t interpreter_base = 0x200000000ULL;
constexpr std::uint64_t image_span = 16U * 1024U * 1024U;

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

bool initialize_stack(Machine& machine, const ProcessConfig& config, const MappedImage& program,
                      std::uint64_t interpreter_bias) {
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
        AT_PHDR, program.phdr, AT_PHENT, program_header_size, AT_PHNUM, program.phnum,
        AT_PAGESZ, guest_page_size, AT_BASE, interpreter_bias, AT_ENTRY, program.entry,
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

std::variant<MappedImage, LoadError> map_image(Memory& memory, std::span<const std::uint8_t> file, ImageRole role) {
    const bool process = role != ImageRole::freestanding;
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
    const auto type = field(file, 16, 2);
    if ((type != ET_EXEC && !(process && type == ET_DYN)) ||
        (role == ImageRole::interpreter && type != ET_DYN) || !profile ||
        field(file, 20, 4) != EV_CURRENT ||
        field(file, 52, 2) != elf_header_size || field(file, 54, 2) != program_header_size) {
        return LoadError{"unsupported ELF type, architecture or ABI flags"};
    }
    const auto bias = type == ET_DYN ? (role == ImageRole::interpreter ? interpreter_base : pie_base) : 0;
    const auto raw_entry = field(file, 24, 8);
    if (raw_entry > std::numeric_limits<std::uint64_t>::max() - bias) return LoadError{"ELF entry overflows"};
    const auto entry = raw_entry + bias;
    const auto phoff = field(file, 32, 8);
    const auto phnum = field(file, 56, 2);
    if (phoff < elf_header_size || phnum == 0 || phnum > max_program_headers ||
        !contains(file.size(), phoff, phnum * program_header_size)) {
        return LoadError{"invalid program header table"};
    }
    const auto table = file.subspan(phoff, phnum * program_header_size);
    std::string interpreter;
    bool preceding_load = false;
    for (std::size_t index = 0; index < phnum; ++index) {
        const auto header = table.subspan(index * program_header_size, program_header_size);
        const auto segment = field(header, 0, 4);
        if (segment == PT_LOAD) preceding_load = true;
        if (segment != PT_INTERP) continue;
        const auto offset = field(header, 8, 8);
        const auto size = field(header, 32, 8);
        if (role != ImageRole::program || preceding_load || !interpreter.empty() || size < 2 || size > 256 ||
            !contains(file.size(), offset, size)) return LoadError{"invalid PT_INTERP declaration"};
        const auto bytes = file.subspan(offset, size);
        if (bytes.back() != 0 || std::ranges::find(bytes.first(size - 1), 0) != bytes.end() - 1) {
            return LoadError{"invalid PT_INTERP name"};
        }
        interpreter.assign(bytes.begin(), bytes.end() - 1);
        const auto expected = *profile == GuestProfile::aarch64 ? "/lib/ld-musl-aarch64.so.1" :
                              "/lib/ld-musl-riscv64-sf.so.1";
        if (interpreter != expected) return LoadError{"unsupported guest interpreter name"};
    }
    const bool dynamic = role == ImageRole::interpreter || !interpreter.empty();
    if (type == ET_DYN && !dynamic) return LoadError{"PIE requires a staged guest interpreter"};
    const auto alignment = frontend(*profile).instruction_alignment;
    if (entry % alignment != 0) return LoadError{"misaligned entry point"};
    bool entry_backed = false;
    std::optional<std::uint64_t> program_headers;
    std::optional<std::uint64_t> declared_program_headers;
    std::optional<FileMapping> tls, dynamic_table;
    std::vector<FileMapping> readable_loads;
    bool saw_load = false;
    std::uint64_t image_end{};
    for (std::size_t index = 0; index < phnum; ++index) {
        const auto header = file.subspan(phoff + index * program_header_size, program_header_size);
        const auto segment = field(header, 0, 4);
        const auto flags = field(header, 4, 4);
        const auto offset = field(header, 8, 8);
        const auto filesz = field(header, 32, 8);
        const auto raw_address = field(header, 16, 8);
        if (raw_address > std::numeric_limits<std::uint64_t>::max() - bias) {
            return LoadError{"ELF segment address overflows"};
        }
        const auto address = raw_address + bias;
        const auto memsz = field(header, 40, 8);
        const auto align = field(header, 48, 8);
        if (segment == PT_NULL || segment == PT_INTERP) continue;
        if (dynamic && segment == PT_DYNAMIC) {
            if (dynamic_table || filesz == 0 || filesz % 16 != 0 || filesz > memsz ||
                !contains(file.size(), offset, filesz)) return LoadError{"invalid PT_DYNAMIC declaration"};
            dynamic_table = FileMapping{offset, address, filesz};
            continue;
        }
        if (process && segment == PT_TLS) {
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
        if (segment == PT_GNU_STACK) {
            if ((flags & PF_X) != 0) return LoadError{"executable stack is unsupported"};
            continue;
        }
        if (process && segment == PT_PHDR) {
            const auto table_size = phnum * program_header_size;
            if (declared_program_headers || saw_load || offset != phoff ||
                filesz != table_size || memsz != table_size) {
                return LoadError{"invalid PT_PHDR declaration"};
            }
            declared_program_headers = address;
            continue;
        }
        if (segment == PT_NOTE || segment == PT_PHDR || segment == PT_GNU_EH_FRAME ||
            segment == PT_RISCV_ATTRIBUTES || (process && segment == PT_GNU_RELRO)) {
            if (!contains(file.size(), offset, filesz)) {
                return LoadError{"metadata program header exceeds file"};
            }
            continue;
        }
        if (segment != PT_LOAD) return LoadError{"unsupported program header type"};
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
        auto mapped_address = address;
        auto mapped_size = memsz;
        auto initial = filesz == 0 ? std::span<const std::uint8_t>{} : file.subspan(offset, filesz);
        if (dynamic) {
            const auto prefix = address % guest_page_size;
            if (prefix != offset % guest_page_size ||
                (bias != 0 && !contains(image_span, raw_address, memsz)) ||
                (bias == 0 && address + memsz > pie_base)) {
                return LoadError{"dynamic load outside the supported page layout"};
            }
            mapped_address -= prefix;
            mapped_size = (memsz + prefix + guest_page_size - 1) & ~(guest_page_size - 1);
            if (filesz != 0) initial = file.subspan(offset - prefix, filesz + prefix);
        }
        if (!memory.map(mapped_address, mapped_size, permissions(flags), initial)) {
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
    if (process && (!program_headers || image_end > stack_top - stack_size - guest_page_size)) {
        return LoadError{"Linux process requires mapped ELF headers and an image below the stack"};
    }
    const auto readable = [&](const FileMapping& item) {
        return std::ranges::any_of(readable_loads, [&](const FileMapping& mapping) {
            return item.offset >= mapping.offset &&
                   contains(mapping.size, item.offset - mapping.offset, item.size) &&
                   item.address == mapping.address + (item.offset - mapping.offset);
        });
    };
    if (tls && tls->size != 0 && !readable(*tls)) {
        return LoadError{"TLS template is outside its readable file mapping"};
    }
    if (dynamic) {
        if (!dynamic_table || !readable(*dynamic_table)) {
            return LoadError{"dynamic table is outside its readable file mapping"};
        }
        const auto bytes = file.subspan(dynamic_table->offset, dynamic_table->size);
        bool terminated = false;
        for (std::size_t offset = 0; offset < bytes.size(); offset += 16) {
            const auto tag = field(bytes, offset, 8);
            if (tag == DT_TEXTREL || (tag == DT_FLAGS && (field(bytes, offset + 8, 8) & DF_TEXTREL) != 0)) {
                return LoadError{"text relocations are unsupported"};
            }
            if (tag == DT_NULL) {
                terminated = true;
                break;
            }
        }
        if (!terminated) return LoadError{"unterminated dynamic table"};
    }
    return MappedImage{*profile, entry, program_headers.value_or(0), phnum, image_end, bias, std::move(interpreter)};
}

Image load(std::span<const std::uint8_t> file, ProcessConfig* process) {
    Machine machine;
    auto image = map_image(machine.memory, file, process ? ImageRole::program : ImageRole::freestanding);
    if (const auto* error = std::get_if<LoadError>(&image)) return *error;
    const auto& program = std::get<MappedImage>(image);
    machine.profile = program.profile;
    machine.cpu.pc = program.entry;
    if (!machine.memory.map(stack_top - stack_size, stack_size, permissions(PF_R | PF_W))) {
        return LoadError{"stack overlaps an ELF segment or exceeds the memory cap"};
    }
    machine.cpu.set_reg(frontend(machine.profile).linux_registers.stack_pointer, stack_top);
    if (process) {
        if (!valid_files(process->files)) return LoadError{"invalid staged guest input files"};
        std::uint64_t interpreter_bias{};
        if (!program.interpreter.empty()) {
            const auto input = std::ranges::find(process->files, program.interpreter, &GuestFile::name);
            if (input == process->files.end()) return LoadError{"guest interpreter was not staged"};
            const auto loader = map_image(machine.memory, input->bytes, ImageRole::interpreter);
            if (const auto* error = std::get_if<LoadError>(&loader)) return *error;
            const auto& mapped = std::get<MappedImage>(loader);
            if (mapped.profile != program.profile) return LoadError{"guest interpreter architecture does not match"};
            interpreter_bias = mapped.bias;
            machine.cpu.pc = mapped.entry;
        }
        if (!initialize_stack(machine, *process, program, interpreter_bias)) {
            return LoadError{"Linux process arguments or environment exceed the supported profile"};
        }
        auto& state = machine.process.emplace();
        state.files = std::move(process->files);
        state.heap_base = (program.end + guest_page_size - 1) & ~(guest_page_size - 1);
        state.program_break = state.heap_base;
        state.dynamic = interpreter_bias != 0;
    }
    return machine;
}

}

Image load_elf(std::span<const std::uint8_t> file) { return load(file, nullptr); }

Image load_elf(std::span<const std::uint8_t> file, ProcessConfig process) { return load(file, &process); }

}
