#pragma once

#include "xenarch/fault.hpp"
#include "xenarch/guest.hpp"
#include "xenarch/memory.hpp"
#include "xenarch/process.hpp"

#include <array>
#include <functional>
#include <iosfwd>
#include <optional>

namespace xenarch {

namespace detail { struct NativeCode; }

class Cpu {
public:
    static constexpr std::uint8_t register_count = 32;
    std::uint64_t pc{};
    std::uint64_t thread_pointer{};
    std::uint8_t nzcv{}; // N, Z, C, V in the low four bits.
    std::uint32_t fpsr{};
    std::array<std::array<std::uint8_t, 16>, 32> vectors{};

    /// Out-of-range indices throw as host API errors. Writes to x0 are ignored.
    std::uint64_t reg(std::uint8_t index) const { return registers_.at(index); }
    void set_reg(std::uint8_t index, std::uint64_t value) {
        if (index != 0) registers_.at(index) = value;
    }
    bool operator==(const Cpu&) const = default;

private:
    friend struct detail::NativeCode;
    std::array<std::uint64_t, register_count + 1> registers_{};
};

struct Machine {
    Cpu cpu;
    Memory memory;
    GuestProfile profile{GuestProfile::rv64im};
    std::optional<LinuxProcess> process;

    unsigned instruction_alignment() const { return frontend(profile).instruction_alignment; }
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
    std::uint64_t native_retired{}; ///< Instructions handled by generated host code.
    std::uint64_t native_memory_retired{};
    std::uint64_t native_guard_misses{};
};

enum class Backend { interpreter, blocks, native, adaptive };

inline constexpr std::size_t default_output_limit = 64U * 1024U;

struct NativeBlockExit {
    std::uint64_t start_pc;
    std::uint64_t retired;
    std::uint64_t native_retired;
    std::uint64_t native_memory_retired;
    bool guard_miss;
};

/// Optional per-run counters. Timing is diagnostic and perturbs execution.
struct TranslationProfile {
    std::uint64_t cache_hits{}, cache_misses{}, cache_replacements{}, mapping_changes{};
    std::uint64_t native_invalidations{}, native_entries{}, portable_entries{};
    std::uint64_t compile_attempts{}, compiled_blocks{}, compile_ns{}, allocation_ns{};
    std::uint64_t code_bytes{}, executable_bytes{}, register_loads{}, register_stores{};
    std::uint64_t native_samples{}, native_sample_ns{};
    std::uint64_t guarded_demotions{};
};

/// Experimental per-run limits. Executable bytes are charged cumulatively
/// in host pages, including code that was later retired or evicted.
struct AdaptiveOptions {
    std::uint32_t hot_threshold{64};
    std::uint32_t max_compile_attempts{4096};
    std::size_t max_executable_bytes{8U * 1024U * 1024U};
};

struct RunOptions {
    std::uint64_t instruction_limit{1'000'000};
    std::size_t output_limit{default_output_limit};
    std::ostream* trace{}; // One record per attempted instruction.
    Backend backend{Backend::interpreter};
    // Synchronous, read-only observation after materializing each native exit.
    std::function<void(const Machine&, const NativeBlockExit&)> observe_native{};
    TranslationProfile* profile{}; // Reset at entry. Caller owns the storage.
    AdaptiveOptions adaptive{};
};

/// Run synchronously with exclusive access to machine. Observers may inspect
/// the supplied state but must not mutate it or re-enter execution.
/// Faults preserve the faulting PC and do not retire the instruction.
/// A successfully handled terminating ECALL retires.
RunResult run(Machine& machine, const RunOptions& options = {});

}
