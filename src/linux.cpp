#include "execution.hpp"

#include <cerrno>
#include <utility>

namespace xenarch::detail {

std::optional<Fault> linux_call(const Memory& memory, Cpu& cpu,
                                std::size_t output_limit, std::size_t& output_used,
                                RunResult& result) {
    constexpr unsigned syscall_write = 64;
    constexpr unsigned syscall_exit = 93;
    constexpr unsigned syscall_exit_group = 94;
    constexpr std::uint8_t a0 = 10, a1 = 11, a2 = 12, a7 = 17;
    const auto number = cpu.reg(a7);
    if (number == syscall_exit || number == syscall_exit_group) {
        result.stop = Stop::exited;
        result.exit_status = static_cast<std::uint8_t>(cpu.reg(a0));
        return {};
    }
    if (number != syscall_write) return Fault{Cause::unsupported_syscall, number};

    const auto fd = cpu.reg(a0);
    const auto address = cpu.reg(a1);
    const auto length = cpu.reg(a2);
    const auto return_error = [&cpu](unsigned error) {
        cpu.set_reg(a0, std::uint64_t{0} - error);
    };
    if (fd != 1 && fd != 2) {
        return_error(EBADF);
        return {};
    }
    if (length == 0) {
        cpu.set_reg(a0, 0);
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
    cpu.set_reg(a0, length);
    return {};
}

}
