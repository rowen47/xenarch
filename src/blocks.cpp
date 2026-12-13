#include "native.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <vector>

namespace xenarch::detail {
namespace {

constexpr std::size_t block_length = 16;
constexpr std::size_t compact_entries = 256;
constexpr unsigned process_set_bits = 10;
constexpr std::size_t process_sets = std::size_t{1} << process_set_bits;
constexpr unsigned promotion_replacements = 128;

struct Block {
    std::uint64_t start{};
    std::array<FetchResult, block_length> instructions{};
    std::size_t size{};
    NativeCode native;
};

template<bool allow_promotion>
class BlockCache {
public:
    Block& entry(std::uint64_t pc, unsigned alignment_shift) {
        const auto parcel = pc >> alignment_shift;
        if constexpr (!allow_promotion) return entries_[parcel & (compact_entries - 1)];

        if (victims_.empty()) {
            auto& compact = entries_[parcel & (compact_entries - 1)];
            if (compact.size == 0 || compact.start == pc || ++replacements_ < promotion_replacements) return compact;

            // Keep small programs on the compact table. Once replacements
            // accumulate, give a native Linux process two ways per set.
            entries_ = std::vector<Block>(process_sets * 2);
            victims_.resize(process_sets);
        }
        const auto hash = parcel ^ (parcel >> process_set_bits) ^ (parcel >> (2 * process_set_bits));
        const auto set = hash & (process_sets - 1);
        auto& first = entries_[set * 2];
        auto& second = entries_[set * 2 + 1];
        if (first.size != 0 && first.start == pc) return first;
        if (second.size != 0 && second.start == pc) return second;
        if (first.size == 0) return first;
        if (second.size == 0) return second;
        auto& victim = victims_[set];
        auto& selected = entries_[set * 2 + victim];
        victim ^= 1;
        return selected;
    }

    void clear() {
        for (auto& block : entries_) {
            block.size = 0;
            block.native = {};
        }
    }

private:
    unsigned replacements_{};
    std::vector<Block> entries_ = std::vector<Block>(compact_entries);
    std::vector<std::uint8_t> victims_;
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

template<bool allow_promotion>
RunResult run_cached(Machine& machine, const RunOptions& options, std::size_t native_limit) {
    RunResult result;
    std::size_t output_used{};
    // Execution owns this cache. Guest stores cannot write executable regions.
    BlockCache<allow_promotion> cache;
    const auto& guest = frontend(machine.profile);
    const unsigned cache_shift = guest.instruction_alignment == 2 ? 1U : 2U;
    bool native_ready = !machine.memory.has_reservation();
    while (result.retired < options.instruction_limit) {
        const auto key = machine.cpu.pc;
        auto& block = cache.entry(key, cache_shift);
        if (block.size == 0 || block.start != key) translate(block, machine, guest, native_limit);
        std::size_t i{};
        // Only checked execution can establish a reservation. A generated
        // prefix is entered with none, so a complete prefix leaves native
        // execution eligible without reloading the monitor on the hot path.
        if (block.native.instructions != 0 && block.native.instructions <= options.instruction_limit - result.retired &&
            native_ready) {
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
                native_ready = !machine.memory.has_reservation();
            }
        }
        if (i < block.size) {
            const auto generation = machine.memory.mapping_generation();
            for (; i < block.size && result.retired < options.instruction_limit; ++i) {
                if (!execute(machine, block.instructions[i], guest.instruction_alignment, options, output_used, result)) return result;
            }
            // A mapping syscall ends its block. Discard old backing pointers
            // before the next block can enter generated code.
            if (generation != machine.memory.mapping_generation()) cache.clear();
            native_ready = !machine.memory.has_reservation();
        }
    }
    return result;
}

}

RunResult run_blocks(Machine& machine, const RunOptions& options) {
    if (options.instruction_limit == 0) return {};
    const auto native_limit = options.backend == Backend::native && !options.trace
        ? static_cast<std::size_t>(std::min<std::uint64_t>(block_length, options.instruction_limit)) : 0;
    if (native_limit != 0 && machine.process) return run_cached<true>(machine, options, native_limit);
    return run_cached<false>(machine, options, native_limit);
}

}
