#include "xenarch/rv64.hpp"
#include "xenarch/bits.hpp"

#include <array>
#include <limits>

namespace xenarch::rv64 {
namespace {

using namespace ir;
constexpr auto all_bits = std::numeric_limits<std::uint64_t>::max();

std::optional<Alu> alu_register(unsigned funct3, unsigned funct7, bool word) {
    if (funct7 == 0x20) {
        if (funct3 == 0) return Alu::sub;
        if (funct3 == 5) return Alu::sar;
        return {};
    }
    if (funct7 != 0 || (word && funct3 != 0 && funct3 != 1 && funct3 != 5)) {
        return {};
    }
    constexpr std::array operations{
        Alu::add, Alu::shl, Alu::less, Alu::less_unsigned,
        Alu::bit_xor, Alu::shr, Alu::bit_or, Alu::bit_and
    };
    return operations[funct3];
}

std::optional<Operation> immediate(std::uint32_t bits, Reg rd, Reg rs1, bool word) {
    const auto funct3 = (bits >> 12) & 7;
    const auto imm = bits >> 20;
    if (funct3 == 1 || funct3 == 5) {
        const unsigned width = word ? 5 : 6;
        const auto upper = imm >> width;
        const auto arithmetic = 0x400U >> width;
        if (upper != 0 && (funct3 != 5 || upper != arithmetic)) {
            return {};
        }
        const auto op = funct3 == 1 ? Alu::shl : upper == 0 ? Alu::shr : Alu::sar;
        return Integer{op, rd, rs1, std::uint64_t{imm & ((1U << width) - 1)}, word ? ResultWidth::sign32 : ResultWidth::bits64};
    }
    const auto op = alu_register(funct3, 0, word);
    if (!op) return {};
    return Integer{*op, rd, rs1, sign_extend<12>(imm), word ? ResultWidth::sign32 : ResultWidth::bits64};
}

}

std::optional<ir::Operation> decode(std::uint32_t bits) {
    const Reg rd{static_cast<std::uint8_t>((bits >> 7) & 31)};
    const Reg rs1{static_cast<std::uint8_t>((bits >> 15) & 31)};
    const Reg rs2{static_cast<std::uint8_t>((bits >> 20) & 31)};
    const auto opcode = bits & 0x7f;
    const auto funct3 = (bits >> 12) & 7;
    const auto imm = sign_extend<12>(bits >> 20);

    switch (opcode) {
    case 0x37:
        return Integer{Alu::add, rd, std::uint64_t{0}, sign_extend<32>(bits & 0xfffff000U)};
    case 0x17:
        return PcRelative{rd, sign_extend<32>(bits & 0xfffff000U)};
    case 0x13:
    case 0x1b:
        return immediate(bits, rd, rs1, opcode == 0x1b);
    case 0x33:
    case 0x3b: {
        const bool word = opcode == 0x3b;
        const auto funct7 = bits >> 25;
        if (funct7 == 1) {
            if (word && funct3 >= 1 && funct3 <= 3) return {};
            constexpr std::array operations{
                MulDiv::multiply, MulDiv::multiply_high_signed, MulDiv::multiply_high_mixed,
                MulDiv::multiply_high_unsigned, MulDiv::divide_signed, MulDiv::divide_unsigned,
                MulDiv::remainder_signed, MulDiv::remainder_unsigned,
            };
            return ProductQuotient{operations[funct3], rd, rs1, rs2, word ? ResultWidth::sign32 : ResultWidth::bits64};
        }
        const auto op = alu_register(funct3, funct7, word);
        if (op) return Integer{*op, rd, rs1, rs2, word ? ResultWidth::sign32 : ResultWidth::bits64};
        return {};
    }
    case 0x03:
        if (funct3 == 7) return {};
        return Load{rd, rs1, imm, static_cast<std::uint8_t>(1U << (funct3 & 3)), funct3 < 3};
    case 0x23:
        if (funct3 > 3) return {};
        return Store{rs2, rs1, sign_extend<12>(((bits >> 25) << 5) | rd.index),
                     static_cast<std::uint8_t>(1U << funct3)};
    case 0x2f: {
        if (funct3 != 2 && funct3 != 3) return {};
        const auto operation = bits >> 27;
        const auto size = static_cast<std::uint8_t>(1U << funct3);
        if (operation == 2 && rs2.index == 0) return Exclusive{rd, rs1, rs2, size, true, size == 4};
        if (operation == 3) return Exclusive{rd, rs1, rs2, size, false, false};
        return {};
    }
    case 0x63: {
        constexpr std::array conditions{
            Condition::equal, Condition::unequal, Condition::less, Condition::greater_equal,
            Condition::less_unsigned, Condition::greater_equal_unsigned
        };
        if (funct3 == 2 || funct3 == 3) return {};
        const auto offset = ((bits >> 31) << 12) | ((bits & 0x80) << 4) |
                            ((bits >> 20) & 0x7e0) | ((bits >> 7) & 0x1e);
        return Branch{conditions[funct3 < 2 ? funct3 : funct3 - 2], rs1, rs2, sign_extend<13>(offset)};
    }
    case 0x6f: {
        const auto offset = ((bits >> 31) << 20) | (bits & 0xff000) |
                            ((bits >> 9) & 0x800) | ((bits >> 20) & 0x7fe);
        return Jump{rd, std::nullopt, sign_extend<21>(offset), all_bits};
    }
    case 0x67:
        if (funct3 == 0) return Jump{rd, rs1, imm, all_bits - 1};
        return {};
    case 0x0f:
        // A base hart treats reserved FENCE configurations as normal FENCE.
        if (funct3 == 0) return Effect::fence;
        return {};
    case 0x73:
        if (bits == 0x00000073) return Effect::environment_call;
        if (bits == 0x00100073) return Effect::breakpoint;
        return {};
    default:
        return {};
    }
}

}
