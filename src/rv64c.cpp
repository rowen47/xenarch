#include "xenarch/rv64.hpp"
#include "xenarch/bits.hpp"

#include <array>
#include <limits>

namespace xenarch::rv64 {
namespace {

using namespace ir;
constexpr Reg zero{0};
constexpr Reg sp{2};
constexpr auto address_mask = std::numeric_limits<std::uint64_t>::max();

constexpr std::uint64_t field(std::uint16_t bits, unsigned start, unsigned count = 1) {
    return (static_cast<unsigned>(bits) >> start) & ((1U << count) - 1);
}

constexpr Reg reg(std::uint64_t index) { return {static_cast<std::uint8_t>(index)}; }
constexpr Reg compact(std::uint64_t index) { return reg(8 + index); }

std::optional<Operation> quadrant_zero(std::uint16_t bits, std::uint64_t funct3) {
    const auto rd = compact(field(bits, 2, 3));
    const auto base = compact(field(bits, 7, 3));
    if (funct3 == 0) {
        const auto imm = (field(bits, 7, 4) << 6) | (field(bits, 11, 2) << 4) |
                         (field(bits, 5) << 3) | (field(bits, 6) << 2);
        if (imm != 0) return Integer{Alu::add, rd, sp, imm};
        return {};
    }
    const auto middle = field(bits, 10, 3) << 3;
    const auto word_offset = middle | (field(bits, 6) << 2) | (field(bits, 5) << 6);
    const auto double_offset = middle | (field(bits, 5, 2) << 6);
    switch (funct3) {
    case 2: return Load{rd, base, word_offset, 4, true};
    case 3: return Load{rd, base, double_offset, 8, false};
    case 6: return Store{rd, base, word_offset, 4};
    case 7: return Store{rd, base, double_offset, 8};
    default: return {};
    }
}

std::optional<Operation> compact_alu(std::uint16_t bits, std::uint64_t imm) {
    const auto rd = compact(field(bits, 7, 3));
    const auto source = compact(field(bits, 2, 3));
    const auto subop = field(bits, 5, 2);
    switch (field(bits, 10, 2)) {
    case 0: return Integer{Alu::shr, rd, rd, imm};
    case 1: return Integer{Alu::sar, rd, rd, imm};
    case 2: return Integer{Alu::bit_and, rd, rd, sign_extend<6>(imm)};
    case 3:
        if (field(bits, 12) == 0) {
            constexpr std::array ops{Alu::sub, Alu::bit_xor, Alu::bit_or, Alu::bit_and};
            return Integer{ops[subop], rd, rd, source};
        }
        if (subop < 2) return Integer{subop == 0 ? Alu::sub : Alu::add, rd, rd, source, ResultWidth::sign32};
        return {};
    }
    return {};
}

std::optional<Operation> quadrant_one(std::uint16_t bits, std::uint64_t funct3) {
    const auto rd = reg(field(bits, 7, 5));
    const auto imm = (field(bits, 12) << 5) | field(bits, 2, 5);
    const auto signed_imm = sign_extend<6>(imm);
    switch (funct3) {
    case 0: return Integer{Alu::add, rd, rd, signed_imm};
    case 1:
        if (rd.index != 0) return Integer{Alu::add, rd, rd, signed_imm, ResultWidth::sign32};
        return {};
    case 2: return Integer{Alu::add, rd, zero, signed_imm};
    case 3:
        if (imm == 0) return {};
        if (rd.index == sp.index) {
            const auto offset = (field(bits, 12) << 9) | (field(bits, 3, 2) << 7) |
                                (field(bits, 5) << 6) | (field(bits, 2) << 5) | (field(bits, 6) << 4);
            return Integer{Alu::add, sp, sp, sign_extend<10>(offset)};
        }
        return Integer{Alu::add, rd, zero, signed_imm << 12};
    case 4: return compact_alu(bits, imm);
    case 5: {
        const auto offset = (field(bits, 12) << 11) | (field(bits, 8) << 10) |
                            (field(bits, 9, 2) << 8) | (field(bits, 6) << 7) |
                            (field(bits, 7) << 6) | (field(bits, 2) << 5) |
                            (field(bits, 11) << 4) | (field(bits, 3, 3) << 1);
        return Jump{zero, {}, sign_extend<12>(offset), address_mask};
    }
    case 6:
    case 7: {
        const auto offset = (field(bits, 12) << 8) | (field(bits, 5, 2) << 6) |
                            (field(bits, 2) << 5) | (field(bits, 10, 2) << 3) | (field(bits, 3, 2) << 1);
        return Branch{funct3 == 6 ? Condition::equal : Condition::unequal, compact(field(bits, 7, 3)),
                      zero, sign_extend<9>(offset)};
    }
    }
    return {};
}

std::optional<Operation> quadrant_two(std::uint16_t bits, std::uint64_t funct3) {
    const auto rd = reg(field(bits, 7, 5));
    const auto rs2 = reg(field(bits, 2, 5));
    const auto high = field(bits, 12);
    switch (funct3) {
    case 0:
        return Integer{Alu::shl, rd, rd, (high << 5) | field(bits, 2, 5)};
    case 2:
        if (rd.index == 0) return {};
        return Load{rd, sp, (high << 5) | (field(bits, 4, 3) << 2) | (field(bits, 2, 2) << 6), 4, true};
    case 3:
        if (rd.index == 0) return {};
        return Load{rd, sp, (high << 5) | (field(bits, 5, 2) << 3) | (field(bits, 2, 3) << 6), 8, false};
    case 4:
        if (rs2.index != 0) return Integer{Alu::add, rd, high == 0 ? zero : rd, rs2};
        if (rd.index != 0) return Jump{reg(high), rd, 0, address_mask - 1};
        if (high != 0) return Effect::breakpoint;
        return {};
    case 6:
        return Store{rs2, sp, (field(bits, 9, 4) << 2) | (field(bits, 7, 2) << 6), 4};
    case 7:
        return Store{rs2, sp, (field(bits, 10, 3) << 3) | (field(bits, 7, 3) << 6), 8};
    default: return {};
    }
}

}

std::optional<ir::Operation> decode_compressed(std::uint16_t parcel) {
    const auto funct3 = field(parcel, 13, 3);
    switch (parcel & 3) {
    case 0: return quadrant_zero(parcel, funct3);
    case 1: return quadrant_one(parcel, funct3);
    case 2: return quadrant_two(parcel, funct3);
    default: return {};
    }
}

}
