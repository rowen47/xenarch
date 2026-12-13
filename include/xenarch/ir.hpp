#pragma once

#include <cstdint>
#include <optional>
#include <variant>

namespace xenarch::ir {

/// Semantics for a 64-bit register machine with little-endian memory. Frontends
/// supply validated register indices, access widths, and instruction lengths.
enum class Alu { add, sub, bit_and, bit_or, bit_xor, shl, shr, sar, rotate_right, less, less_unsigned };
enum class Condition { equal, unequal, less, greater_equal, less_unsigned, greater_equal_unsigned };
struct Reg { std::uint8_t index; };
using Operand = std::variant<Reg, std::uint64_t>;

/// Width of evaluation and writeback policy are explicit, including A64 W
/// register writes and RV64 W instruction sign extension.
enum class ResultWidth : std::uint8_t { bits64, sign32, zero32 };
constexpr bool is_32_bit(ResultWidth width) { return width != ResultWidth::bits64; }

enum class FlagWrite : std::uint8_t { preserve, add, subtract, logical };
enum class ShiftKind : std::uint8_t { left, right, arithmetic, rotate };
struct Modifier {
    ShiftKind shift{ShiftKind::left};
    std::uint8_t amount{};
    std::uint8_t extend_bits{}; // Zero uses the operation width.
    bool sign{};
    bool invert{};
    constexpr bool plain() const { return amount == 0 && extend_bits == 0 && !invert; }
};

struct Integer {
    Alu op;
    Reg destination;
    Operand left;
    Operand right;
    ResultWidth width{ResultWidth::bits64};
    FlagWrite flags{FlagWrite::preserve};
    Modifier modifier{};
};
struct CarryArithmetic { Reg destination, left, right; ResultWidth width; bool subtract, set_flags; };
enum class MulDiv {
    multiply, multiply_high_signed, multiply_high_mixed, multiply_high_unsigned,
    divide_signed, divide_unsigned, remainder_signed, remainder_unsigned
};
struct ProductQuotient {
    MulDiv op;
    Reg destination, left, right;
    ResultWidth width{ResultWidth::bits64};
    bool zero_divisor_returns_zero{};
};
struct MultiplyAdd { Reg destination, left, right, accumulator; ResultWidth width; bool subtract; ResultWidth inputs{ResultWidth::bits64}; };
struct Insert { Reg destination; std::uint64_t mask, value; ResultWidth width; };
enum class FieldWrite { zero, sign, merge };
struct BitField {
    Reg destination, source;
    std::uint8_t rotate, last_bit;
    ResultWidth width;
    FieldWrite write;
};
struct PcRelative { Reg destination; std::uint64_t offset; std::uint64_t base_mask{~std::uint64_t{0}}; };
enum class AddressUpdate : std::uint8_t { none, before, after };
struct AddressForm {
    AddressUpdate update{};
    std::optional<Reg> index{};
    Modifier index_modifier{};
    bool pc_relative{};
    std::uint8_t base_alignment{1};
};
struct Load {
    Reg destination, base;
    std::uint64_t offset;
    std::uint8_t bytes;
    bool sign;
    ResultWidth width{ResultWidth::bits64};
    AddressForm address{};
};
struct Store { Reg source, base; std::uint64_t offset; std::uint8_t bytes; AddressForm address{}; };
struct Pair {
    Reg first, second, base;
    std::uint64_t offset;
    std::uint8_t bytes;
    bool load;
    AddressForm address;
};
struct Branch { Condition condition; Reg left, right; std::uint64_t offset; };
enum class FlagCondition : std::uint8_t {
    equal, unequal, carry, no_carry, negative, nonnegative, overflow, no_overflow,
    unsigned_higher, unsigned_lower_equal, signed_ge, signed_lt, signed_gt, signed_le, always, also_always
};
constexpr bool matches_flags(FlagCondition condition, std::uint8_t nzcv) {
    const bool n = (nzcv & 8) != 0, z = (nzcv & 4) != 0;
    const bool c = (nzcv & 2) != 0, v = (nzcv & 1) != 0;
    const auto code = static_cast<unsigned>(condition);
    bool matches{};
    switch (code >> 1) {
    case 0: matches = z; break;
    case 1: matches = c; break;
    case 2: matches = n; break;
    case 3: matches = v; break;
    case 4: matches = c && !z; break;
    case 5: matches = n == v; break;
    case 6: matches = !z && n == v; break;
    default: return true;
    }
    return matches != ((code & 1) != 0);
}

struct FlagBranch { FlagCondition condition; std::uint64_t offset; };
struct FlagCompare {
    Operand right;
    Reg left;
    FlagCondition condition;
    FlagWrite flags;
    ResultWidth width;
    std::uint8_t otherwise;
};
struct TestBranch { Reg source; std::uint64_t mask, offset; bool nonzero; };
enum class SelectElse { unchanged, increment, invert, negate };
struct Select { Reg destination, yes, no; FlagCondition condition; SelectElse otherwise; ResultWidth width; };
struct Jump {
    Reg link;
    std::optional<Reg> base; // Empty uses the current PC.
    std::uint64_t offset;
    std::uint64_t target_mask;
    bool fault_on_target{true};
};
struct ThreadPointer { Reg reg; bool write; };
enum class BitTransformKind : std::uint8_t { reverse, count_leading_zero, reverse_bytes16, reverse_bytes32, reverse_bytes64 };
struct BitTransform { Reg destination, source; ResultWidth width; BitTransformKind kind; };
struct ExtractPair { Reg destination, high, low; std::uint8_t offset; ResultWidth width; };
struct VectorTransfer {
    Reg base;
    std::uint64_t offset;
    AddressForm address;
    std::uint8_t vector;
    std::uint8_t bytes;
    bool load;
    std::optional<std::uint8_t> second{};
};
struct VectorMove { Reg general; std::uint8_t vector, offset, bytes; bool to_vector; };
struct VectorDuplicateByte { Reg source; std::uint8_t vector, bytes; };
struct VectorOr { std::uint8_t destination, left, right, bytes; };
struct VectorConstant { std::uint8_t destination, bytes; std::uint64_t bits; };
struct LaneShiftLeft { std::uint8_t destination, source, amount; };
struct ScalarMove { std::uint8_t destination, source, bytes; };
enum class FpRegisterAccess : std::uint8_t { read_control, read_status, write_status };
struct FpRegister { Reg general; FpRegisterAccess access; };
struct FpCompare {
    std::uint8_t left, right, bytes;
    bool zero, signal_all_nans;
    std::optional<FlagCondition> condition{};
    std::uint8_t otherwise{};
};
enum class FpBinaryKind : std::uint8_t { multiply, add, subtract, divide };
struct FpBinary { std::uint8_t destination, left, right, bytes; FpBinaryKind kind; };
struct FpFromInteger {
    std::uint8_t destination, bytes;
    std::variant<Reg, std::uint8_t> source; // General register or scalar SIMD lane index.
    ResultWidth width;
    bool signed_input;
    std::uint8_t fraction_bits{};
};
enum class FpUnaryKind : std::uint8_t { floor, ceil, truncate, square_root, absolute, negate };
struct FpUnary { std::uint8_t destination, source, bytes; FpUnaryKind kind; };
struct FpToInteger { std::uint8_t destination, source, bytes; ResultWidth width; bool signed_output, vector{}; };
struct FpFused {
    std::uint8_t destination, left, right, addend, bytes;
    bool negate_product, negate_addend;
};
struct Exclusive {
    Reg result, base, data;
    std::uint8_t bytes;
    bool load, sign_word;
    std::uint8_t base_alignment{1};
    bool check_store_on_match_only{};
};
enum class Effect { fence, environment_call, breakpoint, clear_exclusive };
using Operation = std::variant<Integer, CarryArithmetic, ProductQuotient, MultiplyAdd, Insert, BitField, PcRelative,
                               Load, Store, Pair, Branch, FlagBranch, TestBranch, Select, Jump, ThreadPointer,
                               BitTransform, VectorTransfer, VectorMove, VectorDuplicateByte, VectorOr, VectorConstant,
                               LaneShiftLeft, ScalarMove, FpRegister, FpCompare, FpBinary, FpFromInteger,
                               Exclusive, FlagCompare, ExtractPair, Effect, FpUnary, FpToInteger, FpFused>;

}
