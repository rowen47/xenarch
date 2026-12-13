#include "floating.hpp"

#include "xenarch/bits.hpp"

#include <algorithm>
#include <bit>
#include <utility>

namespace xenarch::detail {
namespace {

using ir::FpBinaryKind;

// Round to nearest even with a nonzero right shift. The widest input is the
// 106-bit product of two binary64 significands.
std::pair<std::uint64_t, bool> round_significand(std::uint64_t high, std::uint64_t low, unsigned discard) {
    if (discard > 106) return {0, true};
    const bool high_round_bit = discard > 64;
    const auto shift = high_round_bit ? discard - 64 : discard;
    const auto discarded = high_round_bit ? high : low;
    const bool guard = ((discarded >> (shift - 1)) & 1) != 0;
    const bool sticky = (discarded & low_mask(shift - 1)) != 0 || (high_round_bit && low != 0);
    const auto quotient = high_round_bit ? high >> shift :
                          shift == 64 ? high : (high << (64 - shift)) | (low >> shift);
    return {quotient + (guard && (sticky || (quotient & 1) != 0)), guard || sticky};
}

constexpr std::uint32_t fp_invalid = 1, fp_overflow = 4, fp_underflow = 8, fp_inexact = 16;

struct BinaryFloatFormat {
    int fraction_bits, bias;
    std::uint64_t sign_mask;

    explicit BinaryFloatFormat(unsigned bytes)
        : fraction_bits(bytes == 4 ? 23 : 52), bias(bytes == 4 ? 127 : 1023),
          sign_mask(std::uint64_t{1} << (bytes * 8 - 1)) {}

    int minimum_exponent() const { return 1 - bias; }
    std::uint64_t leading() const { return std::uint64_t{1} << fraction_bits; }
    std::uint64_t infinity() const { return static_cast<std::uint64_t>(2 * bias + 1) * leading(); }

    // Normalize a finite, nonzero magnitude, including a subnormal input.
    std::pair<std::uint64_t, int> unpack(std::uint64_t magnitude) const {
        const auto encoded = static_cast<int>(magnitude >> fraction_bits);
        const auto fraction = magnitude & (leading() - 1);
        if (encoded != 0) return {fraction | leading(), encoded - bias};
        const auto shift = fraction_bits + 1 - std::bit_width(fraction);
        return {fraction << shift, minimum_exponent() - shift};
    }

