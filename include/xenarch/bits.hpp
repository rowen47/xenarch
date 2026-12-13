#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace xenarch {

/// Interpret the low Width bits as a signed two's-complement value, modulo 2^64.
template<unsigned Width>
constexpr std::uint64_t sign_extend(std::uint64_t value) {
    static_assert(Width > 0 && Width < 64);
    constexpr auto sign = std::uint64_t{1} << (Width - 1);
    return ((value & ((sign << 1) - 1)) ^ sign) - sign;
}

/// Mask the least significant bits for widths from zero to 64.
constexpr std::uint64_t low_mask(unsigned bits) {
    return bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1;
}

// Combine four unsigned 32 x 32 products without a nonstandard wide type.
constexpr std::uint64_t high_product(std::uint64_t lhs, std::uint64_t rhs) {
    constexpr std::uint64_t mask = 0xffffffffU;
    const auto low = (lhs & mask) * (rhs & mask);
    const auto middle_left = (lhs >> 32) * (rhs & mask) + (low >> 32);
    const auto middle_right = (lhs & mask) * (rhs >> 32) + (middle_left & mask);
    return (lhs >> 32) * (rhs >> 32) + (middle_left >> 32) + (middle_right >> 32);
}

/// Read up to eight bytes in guest byte order.
constexpr std::uint64_t little_endian(std::span<const std::uint8_t> bytes) {
    std::uint64_t value{};
    for (std::size_t i = 0; i < bytes.size() && i < 8; ++i) {
        value |= std::uint64_t{bytes[i]} << (8 * i);
    }
    return value;
}

}
