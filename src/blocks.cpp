#include "native.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <vector>

namespace xenarch::detail {
namespace {

constexpr std::size_t block_length = 16;
constexpr std::size_t cache_entries = 256;

struct Block {
    std::uint64_t start{};
    std::array<FetchResult, block_length> instructions{};
    std::size_t size{};
    NativeCode native;
};

bool ends_block(const FetchResult& entry) {
    const auto* instruction = std::get_if<Instruction>(&entry);
    if (!instruction) return true;
    const auto& operation = instruction->operation;
    return std::holds_alternative<ir::Branch>(operation) ||
           std::holds_alternative<ir::FlagBranch>(operation) ||
           std::holds_alternative<ir::TestBranch>(operation) ||
           std::holds_alternative<ir::Jump>(operation) ||
           std::holds_alternative<ir::Effect>(operation);
}

/// Translation can discover later faults early. Only the executor publishes a
/// fault, after prior instructions have retired and if the budget permits it.
void translate(Block& block, Machine& machine, const GuestFrontend& guest, std::size_t native_limit) {
    block.start = machine.cpu.pc;
    block.size = 0;
    block.native = {};
    auto pc = block.start;
    for (auto& entry : block.instructions) {
        entry = fetch_instruction(machine, guest, pc);
        ++block.size;
        if (ends_block(entry)) break;
        pc += std::get<Instruction>(entry).length;
    }
    if (native_limit != 0) {
        const auto prefix = std::span(block.instructions).first(std::min(block.size, native_limit));
        block.native = NativeCode::compile(prefix, machine, block.start);
    }
}

}

RunResult run_blocks(Machine& machine, const RunOptions& options) {
    RunResult result;
    if (options.instruction_limit == 0) return result;
    std::size_t output_used{};
    const auto native_limit = options.backend == Backend::native && !options.trace
        ? static_cast<std::size_t>(std::min<std::uint64_t>(block_length, options.instruction_limit)) : 0;
    // Execution owns this cache. Guest stores cannot write executable regions.
    std::vector<Block> cache(cache_entries);
    const auto& guest = frontend(machine.profile);
    const unsigned cache_shift = guest.instruction_alignment == 2 ? 1U : 2U;
    while (result.retired < options.instruction_limit) {
        const auto key = machine.cpu.pc;
        auto& block = cache[(key >> cache_shift) % cache.size()];
        if (block.size == 0 || block.start != key) translate(block, machine, guest, native_limit);
        std::size_t i{};
        // Generated stores do not participate in the portable exclusive
        // monitor. Keep a live reservation on checked execution.
        if (block.native.instructions != 0 && block.native.instructions <= options.instruction_limit - result.retired &&
            !machine.memory.has_reservation()) {
            i = block.native.execute(machine.cpu);
            const bool guard_miss = i < block.native.instructions;
            result.retired += i;
            result.native_retired += i;
            result.native_memory_retired += guard_miss ? static_cast<unsigned>(
                std::popcount(block.native.memory_mask & ((std::uint32_t{1} << i) - 1))) :
                block.native.memory_instructions;
            result.native_guard_misses += guard_miss;
            if (options.observe_native) {
                options.observe_native(machine, {key, result.retired, result.native_retired,
                                                 result.native_memory_retired, guard_miss});
            }
        }
        if (i < block.size) {
            const auto generation = machine.memory.mapping_generation();
            for (; i < block.size && result.retired < options.instruction_limit; ++i) {
                if (!execute(machine, block.instructions[i], guest.instruction_alignment, options, output_used, result)) return result;
            }
            // A mapping syscall ends its block. Discard old backing pointers
            // before the next block can enter generated code.
            if (generation != machine.memory.mapping_generation()) {
                for (auto& entry : cache) entry = {};
            }
        }
    }
    return result;
}

}
