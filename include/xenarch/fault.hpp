#pragma once

#include <cstdint>
#include <string_view>

namespace xenarch {

/// Synchronous guest fault or a controlled environment refusal.
enum class Cause {
    instruction_misaligned, instruction_access, illegal_instruction, breakpoint,
    load_misaligned, load_access, store_misaligned, store_access, unsupported_syscall
};

struct Fault {
    Cause cause;
    std::uint64_t value;
    bool operator==(const Fault&) const = default;
};

std::string_view name(Cause cause);

}
