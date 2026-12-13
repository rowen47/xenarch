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

inline constexpr unsigned word_bytes = 4;

struct ResolvedAddress { std::uint64_t access, updated; };
ResolvedAddress resolve_address(const Cpu& cpu, ir::Reg base, std::uint64_t offset, const ir::AddressForm& form);

FetchResult fetch_instruction(const Machine& machine, const GuestFrontend& guest, std::uint64_t pc);
bool execute(Machine& machine, const FetchResult& instruction, unsigned alignment,
             const RunOptions& options, std::size_t& output_used, RunResult& result);
RunResult run_blocks(Machine& machine, const RunOptions& options);
std::optional<Fault> linux_call(Machine& machine,
                                std::size_t output_limit, std::size_t& output_used,
                                RunResult& result);

}
