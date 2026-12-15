#include "xenarch/aarch64.hpp"

#include "xenarch/bits.hpp"

#include <array>
#include <bit>
#include <limits>

namespace xenarch::aarch64 {
namespace {

using namespace ir;
constexpr auto all = std::numeric_limits<std::uint64_t>::max();
constexpr Reg zero{0};
constexpr auto x64 = ResultWidth::bits64;
constexpr auto w32 = ResultWidth::zero32;

constexpr unsigned field(std::uint32_t word, unsigned start, unsigned count = 1) {
    return (word >> start) & ((1U << count) - 1);
}

constexpr std::uint64_t low_mask(unsigned bits) {
    return bits == 64 ? all : (std::uint64_t{1} << bits) - 1;
}

constexpr Modifier extension(unsigned option, unsigned shift) {
    return {ShiftKind::left, static_cast<std::uint8_t>(shift),
            static_cast<std::uint8_t>(8U << (option & 3)), option >= 4};
}

std::optional<std::uint64_t> logical_mask(unsigned n, unsigned immr, unsigned imms, unsigned bits) {
    const unsigned encoded = (n << 6) | (imms ^ 63U);
    if (encoded < 2) return {};
    const unsigned size = 1U << (std::bit_width(encoded) - 1);
    const unsigned levels = size - 1;
    const unsigned last = imms & levels;
    if (last == levels || size > bits) return {};
    const unsigned rotate = immr & levels;
    const auto ones = low_mask(last + 1);
    const auto element = rotate == 0 ? ones : ((ones >> rotate) | (ones << (size - rotate))) & low_mask(size);
    std::uint64_t result{};
    for (unsigned i = 0; i < bits; i += size) result |= element << i;
    return result;
}

std::optional<Operation> arithmetic(std::uint32_t word, ResultWidth width, unsigned bits) {
    const unsigned rd = field(word, 0, 5), rn = field(word, 5, 5), rm = field(word, 16, 5);
    const bool subtract = field(word, 30) != 0, set = field(word, 29) != 0;
    const auto op = subtract ? Alu::sub : Alu::add;
    const auto flags = set ? (subtract ? FlagWrite::subtract : FlagWrite::add) : FlagWrite::preserve;
    if ((word & 0x1f800000U) == 0x11000000U) {
        const auto immediate = std::uint64_t{field(word, 10, 12)} << (field(word, 22) * 12);
        return Integer{op, reg(rd, !set), reg(rn, true), immediate, width, flags};
    }
    if ((word & 0x1fe00000U) == 0x0b200000U) {
        const auto amount = field(word, 10, 3);
        if (amount > 4) return {};
        return Integer{op, reg(rd, !set), reg(rn, true), reg(rm), width, flags,
                       extension(field(word, 13, 3), amount)};
    }
    const auto amount = field(word, 10, 6);
    const auto shift = field(word, 22, 2);
    if (amount >= bits || shift == 3 || field(word, 21)) return {};
    return Integer{op, reg(rd), reg(rn), reg(rm), width, flags,
                   {static_cast<ShiftKind>(shift), static_cast<std::uint8_t>(amount)}};
}

std::optional<Operation> logical(std::uint32_t word, ResultWidth width, unsigned bits) {
    constexpr std::array opcodes{Alu::bit_and, Alu::bit_or, Alu::bit_xor, Alu::bit_and};
    const auto opc = field(word, 29, 2);
    const auto flags = opc == 3 ? FlagWrite::logical : FlagWrite::preserve;
    const auto rd = field(word, 0, 5);
    const auto rn = reg(field(word, 5, 5));
    if ((word & 0x1f800000U) == 0x12000000U) {
        const auto mask = logical_mask(field(word, 22), field(word, 16, 6), field(word, 10, 6), bits);
        if (!mask) return {};
        return Integer{opcodes[opc], reg(rd, opc != 3), rn, *mask, width, flags};
    }
    const auto amount = field(word, 10, 6);
    if (amount >= bits) return {};
    return Integer{opcodes[opc], reg(rd), rn, reg(field(word, 16, 5)), width, flags,
                   {static_cast<ShiftKind>(field(word, 22, 2)), static_cast<std::uint8_t>(amount),
                    0, false, field(word, 21) != 0}};
}

std::optional<Operation> memory(std::uint32_t word) {
    const bool vector = field(word, 26) != 0;
    const auto encoded_size = field(word, 30, 2);
    const auto opc = field(word, 22, 2);
    const bool quad = vector && opc >= 2;
    if (vector && (quad ? encoded_size != 0 : encoded_size != 3)) return {}; // D and Q transfers.
    const auto size = quad ? 4U : encoded_size;
    const auto bytes = static_cast<std::uint8_t>(1U << size);
    const unsigned rn = field(word, 5, 5), rt = field(word, 0, 5);
    const auto target = reg(rt);
    const auto base = reg(rn, true);
    AddressForm address;
    address.base_alignment = rn == 31 ? 16 : 1;
    std::uint64_t offset{};
    if (field(word, 24)) {
        offset = std::uint64_t{field(word, 10, 12)} << size;
    } else if (field(word, 21)) {
        const auto option = field(word, 13, 3);
        if ((option & 2) == 0 || field(word, 10, 2) != 2) return {};
        address.index = reg(field(word, 16, 5));
        address.index_modifier = extension(option, field(word, 12) ? size : 0);
    } else {
        offset = sign_extend<9>(field(word, 12, 9));
        const auto mode = field(word, 10, 2);
        if (mode == 2 || (!vector && mode != 0 && rn != 31 && rn == rt)) return {};
        address.update = mode == 1 ? AddressUpdate::after : mode == 3 ? AddressUpdate::before : AddressUpdate::none;
    }
    if (vector) return VectorTransfer{base, offset, address, static_cast<std::uint8_t>(rt), bytes, (opc & 1) != 0};
    if (opc == 0) return Store{target, base, offset, bytes, address};
    if (opc == 1) return Load{target, base, offset, bytes, false, x64, address};
    if (opc == 2 && bytes < 8) return Load{target, base, offset, bytes, true, x64, address};
    if (opc == 3 && bytes < 4) return Load{target, base, offset, bytes, true, w32, address};
    return {};
}

std::optional<Operation> pair(std::uint32_t word) {
    const auto width = field(word, 30, 2);
    const bool vector = field(word, 26) != 0;
    const auto mode = field(word, 23, 2);
    const bool load = field(word, 22) != 0;
    const unsigned rn = field(word, 5, 5), first = field(word, 0, 5), second = field(word, 10, 5);
    if ((vector ? (width != 1 && width != 2) : (width != 0 && width != 2)) || mode == 0 ||
        (load && first == second) ||
        (!vector && mode != 2 && rn != 31 && (rn == first || rn == second))) return {};
    const auto bytes = static_cast<std::uint8_t>(vector ? 4U << width : width == 0 ? 4 : 8);
    AddressForm address;
    address.base_alignment = rn == 31 ? 16 : 1;
    address.update = mode == 1 ? AddressUpdate::after : mode == 3 ? AddressUpdate::before : AddressUpdate::none;
    const auto base = reg(rn, true);
    const auto offset = sign_extend<7>(field(word, 15, 7)) * bytes;
    if (vector) return VectorTransfer{base, offset, address, static_cast<std::uint8_t>(first),
                                      bytes, load, static_cast<std::uint8_t>(second)};
    return Pair{reg(first), reg(second), base, offset, bytes, load, address};
}

}

std::optional<ir::Operation> decode(std::uint32_t word) {
    const bool full = field(word, 31) != 0;
    const auto width = full ? x64 : w32;
    const auto bits = full ? 64U : 32U;
    const auto rd = reg(field(word, 0, 5));
    const auto rn = reg(field(word, 5, 5));
    const auto rm = reg(field(word, 16, 5));
    if ((word & 0x1fe0fc00U) == 0x1a000000U) {
        return CarryArithmetic{rd, rn, rm, width, field(word, 30) != 0, field(word, 29) != 0};
    }
    if ((word & 0x1f800000U) == 0x11000000U || (word & 0x1f000000U) == 0x0b000000U) {
        return arithmetic(word, width, bits);
    }
    if ((word & 0x1f800000U) == 0x12000000U || (word & 0x1f000000U) == 0x0a000000U) {
        return logical(word, width, bits);
    }
    if ((word & 0x1f800000U) == 0x12800000U) {
        const auto offset = field(word, 21, 2) * 16;
        const auto value = std::uint64_t{field(word, 5, 16)} << offset;
        if (offset >= bits) return {};
        switch (field(word, 29, 2)) {
        case 0: return Integer{Alu::add, rd, zero, ~value, width};
        case 2: return Integer{Alu::add, rd, zero, value, width};
        case 3: return Insert{rd, std::uint64_t{0xffff} << offset, value, width};
        default: return {};
        }
    }
    if ((word & 0x1f800000U) == 0x13000000U) {
        const auto kind = field(word, 29, 2);
        const auto rotate = static_cast<std::uint8_t>(field(word, 16, 6));
        const auto last = static_cast<std::uint8_t>(field(word, 10, 6));
        constexpr std::array modes{FieldWrite::sign, FieldWrite::merge, FieldWrite::zero};
        if (kind >= modes.size() || field(word, 22) != full || rotate >= bits || last >= bits) return {};
        return BitField{rd, rn, rotate, last, width, modes[kind]};
    }
    if ((word & 0x7fa00000U) == 0x13800000U) {
        const auto offset = field(word, 10, 6);
        if (field(word, 22) != full || offset >= bits) return {};
        return ExtractPair{rd, rn, rm, static_cast<std::uint8_t>(offset), width};
    }
    if ((word & 0x1f000000U) == 0x10000000U) {
        const auto immediate = sign_extend<21>((field(word, 5, 19) << 2) | field(word, 29, 2));
        return PcRelative{rd, full ? immediate << 12 : immediate, full ? all << 12 : all};
    }
    if ((word & 0x7c000000U) == 0x14000000U) {
        return Jump{full ? reg(30) : zero, {}, sign_extend<26>(field(word, 0, 26)) << 2, all};
    }
    if ((word & 0xff000010U) == 0x54000000U) {
        return FlagBranch{static_cast<FlagCondition>(field(word, 0, 4)), sign_extend<19>(field(word, 5, 19)) << 2};
    }
    if ((word & 0x7e000000U) == 0x34000000U) {
        return TestBranch{rd, low_mask(bits), sign_extend<19>(field(word, 5, 19)) << 2, field(word, 24) != 0};
    }
    if ((word & 0x7e000000U) == 0x36000000U) {
        const auto bit = field(word, 19, 5) + (full ? 32U : 0U);
        return TestBranch{rd, std::uint64_t{1} << bit, sign_extend<14>(field(word, 5, 14)) << 2, field(word, 24) != 0};
    }
    switch (word & 0xfffffc1fU) {
    case 0xd61f0000U: case 0xd65f0000U: return Jump{zero, rn, 0, all, false};
    case 0xd63f0000U: return Jump{reg(30), rn, 0, all, false};
    default: break;
    }
    if ((word & 0x3b000000U) == 0x39000000U || (word & 0x3b000000U) == 0x38000000U) return memory(word);
    if ((word & 0xbfe07c00U) == 0x88007c00U || (word & 0xbfff7c00U) == 0x885f7c00U) {
        const bool load = field(word, 22) != 0;
        const auto base = field(word, 5, 5);
        const auto data = field(word, 0, 5);
        const auto status = field(word, 16, 5);
        if (!load && (status == data || (status == base && base != 31))) return {};
        const auto size = static_cast<std::uint8_t>(field(word, 30) ? 8 : 4);
        return Exclusive{load ? rd : reg(status), reg(base, true), rd, size, load, false,
                         static_cast<std::uint8_t>(base == 31 ? 16 : 1), true};
    }
    if ((word & 0x3a000000U) == 0x28000000U) return pair(word);
    if ((word & 0x3f000000U) == 0x18000000U) {
        const auto opc = field(word, 30, 2);
        if (opc == 3) return {};
        const auto bytes = static_cast<std::uint8_t>(opc == 1 ? 8 : 4);
        return Load{rd, zero, sign_extend<19>(field(word, 5, 19)) << 2, bytes,
                    opc == 2, x64, {.pc_relative = true}};
    }
    if ((word & 0x7fe00000U) == 0x1b000000U) {
        return MultiplyAdd{rd, rn, rm, reg(field(word, 10, 5)), width, field(word, 15) != 0};
    }
    if ((word & 0xffe00000U) == 0x9b200000U || (word & 0xffe00000U) == 0x9ba00000U) {
        const auto inputs = field(word, 23) ? w32 : ResultWidth::sign32;
        return MultiplyAdd{rd, rn, rm, reg(field(word, 10, 5)), x64, field(word, 15) != 0, inputs};
    }
    if ((word & 0xffe0fc00U) == 0x9b407c00U || (word & 0xffe0fc00U) == 0x9bc07c00U) {
        return ProductQuotient{field(word, 23) ? MulDiv::multiply_high_unsigned : MulDiv::multiply_high_signed,
                               rd, rn, rm};
    }
    if ((word & 0x7fe00000U) == 0x1ac00000U) {
        const auto opcode = field(word, 10, 6);
        if (opcode == 2 || opcode == 3) return ProductQuotient{
            opcode == 2 ? MulDiv::divide_unsigned : MulDiv::divide_signed, rd, rn, rm, width, true};
        constexpr std::array shifts{Alu::shl, Alu::shr, Alu::sar, Alu::rotate_right};
        if (opcode >= 8 && opcode <= 11) return Integer{shifts[opcode - 8], rd, rn, rm, width};
        return {};
    }
    if ((word & 0x3fe00800U) == 0x1a800000U) {
        const auto otherwise = static_cast<SelectElse>((field(word, 30) << 1) | field(word, 10));
        return Select{rd, rn, rm, static_cast<FlagCondition>(field(word, 12, 4)), otherwise, width};
    }
    if ((word & 0x3fe00410U) == 0x3a400000U) {
        const Operand right = field(word, 11) ? Operand{std::uint64_t{field(word, 16, 5)}} : Operand{rm};
        return FlagCompare{right, rn, static_cast<FlagCondition>(field(word, 12, 4)),
                           field(word, 30) ? FlagWrite::subtract : FlagWrite::add, width,
                           static_cast<std::uint8_t>(field(word, 0, 4))};
    }
    if ((word & 0xffffffe0U) == 0xd53bd040U) return ThreadPointer{rd, false}; // MRS TPIDR_EL0
    if ((word & 0xffffffe0U) == 0xd51bd040U) return ThreadPointer{rd, true};  // MSR TPIDR_EL0
    if ((word & 0xffffffe0U) == 0xd53b4400U) return FpRegister{rd, FpRegisterAccess::read_control};
    if ((word & 0xffffffe0U) == 0xd53b4420U) return FpRegister{rd, FpRegisterAccess::read_status};
    if ((word & 0xffffffe0U) == 0xd51b4420U) return FpRegister{rd, FpRegisterAccess::write_status};
    // Report DC ZVA prohibited. This profile uses ordinary stores instead.
    if ((word & 0xffffffe0U) == 0xd53b00e0U) return Integer{Alu::add, rd, zero, std::uint64_t{16}, x64};
    switch (word & 0x7ffffc00U) {
    case 0x5ac00000U: return BitTransform{rd, rn, width, BitTransformKind::reverse};
    case 0x5ac00400U: return BitTransform{rd, rn, width, BitTransformKind::reverse_bytes16};
    case 0x5ac00800U: return BitTransform{rd, rn, width, BitTransformKind::reverse_bytes32};
    case 0x5ac00c00U:
        if (!full) return {};
        return BitTransform{rd, rn, width, BitTransformKind::reverse_bytes64};
    case 0x5ac01000U: return BitTransform{rd, rn, width, BitTransformKind::count_leading_zero};
    default: break;
    }
    const auto vector_move = [&](bool to_vector, std::uint8_t bytes, std::uint8_t offset) {
        return VectorMove{to_vector ? rn : rd, static_cast<std::uint8_t>(field(word, to_vector ? 0 : 5, 5)),
                          offset, bytes, to_vector};
    };
    switch (word & 0xfffffc00U) {
    case 0x1e260000U: return vector_move(false, 4, 0);
    case 0x1e270000U: return vector_move(true, 4, 0);
    case 0x9e660000U: return vector_move(false, 8, 0);
    case 0x9e670000U: return vector_move(true, 8, 0);
    case 0x9eae0000U: return vector_move(false, 8, 8);
    case 0x9eaf0000U: return vector_move(true, 8, 8);
    default: break;
    }
    const auto vd = static_cast<std::uint8_t>(field(word, 0, 5));
    const auto vn = static_cast<std::uint8_t>(field(word, 5, 5));
    const auto vm = static_cast<std::uint8_t>(field(word, 16, 5));
    if ((word & 0xbfe0fc00U) == 0x0ea01c00U) {
        return VectorOr{vd, vn, vm, static_cast<std::uint8_t>(field(word, 30) ? 16 : 8)};
    }
    if ((word & 0xffbffc00U) == 0x1e204000U) {
        return ScalarMove{vd, vn, static_cast<std::uint8_t>(field(word, 22) ? 8 : 4)};
    }
    if ((word & 0xffa01fe0U) == 0x1e201000U) {
        const bool wide = field(word, 22) != 0;
        const auto immediate = field(word, 13, 8);
        const unsigned fraction_bits = wide ? 52 : 23;
        const auto bias = wide ? 1023U : 127U;
        const auto exponent = bias - 3 + ((immediate & 64) == 0 ? 4 : 0) + ((immediate >> 4) & 3);
        const auto literal = (std::uint64_t{immediate >> 7} << (wide ? 63 : 31)) |
                             (std::uint64_t{exponent} << fraction_bits) |
                             (std::uint64_t{immediate & 15} << (fraction_bits - 4));
        return VectorConstant{vd, static_cast<std::uint8_t>(wide ? 8 : 4), literal};
    }
    if ((word & 0xbff89c00U) == 0x0f000400U) { // MOVI Vd.2S/4S, #imm8, LSL #shift
        const auto immediate = (field(word, 16, 3) << 5) | field(word, 5, 5);
        const auto lane = std::uint64_t{immediate} << (8 * field(word, 13, 2));
        return VectorConstant{vd, static_cast<std::uint8_t>(field(word, 30) ? 16 : 8), lane | (lane << 32)};
    }
    if ((word & 0xbff8fc00U) == 0x2f00e400U) {
        const auto immediate = (field(word, 16, 3) << 5) | field(word, 5, 5);
        std::uint64_t literal{};
        for (unsigned i = 0; i < 8; ++i) {
            if ((immediate & (1U << i)) != 0) literal |= std::uint64_t{0xff} << (8 * i);
        }
        return VectorConstant{vd, static_cast<std::uint8_t>(field(word, 30) ? 16 : 8), literal};
    }
    if ((word & 0xffc0fc00U) == 0x5f405400U) {
        return LaneShiftLeft{vd, vn, static_cast<std::uint8_t>(field(word, 16, 6))};
    }
    const auto fp_bytes = static_cast<std::uint8_t>(field(word, 22) ? 8 : 4);
    if ((word & 0xff800000U) == 0x1f000000U) {
        return FpFused{vd, vn, vm, static_cast<std::uint8_t>(field(word, 10, 5)), fp_bytes,
                       field(word, 21) != field(word, 15), field(word, 21) != 0};
    }
    switch (word & 0xffbffc00U) {
    case 0x1e20c000U: return FpUnary{vd, vn, fp_bytes, FpUnaryKind::absolute};
    case 0x1e214000U: return FpUnary{vd, vn, fp_bytes, FpUnaryKind::negate};
    case 0x1e21c000U: return FpUnary{vd, vn, fp_bytes, FpUnaryKind::square_root};
    case 0x1e24c000U: return FpUnary{vd, vn, fp_bytes, FpUnaryKind::ceil};
    case 0x1e254000U: return FpUnary{vd, vn, fp_bytes, FpUnaryKind::floor};
    case 0x1e25c000U: return FpUnary{vd, vn, fp_bytes, FpUnaryKind::truncate};
    default: break;
    }
    switch (word & 0xffa0fc00U) {
    case 0x1e200800U: return FpBinary{vd, vn, vm, fp_bytes, FpBinaryKind::multiply};
    case 0x1e201800U: return FpBinary{vd, vn, vm, fp_bytes, FpBinaryKind::divide};
    case 0x1e202800U: return FpBinary{vd, vn, vm, fp_bytes, FpBinaryKind::add};
    case 0x1e203800U: return FpBinary{vd, vn, vm, fp_bytes, FpBinaryKind::subtract};
    default: break;
    }
    if ((word & 0x7fbefc00U) == 0x1e380000U) {
        return FpToInteger{rd.index, vn, fp_bytes, width, field(word, 16) == 0};
    }
    if ((word & 0xdfbffc00U) == 0x5ea1b800U) {
        return FpToInteger{vd, vn, fp_bytes, fp_bytes == 8 ? x64 : w32, field(word, 29) == 0, true};
    }
    if ((word & 0x7fbefc00U) == 0x1e220000U) {
        return FpFromInteger{vd, fp_bytes, rn, width, field(word, 16) == 0};
    }
    if ((word & 0x7fbe0000U) == 0x1e020000U) {
        const auto scale = static_cast<std::uint8_t>(64 - field(word, 10, 6));
        if (scale > bits) return {};
        return FpFromInteger{vd, fp_bytes, rn, width, field(word, 16) == 0, scale};
    }
    if ((word & 0xdfbffc00U) == 0x5e21d800U) {
        return FpFromInteger{vd, fp_bytes, vn, fp_bytes == 8 ? x64 : w32, field(word, 29) == 0};
    }
    if ((word & 0xbffffc00U) == 0x0e010c00U) {
        return VectorDuplicateByte{rn, vd, static_cast<std::uint8_t>(field(word, 30) ? 16 : 8)};
    }
    if ((word & 0xffeffc00U) == 0x4e083c00U) {
        return vector_move(false, 8, static_cast<std::uint8_t>(field(word, 20) ? 8 : 0));
    }
    if ((word & 0xffa0fc07U) == 0x1e202000U) {
        const bool zero = field(word, 3) != 0;
        if (zero && vm != 0) return {};
        return FpCompare{vn, vm, static_cast<std::uint8_t>(field(word, 22) ? 8 : 4),
                         zero, field(word, 4) != 0};
    }
    if ((word & 0xffa00c00U) == 0x1e200400U) {
        return FpCompare{vn, vm, fp_bytes, false, field(word, 4) != 0,
                         static_cast<FlagCondition>(field(word, 12, 4)), static_cast<std::uint8_t>(field(word, 0, 4))};
    }
    if (word == 0xd4000001U) return Effect::environment_call;
    if ((word & 0xffe0001fU) == 0xd4200000U) return Effect::breakpoint;
    if (word == 0xd503201fU) return Effect::fence;
    // BTI is a hint on ordinary executable pages. No guarded pages are mapped.
    if ((word & 0xffffff3fU) == 0xd503241fU) return Effect::fence;
    // The HINT forms of PACIASP and AUTIASP are NOPs without FEAT_PAuth.
    if (word == 0xd503233fU || word == 0xd50323bfU) return Effect::fence;
    if (word == 0xd5033bbfU) return Effect::fence; // DMB ISH, single guest thread.
    if ((word & 0xfffff0ffU) == 0xd503305fU) return Effect::clear_exclusive;
    return {};
}

}
