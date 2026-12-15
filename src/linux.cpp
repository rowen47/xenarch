#include "execution.hpp"
#include "xenarch/bits.hpp"

#include <algorithm>
#include <cerrno>
#include <elf.h>
#include <limits>
#include <utility>

namespace xenarch::detail {
namespace {

constexpr std::uint64_t error(unsigned code) { return std::uint64_t{0} - code; }
constexpr unsigned data_permissions = static_cast<unsigned>(Access::read) | static_cast<unsigned>(Access::write);
constexpr std::uint64_t heap_limit = 1024U * 1024U;
constexpr std::uint64_t mapping_size = 16U * 1024U * 1024U;
constexpr std::uint64_t mapping_limit = anonymous_mapping_base + mapping_size;
constexpr std::size_t max_io_vectors = 64;
constexpr std::uint64_t unblockable_signals = (std::uint64_t{1} << (9 - 1)) | (std::uint64_t{1} << (19 - 1));

struct IoSlice { std::uint64_t address, length; };

std::optional<std::vector<IoSlice>> io_vectors(const Memory& memory,
                                             std::uint64_t address, std::uint64_t count) {
    if (!memory.allows(address, 16 * count, Access::read)) return {};
    std::vector<IoSlice> slices;
    slices.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        std::array<std::uint8_t, 16> data;
        if (!memory.read(address + i * data.size(), data)) return {};
        slices.push_back({little_endian(std::span(data).first<8>()),
                          little_endian(std::span(data).last<8>())});
    }
    return slices;
}

bool is_open(const LinuxProcess& process, std::uint64_t fd) {
    if (fd < 3) return process.standard_open[fd];
    return fd - 3 < process.descriptors.size() && process.descriptors[fd - 3].has_value();
}

void encode_word(std::span<std::uint8_t, 8> bytes, std::uint64_t value) {
    for (unsigned i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::uint8_t>(value >> (8 * i));
}

std::uint64_t realtime(Memory& memory, std::uint64_t clock, std::uint64_t address) {
    if (clock != 0) return error(EINVAL); // CLOCK_REALTIME only.
    constexpr std::uint64_t virtual_epoch = 946684800; // 2000-01-01 UTC.
    std::array<std::uint8_t, 16> time{};
    encode_word(std::span(time).first<8>(), virtual_epoch);
    return memory.write(address, time) ? 0 : error(EFAULT);
}

std::uint64_t signal_mask(Memory& memory, LinuxProcess& process, std::uint64_t operation,
                          std::uint64_t input, std::uint64_t output, std::uint64_t size) {
    if (size != 8 || (input != 0 && operation > 2)) return error(EINVAL);
    std::array<std::uint8_t, 8> next{}, prior{};
    if (input != 0 && !memory.read(input, next)) return error(EFAULT);
    encode_word(prior, process.blocked_signals);
    if (output != 0 && !memory.write(output, prior)) return error(EFAULT);
    if (input != 0) {
        const auto filtered = little_endian(next) & ~unblockable_signals;
        switch (operation) {
        case 0: process.blocked_signals |= filtered; break;
        case 1: process.blocked_signals &= ~filtered; break;
        case 2: process.blocked_signals = filtered; break;
        }
    }
    return 0;
}

// Lua registers a SIGINT disposition around protected calls. This profile
// round-trips the guest disposition and mask without delivering signals.
std::uint64_t signal_action(Machine& machine, std::uint64_t signal, std::uint64_t input,
                            std::uint64_t output, std::uint64_t size) {
    if (size != 8 || signal != 2) return error(EINVAL);
    auto& memory = machine.memory;
    auto& current = machine.process->interrupt_action;
    const bool restorer = machine.profile == GuestProfile::aarch64;
    const auto width = restorer ? 32U : 24U;
    std::array<std::uint8_t, 32> next{};
    if (input != 0) {
        if (!memory.read(input, std::span(next).first(width))) return error(EFAULT);
        constexpr std::uint64_t restart = 0x10000000, use_restorer = 0x04000000;
        const auto flags = little_endian(std::span(next).subspan<8, 8>());
        if ((flags & ~(restart | (restorer ? use_restorer : 0))) != 0) return error(EINVAL);
        auto mask = std::span<std::uint8_t, 8>(next.data() + width - 8, 8);
        encode_word(mask, little_endian(mask) & ~unblockable_signals);
    }
    if (output != 0 && !memory.write(output, std::span(current).first(width))) return error(EFAULT);
    if (input != 0) current = next;
    return 0;
}

std::uint64_t page_round(std::uint64_t size) {
    return (size + guest_page_size - 1) & ~(guest_page_size - 1);
}

std::uint64_t set_break(Memory& memory, LinuxProcess& process, std::uint64_t requested) {
    const auto base = process.heap_base;
    if (requested < base || requested - base > heap_limit) return process.program_break;
    const auto prior_size = page_round(process.program_break - base);
    const auto next_size = page_round(requested - base);
    if (next_size != prior_size) {
        const auto changed = prior_size == 0 ? memory.map(base, next_size, data_permissions) :
                                               memory.resize_data(base, next_size);
        if (!changed) return process.program_break;
    }
    process.program_break = requested;
    return requested;
}

std::uint64_t remap_anonymous(Memory& memory, LinuxProcess& process, std::uint64_t base,
                              std::uint64_t old_size, std::uint64_t requested, std::uint64_t flags) {
    constexpr std::uint64_t may_move = 1;
    if (old_size == 0 || old_size > mapping_size || requested == 0 || (flags & ~may_move) != 0) {
        return error(EINVAL);
    }
    const auto mapping = process.mappings.find(base);
    if (mapping == process.mappings.end() || page_round(old_size) != mapping->second ||
        !memory.allows(base, mapping->second, Access::read) || !memory.allows(base, mapping->second, Access::write)) {
        return error(EFAULT);
    }
    if (requested > mapping_size) return error(ENOMEM);
    const auto size = page_round(requested);
    if (size <= mapping_limit - base && memory.resize_data(base, size)) {
        mapping->second = size;
        process.next_mapping = std::max(process.next_mapping, base + size);
        return base;
    }

    const auto destination = process.next_mapping;
    if (flags != may_move || size > mapping_limit - destination || !memory.remap_data(base, destination, size)) {
        return error(ENOMEM);
    }
    auto moved = process.mappings.extract(mapping);
    moved.key() = destination;
    moved.mapped() = size;
    process.mappings.insert(std::move(moved));
    process.next_mapping += size;
    return destination;
}

std::uint64_t open_input(const Machine& machine, LinuxProcess& process, std::uint64_t directory,
                         std::uint64_t address, std::uint64_t flags) {
    constexpr std::uint32_t cwd = static_cast<std::uint32_t>(-100); // AT_FDCWD
    constexpr std::uint64_t close_on_exec = 02000000;
    if (static_cast<std::uint32_t>(directory) != cwd) return error(EBADF);
    const auto large_file = machine.profile == GuestProfile::aarch64 ? 0400000U : 0100000U;
    if ((flags & ~(close_on_exec | large_file)) != 0) return error(EACCES);
    std::string name;
    for (unsigned i = 0; i < 256; ++i) {
        std::uint8_t byte{};
        if (i > std::numeric_limits<std::uint64_t>::max() - address ||
            !machine.memory.read(address + i, std::span(&byte, 1))) return error(EFAULT);
        if (byte == 0) {
            const auto file = std::ranges::find(process.files, name, &GuestFile::name);
            if (file == process.files.end()) return error(ENOENT);
            const auto slot = std::ranges::find_if(process.descriptors, [](const auto& fd) { return !fd; });
            if (slot == process.descriptors.end()) return error(EMFILE);
            *slot = LinuxProcess::Descriptor{static_cast<std::size_t>(file - process.files.begin()),
                                             0, (flags & close_on_exec) != 0};
            return 3U + static_cast<std::size_t>(slot - process.descriptors.begin());
        }
        name.push_back(static_cast<char>(byte));
    }
    return error(ENAMETOOLONG);
}

std::uint64_t read_input(Memory& memory, LinuxProcess& process, std::uint64_t fd,
                         std::span<const IoSlice> slices) {
    if (!is_open(process, fd) || fd == 1 || fd == 2) return error(EBADF);
    if (fd == 0) return 0; // No implicit host standard input.
    auto& descriptor = *process.descriptors[fd - 3];
    const auto& bytes = process.files[descriptor.file].bytes;
    const auto initial = descriptor.offset;
    if (initial >= bytes.size()) return 0;
    auto offset = initial;
    for (const auto& slice : slices) {
        const auto size = std::min<std::uint64_t>(slice.length, bytes.size() - offset);
        if (size != 0 && !memory.allows(slice.address, size, Access::write)) return error(EFAULT);
        offset += size;
    }
    for (const auto& slice : slices) {
        const auto size = std::min<std::uint64_t>(slice.length, bytes.size() - descriptor.offset);
        if (size != 0) memory.write(slice.address, std::span(bytes).subspan(descriptor.offset, size));
        descriptor.offset += size;
    }
    return offset - initial;
}

std::uint64_t seek_input(LinuxProcess& process, std::uint64_t fd, std::uint64_t delta, std::uint64_t origin) {
    if (!is_open(process, fd)) return error(EBADF);
    if (fd < 3) return error(ESPIPE);
    auto& descriptor = *process.descriptors[fd - 3];
    if (origin > 2) return error(EINVAL);
    const auto start = origin == 1 ? descriptor.offset : origin == 2 ? process.files[descriptor.file].bytes.size() : 0;
    constexpr auto largest = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    if (delta > largest) {
        if (std::uint64_t{0} - delta > start) return error(EINVAL);
    } else if (delta > largest - start) {
        return error(EOVERFLOW);
    }
    descriptor.offset = start + delta;
    return descriptor.offset;
}

std::uint64_t close_input(LinuxProcess& process, std::uint64_t fd) {
    if (!is_open(process, fd)) return error(EBADF);
    if (fd < 3) process.standard_open[fd] = false;
    else process.descriptors[fd - 3].reset();
    return 0;
}

std::uint64_t stat_input(Memory& memory, const LinuxProcess& process, std::uint64_t fd, std::uint64_t address) {
    if (fd < 3 || !is_open(process, fd)) return error(EBADF);
    const auto index = process.descriptors[fd - 3]->file;
    const auto size = process.files[index].bytes.size();
    // RV64 and AArch64 use the same 128-byte little-endian kernel stat layout.
    std::array<std::uint8_t, 128> bytes{};
    const auto put = [&](unsigned offset, unsigned length, std::uint64_t value) {
        for (unsigned i = 0; i < length; ++i) bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
    };
    put(0, 8, 1); // Synthetic device and stable per-file inode.
    put(8, 8, index + 1);
    put(16, 4, 0100444);
    put(20, 4, 1);
    put(24, 4, 1000);
    put(28, 4, 1000);
    put(48, 8, size);
    put(56, 4, guest_page_size);
    put(64, 8, (size + 511) / 512);
    return memory.write(address, bytes) ? 0 : error(EFAULT);
}

bool shared_elf(std::span<const std::uint8_t> bytes, GuestProfile profile) {
    if (bytes.size() < 64 || bytes[0] != ELFMAG0 || bytes[1] != ELFMAG1 ||
        bytes[2] != ELFMAG2 || bytes[3] != ELFMAG3 || bytes[EI_CLASS] != ELFCLASS64 ||
        bytes[EI_DATA] != ELFDATA2LSB || bytes[EI_VERSION] != EV_CURRENT ||
        little_endian(bytes.subspan(16, 2)) != ET_DYN) return false;
    const auto machine = little_endian(bytes.subspan(18, 2));
    const auto flags = little_endian(bytes.subspan(48, 4));
    if (profile == GuestProfile::aarch64) return machine == EM_AARCH64 && flags == 0;
    return machine == EM_RISCV &&
           (flags & ~(profile == GuestProfile::rv64imc ? std::uint64_t{EF_RISCV_RVC} : 0)) == 0;
}

bool in_mapping_arena(std::uint64_t base, std::uint64_t size) {
    return base >= anonymous_mapping_base && base <= mapping_limit && size <= mapping_limit - base;
}

void forget_changed_mappings(LinuxProcess& process, std::uint64_t base, std::uint64_t size) {
    std::erase_if(process.mappings, [&](const auto& entry) {
        return entry.first < base + size && base < entry.first + entry.second;
    });
}

std::uint64_t map_dynamic(Machine& machine, const LinuxRegisters& abi, std::uint64_t base,
                         std::uint64_t length, std::uint64_t prot) {
    constexpr unsigned exec = static_cast<unsigned>(Access::execute);
    constexpr unsigned private_map = 0x02, fixed = 0x10, anonymous = 0x20;
    auto& process = *machine.process;
    const auto flags = machine.cpu.reg(abi.arg3);
    const auto fd = machine.cpu.reg(abi.arg4);
    const auto offset = machine.cpu.reg(abi.arg5);
    const bool is_fixed = (flags & fixed) != 0;
    const bool is_anonymous = (flags & anonymous) != 0;
    if (length == 0 || length > mapping_size || prot > 7 || (prot & 6U) == 6U ||
        (flags & private_map) == 0 || (flags & ~(private_map | fixed | anonymous)) != 0 ||
        base % guest_page_size != 0 || offset % guest_page_size != 0) return error(EINVAL);
    if (is_anonymous && (offset != 0 || static_cast<std::uint32_t>(fd) != 0xffffffffU ||
                         (prot & exec) != 0)) return error(EINVAL);
    if (is_anonymous && is_fixed && base == process.heap_base && length == guest_page_size && prot == 0) {
        return machine.memory.guard_data_prefix(base, length) ? base : error(ENOMEM);
    }

    const auto size = page_round(length);
    const auto address = is_fixed ? base : process.next_mapping;
    if (!in_mapping_arena(address, size)) return error(ENOMEM);
    std::span<const std::uint8_t> initial;
    auto accessible = size;
    if (!is_anonymous) {
        if (fd < 3 || !is_open(process, fd)) return error(EBADF);
        const auto& file = process.files[process.descriptors[fd - 3]->file].bytes;
        if ((prot & exec) != 0 && !shared_elf(file, machine.profile)) return error(ENOEXEC);
        accessible = offset < file.size() ? std::min(size, page_round(file.size() - offset)) : 0;
        if (accessible != 0) initial = std::span(file).subspan(offset, std::min(size, file.size() - offset));
    }
    const auto access = accessible == 0 ? 0U : static_cast<unsigned>(prot);
    const auto mapped = is_fixed ? machine.memory.replace(address, size, access, initial) :
                                   machine.memory.map(address, size, access, initial);
    if (!mapped) return error(ENOMEM);
    // Musl reserves whole images with a file mapping which can extend past
    // EOF. Full pages beyond EOF remain inaccessible until replaced.
    if (accessible != 0 && accessible < size) {
        machine.memory.protect(address + accessible, size - accessible, 0);
    }
    if (is_fixed) forget_changed_mappings(process, address, size);
    else {
        process.next_mapping += size;
        if (is_anonymous) process.mappings.emplace(address, size);
    }
    return address;
}

std::optional<std::uint64_t> process_call(Machine& machine, const LinuxRegisters& abi, std::uint64_t number) {
    auto& process = *machine.process;
    auto& memory = machine.memory;
    const auto a0 = machine.cpu.reg(abi.result);
    const auto a1 = machine.cpu.reg(abi.arg1);
    const auto a2 = machine.cpu.reg(abi.arg2);
    if (process.dynamic) {
        switch (number) {
        case 25: { // F_GETFD and F_SETFD on staged descriptors.
            if (a0 < 3 || !is_open(process, a0)) return error(EBADF);
            auto& descriptor = *process.descriptors[a0 - 3];
            if (a1 == 1) return descriptor.close_on_exec ? 1 : 0;
            if (a1 != 2 || a2 > 1) return error(EINVAL);
            descriptor.close_on_exec = a2 != 0;
            return 0;
        }
        case 80: return stat_input(memory, process, a0, a1);
        case 215: {
            if (a0 % guest_page_size != 0 || a1 == 0 || a1 > mapping_size) return error(EINVAL);
            const auto size = page_round(a1);
            if (!in_mapping_arena(a0, size) || !memory.unmap(a0, size)) return error(EINVAL);
            forget_changed_mappings(process, a0, size);
            return 0;
        }
        case 222: return map_dynamic(machine, abi, a0, a1, a2);
        case 226: {
            if (a0 % guest_page_size != 0 || a1 > mapping_size || (a2 & ~std::uint64_t{data_permissions}) != 0) {
                return error(EINVAL);
            }
            if (a1 == 0) return 0;
            const auto size = page_round(a1);
            if (((a2 & 1U) != 0 && !memory.allows(a0, size, Access::read)) ||
                ((a2 & 2U) != 0 && !memory.allows(a0, size, Access::write))) return error(EACCES);
            if (!memory.protect(a0, size, static_cast<unsigned>(a2))) return error(ENOMEM);
            forget_changed_mappings(process, a0, size);
            return 0;
        }
        case 283: { // membarrier, restricted to the single guest thread.
            constexpr std::uint64_t expedited = 8, register_expedited = 16;
            if (a1 != 0) return error(EINVAL);
            if (a0 == 0) return expedited | register_expedited;
            if (a0 == register_expedited) {
                process.private_barrier_registered = true;
                return 0;
            }
            if (a0 != expedited) return error(EINVAL);
            // Execution is synchronous, with no peer guest thread to fence.
            return process.private_barrier_registered ? 0 : error(EPERM);
        }
        default: break;
        }
    }
    switch (number) {
    case 29: return error(is_open(process, a0) ? ENOTTY : EBADF); // No terminal or device ioctls.
    case 56: return open_input(machine, process, a0, a1, a2); // openat
    case 57: return close_input(process, a0);
    case 62: return seek_input(process, a0, a1, a2);
    case 63: {
        const std::array slices{IoSlice{a1, a2}};
        return read_input(memory, process, a0, slices);
    }
    case 65: { // readv
        if (!is_open(process, a0) || a0 == 1 || a0 == 2) return error(EBADF);
        if (a2 > max_io_vectors) return error(EINVAL);
        const auto slices = io_vectors(memory, a1, a2);
        return slices ? read_input(memory, process, a0, *slices) : error(EFAULT);
    }
    case 96: return 1; // set_tid_address for the single guest thread.
    case 113: return realtime(memory, a0, a1); // clock_gettime
    case 134: return signal_action(machine, a0, a1, a2, machine.cpu.reg(abi.arg3)); // rt_sigaction
    case 135: return signal_mask(memory, process, a0, a1, a2, machine.cpu.reg(abi.arg3)); // rt_sigprocmask
    case 214: return set_break(memory, process, a0);
    case 215: { // munmap a whole anonymous mapping
        const auto mapping = process.mappings.find(a0);
        if (mapping == process.mappings.end() || a1 == 0 || a1 > mapping->second ||
            page_round(a1) != mapping->second || !memory.resize_data(a0, 0)) return error(EINVAL);
        process.mappings.erase(mapping);
        return 0;
    }
    case 216: return remap_anonymous(memory, process, a0, a1, a2, machine.cpu.reg(abi.arg3));
    case 222: { // mmap anonymous private data pages
        constexpr std::uint64_t anonymous_private = 0x22;
        constexpr std::uint64_t fixed = 0x10;
        if (a1 == 0 || (a2 & ~std::uint64_t{data_permissions}) != 0 ||
            static_cast<std::uint32_t>(machine.cpu.reg(abi.arg4)) != 0xffffffffU ||
            machine.cpu.reg(abi.arg5) != 0) return error(EINVAL);
        const auto flags = machine.cpu.reg(abi.arg3);
        if (flags == (anonymous_private | fixed)) {
            // musl mallocng replaces its first allocated heap page with an
            // inaccessible guard. Only that exact replacement is supported.
            if (a0 != process.heap_base || a1 != guest_page_size || a2 != 0) return error(EINVAL);
            return memory.guard_data_prefix(a0, a1) ? a0 : error(ENOMEM);
        }
        if (flags != anonymous_private || a0 != 0) return error(EINVAL);
        const auto address = process.next_mapping;
        if (a1 > mapping_limit - address) return error(ENOMEM);
        const auto size = page_round(a1);
        if (!memory.map(address, size, static_cast<unsigned>(a2))) return error(ENOMEM);
        process.mappings.emplace(address, size);
        process.next_mapping += size;
        return address;
    }
    default: return {};
    }
}

std::uint64_t capture(const Memory& memory, unsigned fd, std::span<const IoSlice> slices,
                      std::size_t output_limit, std::size_t& output_used, RunResult& result) {
    std::size_t total{};
    for (const auto& slice : slices) {
        if (slice.length > output_limit - output_used - total) return error(ENOSPC);
        if (slice.length != 0 && !memory.allows(slice.address, slice.length, Access::read)) return error(EFAULT);
        total += static_cast<std::size_t>(slice.length);
    }
    if (total == 0) return 0;
    if (result.output.empty() || result.output.back().descriptor != fd) result.output.push_back({fd, {}});
    auto& data = result.output.back().bytes;
    auto offset = data.size();
    data.resize(offset + total);
    for (const auto& slice : slices) {
        if (slice.length != 0) memory.read(slice.address, std::span(data).subspan(offset, slice.length));
        offset += static_cast<std::size_t>(slice.length);
    }
    output_used += total;
    return total;
}

}

std::optional<Fault> linux_call(Machine& machine,
                                std::size_t output_limit, std::size_t& output_used,
                                RunResult& result) {
    constexpr unsigned syscall_write = 64;
    constexpr unsigned syscall_writev = 66;
    constexpr unsigned syscall_exit = 93;
    constexpr unsigned syscall_exit_group = 94;
    const auto& abi = frontend(machine.profile).linux_registers;
    auto& cpu = machine.cpu;
    const auto& memory = machine.memory;
    const auto number = cpu.reg(abi.syscall_number);
    if (number == syscall_exit || number == syscall_exit_group) {
        result.stop = Stop::exited;
        result.exit_status = static_cast<std::uint8_t>(cpu.reg(abi.result));
        return {};
    }
    if (number != syscall_write && !(number == syscall_writev && machine.process)) {
        if (machine.process) {
            if (const auto result_value = process_call(machine, abi, number)) {
                cpu.set_reg(abi.result, *result_value);
                return {};
            }
        }
        return Fault{Cause::unsupported_syscall, number};
    }

    const auto fd = cpu.reg(abi.result);
    if ((fd != 1 && fd != 2) || (machine.process && !is_open(*machine.process, fd))) {
        cpu.set_reg(abi.result, error(EBADF));
        return {};
    }
    const auto start = cpu.reg(abi.arg1);
    const auto count = cpu.reg(abi.arg2);
    std::uint64_t value{};
    if (number == syscall_write) {
        const std::array slices{IoSlice{start, count}};
        value = capture(memory, static_cast<unsigned>(fd), slices, output_limit, output_used, result);
    } else if (count > max_io_vectors) {
        value = error(EINVAL);
    } else {
        const auto slices = io_vectors(memory, start, count);
        value = slices ? capture(memory, static_cast<unsigned>(fd), *slices, output_limit, output_used, result)
                       : error(EFAULT);
    }
    cpu.set_reg(abi.result, value);
    return {};
}

}
