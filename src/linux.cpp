#include "execution.hpp"

#include <algorithm>
#include <cerrno>
#include <limits>
#include <utility>

namespace xenarch::detail {
namespace {

constexpr std::uint64_t error(unsigned code) { return std::uint64_t{0} - code; }
constexpr unsigned data_permissions = static_cast<unsigned>(Access::read) | static_cast<unsigned>(Access::write);
constexpr std::uint64_t heap_limit = 1024U * 1024U;
constexpr std::uint64_t mapping_limit = 0x0000400001000000ULL;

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
            *slot = LinuxProcess::Descriptor{static_cast<std::size_t>(file - process.files.begin())};
            return 3U + static_cast<std::size_t>(slot - process.descriptors.begin());
        }
        name.push_back(static_cast<char>(byte));
    }
    return error(ENAMETOOLONG);
}

std::uint64_t read_input(Memory& memory, LinuxProcess& process, std::uint64_t fd,
                         std::uint64_t address, std::uint64_t count) {
    if (fd == 0) return 0; // No implicit host standard input.
    if (fd < 3 || fd - 3 >= process.descriptors.size()) return error(EBADF);
    auto& descriptor = process.descriptors[fd - 3];
    if (!descriptor) return error(EBADF);
    const auto& bytes = process.files[descriptor->file].bytes;
    const auto size = std::min<std::uint64_t>(count, bytes.size() - descriptor->offset);
    if (size == 0) return 0;
    if (!memory.write(address, std::span(bytes).subspan(descriptor->offset, size))) return error(EFAULT);
    descriptor->offset += static_cast<std::size_t>(size);
    return size;
}

std::uint64_t close_input(LinuxProcess& process, std::uint64_t fd) {
    if (fd < 3 || fd - 3 >= process.descriptors.size() || !process.descriptors[fd - 3]) return error(EBADF);
    process.descriptors[fd - 3].reset();
    return 0;
}

std::optional<std::uint64_t> process_call(Machine& machine, const LinuxRegisters& abi, std::uint64_t number) {
    auto& process = *machine.process;
    auto& memory = machine.memory;
    const auto a0 = machine.cpu.reg(abi.result);
    const auto a1 = machine.cpu.reg(abi.arg1);
    const auto a2 = machine.cpu.reg(abi.arg2);
    switch (number) {
    case 56: return open_input(machine, process, a0, a1, a2); // openat
    case 57: return close_input(process, a0);
    case 63: return read_input(memory, process, a0, a1, a2);
    case 96: return 1; // set_tid_address for the single guest thread.
    case 214: return set_break(memory, process, a0);
    case 215: { // munmap a whole anonymous mapping
        const auto mapping = process.mappings.find(a0);
        if (mapping == process.mappings.end() || a1 == 0 || a1 > mapping->second ||
            page_round(a1) != mapping->second || !memory.resize_data(a0, 0)) return error(EINVAL);
        process.mappings.erase(mapping);
        return 0;
    }
    case 222: { // mmap anonymous private data pages
        constexpr std::uint64_t anonymous_private = 0x22;
        if (a0 != 0 || a1 == 0 || (a2 & ~std::uint64_t{data_permissions}) != 0 ||
            machine.cpu.reg(abi.arg3) != anonymous_private ||
            static_cast<std::uint32_t>(machine.cpu.reg(abi.arg4)) != 0xffffffffU ||
            machine.cpu.reg(abi.arg5) != 0) return error(EINVAL);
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

}

std::optional<Fault> linux_call(Machine& machine,
                                std::size_t output_limit, std::size_t& output_used,
                                RunResult& result) {
    constexpr unsigned syscall_write = 64;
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
    if (number != syscall_write) {
        if (machine.process) {
            if (const auto result_value = process_call(machine, abi, number)) {
                cpu.set_reg(abi.result, *result_value);
                return {};
            }
        }
        return Fault{Cause::unsupported_syscall, number};
    }

    const auto fd = cpu.reg(abi.result);
    const auto address = cpu.reg(abi.arg1);
    const auto length = cpu.reg(abi.arg2);
    const auto return_error = [&cpu, &abi](unsigned error) {
        cpu.set_reg(abi.result, std::uint64_t{0} - error);
    };
    if (fd != 1 && fd != 2) {
        return_error(EBADF);
        return {};
    }
    if (length == 0) {
        cpu.set_reg(abi.result, 0);
        return {};
    }
    if (length > output_limit - output_used) {
        return_error(ENOSPC);
        return {};
    }
    if (!memory.allows(address, static_cast<std::size_t>(length), Access::read)) {
        return_error(EFAULT);
        return {};
    }

    if (!result.output.empty() && result.output.back().descriptor == fd) {
        auto& bytes = result.output.back().bytes;
        const auto start = bytes.size();
        bytes.resize(start + static_cast<std::size_t>(length));
        memory.read(address, std::span(bytes).subspan(start));
    } else {
        Output output{static_cast<unsigned>(fd), std::vector<std::uint8_t>(length)};
        memory.read(address, output.bytes);
        result.output.push_back(std::move(output));
    }
    output_used += static_cast<std::size_t>(length);
    cpu.set_reg(abi.result, length);
    return {};
}

}
