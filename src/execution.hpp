#pragma once

#include "xenarch/ir.hpp"
#include "xenarch/machine.hpp"

#include <variant>

namespace xenarch::detail {

struct Instruction {
    std::uint32_t word;
    ir::Operation operation;
};
using FetchResult = std::variant<Instruction, Fault>;

FetchResult fetch_instruction(const Machine& machine, std::uint64_t pc);
bool execute(Machine& machine, const FetchResult& instruction,
             const RunOptions& options, std::size_t& output_used, RunResult& result);
std::optional<Fault> linux_call(const Memory& memory, Cpu& cpu,
                                std::size_t output_limit, std::size_t& output_used,
                                RunResult& result);

}
