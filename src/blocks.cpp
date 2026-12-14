#include "native.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <limits>
#include <vector>

namespace xenarch::detail {
namespace {

constexpr std::size_t block_length = 16;
constexpr std::size_t compact_entries = 256;
constexpr unsigned process_set_bits = 10;
constexpr std::size_t process_sets = std::size_t{1} << process_set_bits;
constexpr unsigned promotion_replacements = 128;
using Clock = std::chrono::steady_clock;

std::uint64_t elapsed_ns(Clock::time_point start) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
}

struct Block {
    std::uint64_t start{};
    std::size_t size{};
    std::uint32_t visits{};
    unsigned poor_exits{};
    bool attempted{};
    NativeCode native;
    std::array<FetchResult, block_length> instructions{};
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

    void invalidate(const Memory& memory, TranslationProfile* profile, bool executable_changed) {
        for (auto& block : entries_) {
            if (block.native.mapping && (executable_changed || !block.native.valid_for(memory))) {
                if (profile) ++profile->native_invalidations;
                block.native = {};
                block.attempted = false;
                block.poor_exits = 0;
            }
            if (executable_changed) block.size = 0;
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
void translate(Block& block, const Machine& machine, const GuestFrontend& guest, std::uint64_t pc) {
    block.start = pc;
    block.size = 0;
    block.native = {};
    block.visits = 0;
    block.poor_exits = 0;
    block.attempted = false;
    for (auto& entry : block.instructions) {
        entry = fetch_instruction(machine, guest, pc);
        ++block.size;
        if (ends_block(entry)) break;
        pc += std::get<Instruction>(entry).length;
    }
}

void compile(Block& block, Machine& machine, std::size_t instruction_limit,
             TranslationProfile* profile, std::size_t executable_limit) {
    block.attempted = true;
    const auto prefix = std::span(block.instructions).first(std::min(block.size, instruction_limit));
    const auto start = profile ? Clock::now() : Clock::time_point{};
    block.native = NativeCode::compile(prefix, machine, block.start, profile, executable_limit);
    if (profile) {
        ++profile->compile_attempts;
        profile->compile_ns += elapsed_ns(start);
    }
}

template<bool allow_promotion, bool profiling, bool adaptive = false>
RunResult run_cached(Machine& machine, const RunOptions& options, std::size_t native_limit) {
    RunResult result;
    auto* const profile = profiling ? options.profile : nullptr;
    std::size_t output_used{};
    // Execution owns this cache. Guest stores cannot write executable regions.
    BlockCache<allow_promotion> cache;
    const auto& guest = frontend(machine.profile);
    const unsigned cache_shift = guest.instruction_alignment == 2 ? 1U : 2U;
    bool native_ready = !machine.memory.has_reservation();
    auto attempts_left = options.adaptive.max_compile_attempts;
    auto executable_left = options.adaptive.max_executable_bytes;
    const auto threshold = std::max(1U, options.adaptive.hot_threshold);
    // Keep the successor from the native ABI in the dispatcher. Publish it
    // before checked execution, observers and the return to the caller.
    auto pc = machine.cpu.pc;
    while (result.retired < options.instruction_limit) {
        const auto key = pc;
        auto& block = cache.entry(key, cache_shift);
        const bool hit = block.size != 0 && block.start == key;
        if constexpr (profiling) {
            profile->cache_hits += hit;
            profile->cache_misses += !hit;
            profile->cache_replacements += !hit && block.size != 0;
        }
        if (!hit) translate(block, machine, guest, key);
        if (block.native.instructions == 0 && !block.attempted && native_limit != 0) {
            if constexpr (adaptive) {
                if (attempts_left != 0 && executable_left != 0) {
                    if (block.visits < threshold) ++block.visits;
                    if (block.visits == threshold && native_ready &&
                        block.size <= options.instruction_limit - result.retired) {
                        machine.cpu.pc = pc;
                        --attempts_left;
                        compile(block, machine, native_limit, profile, executable_left);
                        executable_left -= block.native.mapped_bytes;
                    }
                }
            } else {
                machine.cpu.pc = pc;
                compile(block, machine, native_limit, profile, std::numeric_limits<std::size_t>::max());
            }
        }
        std::size_t i{};
        // Only checked execution can establish a reservation. A generated
        // prefix is entered with none, so a complete prefix leaves native
        // execution eligible without reloading the monitor on the hot path.
        if (block.native.instructions != 0 && block.native.instructions <= options.instruction_limit - result.retired &&
            native_ready) {
            NativeCode::Exit exit;
            if constexpr (profiling) {
                if ((profile->native_entries++ & 1023U) == 0) {
                    const auto start = Clock::now();
                    exit = block.native.execute(machine.cpu);
                    ++profile->native_samples;
                    profile->native_sample_ns += elapsed_ns(start);
                } else {
                    exit = block.native.execute(machine.cpu);
                }
            } else {
                exit = block.native.execute(machine.cpu);
            }
            pc = exit.pc;
            i = static_cast<std::size_t>(exit.retired);
            const bool guard_miss = i < block.native.instructions;
            result.retired += i;
            result.native_retired += i;
            result.native_memory_retired += guard_miss ? static_cast<unsigned>(
                std::popcount(block.native.memory_mask & ((std::uint32_t{1} << i) - 1))) :
                block.native.memory_instructions;
            result.native_guard_misses += guard_miss;
            if (options.observe_native) {
                machine.cpu.pc = pc;
                options.observe_native(machine, {key, result.retired, result.native_retired,
                                                 result.native_memory_retired, guard_miss});
                native_ready = !machine.memory.has_reservation();
            }
            if constexpr (adaptive) {
                if (guard_miss && i * 2 < block.native.instructions) {
                    if (++block.poor_exits == 3) {
                        block.native = {};
                        if constexpr (profiling) ++profile->guarded_demotions;
                    }
                } else if (block.poor_exits != 0) {
                    block.poor_exits = 0;
                }
            }
        }
        if (i < block.size) {
            if constexpr (profiling) ++profile->portable_entries;
            machine.cpu.pc = pc;
            const auto generation = machine.memory.mapping_generation();
            const auto executable_generation = machine.memory.executable_generation();
            for (; i < block.size && result.retired < options.instruction_limit; ++i) {
                if (!execute(machine, block.instructions[i], guest.instruction_alignment, options, output_used, result)) return result;
            }
            // Mapping syscalls end the block. Drop decoded text after an
            // executable mapping change and recheck embedded data windows.
            if (generation != machine.memory.mapping_generation()) {
                if constexpr (profiling) ++profile->mapping_changes;
                cache.invalidate(machine.memory, profile,
                                 executable_generation != machine.memory.executable_generation());
            }
            native_ready = !machine.memory.has_reservation();
            pc = machine.cpu.pc;
        }
    }
    machine.cpu.pc = pc;
    return result;
}

}

RunResult run_blocks(Machine& machine, const RunOptions& options) {
    if (options.instruction_limit == 0) return {};
    const bool adaptive = options.backend == Backend::adaptive;
    const auto native_limit = (options.backend == Backend::native || adaptive) && !options.trace
        ? static_cast<std::size_t>(std::min<std::uint64_t>(block_length, options.instruction_limit)) : 0;
    if (adaptive && native_limit != 0) {
        if (machine.process) {
            if (options.profile) return run_cached<true, true, true>(machine, options, native_limit);
            return run_cached<true, false, true>(machine, options, native_limit);
        }
        if (options.profile) return run_cached<false, true, true>(machine, options, native_limit);
        return run_cached<false, false, true>(machine, options, native_limit);
    }
    if (options.profile) {
        if (native_limit != 0 && machine.process) return run_cached<true, true>(machine, options, native_limit);
        return run_cached<false, true>(machine, options, native_limit);
    }
    if (native_limit != 0 && machine.process) return run_cached<true, false>(machine, options, native_limit);
    return run_cached<false, false>(machine, options, native_limit);
}

}
