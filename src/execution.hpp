#pragma once

#include "xenarch/ir.hpp"
#include "xenarch/machine.hpp"

#include <variant>

namespace xenarch::detail {

struct Instruction {
    std::uint32_t word;
    ir::Operation operation;
    std::uint8_t length{4};
};
using FetchResult = std::variant<Instruction, Fault>;

inline constexpr unsigned rv64_instruction_bytes = 4;

FetchResult fetch_instruction(const Machine& machine, std::uint64_t pc);
bool execute(Machine& machine, const FetchResult& instruction,
             const RunOptions& options, std::size_t& output_used, RunResult& result);
RunResult run_blocks(Machine& machine, const RunOptions& options);
std::optional<Fault> linux_call(const Memory& memory, Cpu& cpu,
                                std::size_t output_limit, std::size_t& output_used,
                                RunResult& result);

}