    std::uint64_t pack(std::uint64_t sign, std::uint64_t rounded, int exponent, bool lost_bits,
                       bool tiny_before_rounding, std::uint32_t& fpsr) const {
        if (rounded == 2 * leading()) {
            rounded >>= 1;
            ++exponent;
        }
        if (exponent > bias) {
            fpsr |= fp_overflow | fp_inexact;
            return sign | infinity();
        }
        if (lost_bits) fpsr |= fp_inexact | (tiny_before_rounding ? fp_underflow : 0);
        const auto encoded = rounded >= leading() ? static_cast<std::uint64_t>(exponent + bias) : 0;
        return sign | (encoded << fraction_bits) | (rounded & (leading() - 1));
    }
};

std::uint64_t shift_with_sticky(std::uint64_t value, unsigned shift) {
    if (shift >= 64) return value != 0;
    return (value >> shift) | ((value & low_mask(shift)) != 0);
}

} // namespace

// The default FPCR selects nearest-even, gradual underflow and masked traps.
// The host floating-point environment plays no part in guest arithmetic.
std::uint64_t binary_float(std::uint64_t left, std::uint64_t right, const ir::FpBinary& op, std::uint32_t& fpsr) {
    const BinaryFloatFormat format(op.bytes);
    const auto sign_mask = format.sign_mask;
    const auto infinity = format.infinity();
    const auto quiet = format.leading() >> 1;
    const auto lm = left & (sign_mask - 1), rm = right & (sign_mask - 1);
    for (const auto operand_bits : {left, right}) {
        if ((operand_bits & (sign_mask - 1)) > infinity && (operand_bits & quiet) == 0) {
            fpsr |= fp_invalid;
            return operand_bits | quiet;
        }
    }
    if (lm > infinity || rm > infinity) return lm > infinity ? left : right;

    if (op.kind == FpBinaryKind::multiply) {
        const auto sign = (left ^ right) & sign_mask;
        if ((lm == infinity && rm == 0) || (rm == infinity && lm == 0)) {
            fpsr |= fp_invalid;
            return infinity | quiet;
        }
        if (lm == infinity || rm == infinity) return sign | infinity;
        if (lm == 0 || rm == 0) return sign;
        const auto [ls, le] = format.unpack(lm);
        const auto [rs, re] = format.unpack(rm);
        const auto low = ls * rs;
        const auto high = high_product(ls, rs);
        const auto product_bits = high != 0 ? 64 + std::bit_width(high) : std::bit_width(low);
        const auto exponent = le + re + product_bits - (2 * format.fraction_bits + 1);
        const auto denormal_shift = std::max(0, format.minimum_exponent() - exponent);
        const auto discard = static_cast<unsigned>(product_bits - 1 - format.fraction_bits + denormal_shift);
        const auto [rounded, lost_bits] = round_significand(high, low, discard);
        return format.pack(sign, rounded, exponent + denormal_shift, lost_bits, denormal_shift > 0, fpsr);
    }

    if (op.kind == FpBinaryKind::subtract) right ^= sign_mask;
    const auto opposite = ((left ^ right) & sign_mask) != 0;
    if (lm == infinity && rm == infinity && opposite) {
        fpsr |= fp_invalid;
        return infinity | quiet;
    }
    if (lm == infinity || rm == infinity) return lm == infinity ? left : right;
    if (lm == rm && opposite) return 0;
    if (lm == 0 || rm == 0) return lm == 0 ? right : left;

    const auto [larger, le] = format.unpack(std::max(lm, rm));
    const auto [smaller, se] = format.unpack(std::min(lm, rm));
    const auto sign = (lm >= rm ? left : right) & sign_mask;
    // Retain guard, round and sticky bits while aligning and normalizing.
    const auto aligned = shift_with_sticky(smaller << 3, static_cast<unsigned>(le - se));
    auto sum = opposite ? (larger << 3) - aligned : (larger << 3) + aligned;
    const auto normalize = format.fraction_bits + 4 - std::bit_width(sum);
    sum = normalize >= 0 ? sum << normalize : shift_with_sticky(sum, static_cast<unsigned>(-normalize));
    const auto exponent = le - normalize;
    const auto denormal_shift = std::max(0, format.minimum_exponent() - exponent);
    sum = shift_with_sticky(sum, static_cast<unsigned>(denormal_shift));
    const auto [rounded, lost_bits] = round_significand(0, sum, 3);
    return format.pack(sign, rounded, exponent + denormal_shift, lost_bits, denormal_shift > 0, fpsr);
}

std::uint64_t integer_to_float(std::uint64_t value, const ir::FpFromInteger& op, std::uint32_t& fpsr) {
    if (ir::is_32_bit(op.width)) value = op.signed_input ? sign_extend<32>(value) : value & 0xffffffffU;
    if (value == 0) return 0;
    const bool negative = op.signed_input && (value >> 63) != 0;
    const auto magnitude = negative ? std::uint64_t{0} - value : value;
    const BinaryFloatFormat format(op.bytes);
    const auto most_significant_bit = std::bit_width(magnitude) - 1;
    const auto exponent = most_significant_bit - op.fraction_bits;
    const auto align = format.fraction_bits - most_significant_bit;
    const auto sign = negative ? format.sign_mask : 0;
    if (align >= 0) {
        return format.pack(sign, magnitude << align, exponent, false, false, fpsr);
    }
    const auto [rounded, lost_bits] = round_significand(0, magnitude, static_cast<unsigned>(-align));
    return format.pack(sign, rounded, exponent, lost_bits, false, fpsr);
}

} // namespace xenarch::detail
