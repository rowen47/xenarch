#pragma once

#include "xenarch/fault.hpp"
#include "xenarch/memory.hpp"

#include <array>
#include <iosfwd>
#include <optional>

namespace xenarch {

namespace detail { struct NativeCode; }

class Cpu {
public:
    static constexpr std::uint8_t register_count = 32;
    std::uint64_t pc{};

    /// Out-of-range indices throw as host API errors. Writes to x0 are ignored.
    std::uint64_t reg(std::uint8_t index) const { return registers_.at(index); }
    void set_reg(std::uint8_t index, std::uint64_t value) {
        if (index != 0) registers_.at(index) = value;
    }
    bool operator==(const Cpu&) const = default;

private:
    friend struct detail::NativeCode;
    std::array<std::uint64_t, register_count> registers_{};
};

struct Machine {
    Cpu cpu;
    Memory memory;
};

struct Output {
    unsigned descriptor;
    std::vector<std::uint8_t> bytes;
    bool operator==(const Output&) const = default;
};

enum class Stop { exited, fault, instruction_limit };

struct RunResult {
    Stop stop{Stop::instruction_limit};
    std::uint64_t retired{};
    std::optional<Fault> fault;
    std::uint8_t exit_status{};
    std::vector<Output> output;
    std::uint64_t native_retired{}; ///< Instructions executed as generated host code.
};

enum class Backend { interpreter, blocks, native };

inline constexpr std::size_t default_output_limit = 64U * 1024U;

struct RunOptions {
    std::uint64_t instruction_limit{1'000'000};
    std::size_t output_limit{default_output_limit};
    std::ostream* trace{}; // One record per attempted instruction.
    Backend backend{Backend::interpreter};
};

/// Run synchronously. On faults, PC identifies the faulting instruction and
/// retired excludes it. A successfully handled terminating ECALL retires.
RunResult run(Machine& machine, const RunOptions& options = {});

}
