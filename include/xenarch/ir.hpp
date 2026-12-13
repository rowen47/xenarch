#pragma once

#include <cstdint>
#include <optional>
#include <variant>

namespace xenarch::ir {

/// Semantics for a 64-bit register machine with little-endian memory. Frontends
/// supply validated register indices, access widths, and instruction lengths.
enum class Alu { add, sub, bit_and, bit_or, bit_xor, shl, shr, sar, less, less_unsigned };
enum class Condition { equal, unequal, less, greater_equal, less_unsigned, greater_equal_unsigned };
struct Reg { std::uint8_t index; };
using Operand = std::variant<Reg, std::uint64_t>;

struct Integer {
    Alu op;
    Reg destination;
    Operand left;
    Operand right;
    bool word{}; // Truncate operands, use 5-bit shift counts, sign-extend result.
};
enum class MulDiv {
    multiply, multiply_high_signed, multiply_high_mixed, multiply_high_unsigned,
    divide_signed, divide_unsigned, remainder_signed, remainder_unsigned
};
struct ProductQuotient { MulDiv op; Reg destination, left, right; bool word; };
struct PcRelative { Reg destination; std::uint64_t offset; };
struct Load { Reg destination, base; std::uint64_t offset; std::uint8_t bytes; bool sign; };
struct Store { Reg source, base; std::uint64_t offset; std::uint8_t bytes; };
struct Branch { Condition condition; Reg left, right; std::uint64_t offset; };
struct Jump {
    Reg link;
    std::optional<Reg> base; // Empty uses the current PC.
    std::uint64_t offset;
    std::uint64_t target_mask;
};
enum class Effect { fence, environment_call, breakpoint };
using Operation = std::variant<Integer, ProductQuotient, PcRelative, Load, Store, Branch, Jump, Effect>;

}
