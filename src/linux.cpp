#include "execution.hpp"

#include <cerrno>
#include <utility>

namespace xenarch::detail {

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
    if (number != syscall_write) return Fault{Cause::unsupported_syscall, number};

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
