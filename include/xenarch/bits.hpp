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

/// Read up to eight bytes in guest byte order.
constexpr std::uint64_t little_endian(std::span<const std::uint8_t> bytes) {
    std::uint64_t value{};
    for (std::size_t i = 0; i < bytes.size() && i < 8; ++i) {
        value |= std::uint64_t{bytes[i]} << (8 * i);
    }
    return value;
}

}
