#include "execution.hpp"
#include "floating.hpp"

#include "xenarch/bits.hpp"

#include <algorithm>
#include <bit>
#include <iomanip>
#include <limits>
#include <ostream>
#include <sstream>
#include <type_traits>

namespace xenarch {

std::string_view name(Cause cause) {
    switch (cause) {
    case Cause::instruction_misaligned: return "instruction-address-misaligned";
    case Cause::instruction_access: return "instruction-access-fault";
    case Cause::illegal_instruction: return "illegal-instruction";
    case Cause::breakpoint: return "breakpoint";
    case Cause::load_misaligned: return "load-address-misaligned";
    case Cause::load_access: return "load-access-fault";
    case Cause::store_misaligned: return "store-address-misaligned";
    case Cause::store_access: return "store-access-fault";
    case Cause::unsupported_syscall: return "unsupported-syscall";
    }
    return "unknown-fault";
}

namespace detail {
namespace {

using namespace ir;


std::uint64_t operand(const Cpu& cpu, const Operand& value) {
    if (const auto* reg = std::get_if<Reg>(&value)) return cpu.reg(reg->index);
    return std::get<std::uint64_t>(value);
}

std::int64_t signed_bits(std::uint64_t value) {
    return std::bit_cast<std::int64_t>(value);
}

std::uint64_t writeback(std::uint64_t value, ResultWidth width) {
    switch (width) {
    case ResultWidth::bits64: return value;
    case ResultWidth::sign32: return sign_extend<32>(value);
    case ResultWidth::zero32: return value & 0xffffffffU;
    }
    return value;
}

std::uint64_t modify(std::uint64_t value, const Modifier& modifier, ResultWidth width) {
    const unsigned bits = is_32_bit(width) ? 32U : 64U;
    if (modifier.extend_bits != 0) {
        const auto mask = low_mask(modifier.extend_bits);
        value &= mask;
        if (modifier.sign) {
            const auto sign = std::uint64_t{1} << (modifier.extend_bits - 1);
            value = (value ^ sign) - sign;
        }
    }
    switch (modifier.shift) {
    case ShiftKind::left: value <<= modifier.amount; break;
    case ShiftKind::right: value = (value & low_mask(bits)) >> modifier.amount; break;
    case ShiftKind::arithmetic:
        if (bits == 32) value = sign_extend<32>(value);
        value = static_cast<std::uint64_t>(signed_bits(value) >> modifier.amount);
        break;
    case ShiftKind::rotate:
        value = bits == 32 ? std::rotr(static_cast<std::uint32_t>(value), modifier.amount)
                           : std::rotr(value, modifier.amount);
        break;
    }
    return modifier.invert ? ~value : value;
}

std::uint8_t flags(FlagWrite type, std::uint64_t left, std::uint64_t right,
                   std::uint64_t value, ResultWidth width) {
    const unsigned bits = is_32_bit(width) ? 32U : 64U;
    const auto mask = low_mask(bits);
    const auto sign = std::uint64_t{1} << (bits - 1);
    left &= mask;
    right &= mask;
    value &= mask;
    const bool carry = type == FlagWrite::add ? value < left :
                       type == FlagWrite::subtract && left >= right;
    const bool overflow = type == FlagWrite::add
        ? ((~(left ^ right) & (left ^ value)) & sign) != 0
        : type == FlagWrite::subtract && (((left ^ right) & (left ^ value)) & sign) != 0;
    return static_cast<std::uint8_t>(((value & sign) != 0) * 8 + (value == 0) * 4 +
                                     carry * 2 + overflow);
}

std::uint64_t field_value(const Cpu& cpu, const BitField& op) {
    const unsigned bits = is_32_bit(op.width) ? 32U : 64U;
    const unsigned rotate = op.rotate;
    const unsigned last = op.last_bit;
    const unsigned start = last >= rotate ? 0U : bits - rotate;
    const unsigned length = last >= rotate ? last - rotate + 1 : last + 1;
    const auto source = cpu.reg(op.source.index);
    const auto selected = last >= rotate ? source >> rotate : source;
    const auto field_mask = low_mask(length) << start;
    auto value = (selected << start) & field_mask;
    if (op.write == FieldWrite::merge) value |= cpu.reg(op.destination.index) & ~field_mask;
    if (op.write == FieldWrite::sign) {
        const auto sign = std::uint64_t{1} << (start + length - 1);
        if ((value & sign) != 0) value |= ~(sign - 1);
    }
    return writeback(value, op.width);
}

std::uint64_t integer(Alu op, std::uint64_t lhs, std::uint64_t rhs, bool word) {
    if (word) lhs = sign_extend<32>(lhs);
    const auto shift = rhs & (word ? 31U : 63U);
    switch (op) {
    case Alu::add: return lhs + rhs;
    case Alu::sub: return lhs - rhs;
    case Alu::bit_and: return lhs & rhs;
    case Alu::bit_or: return lhs | rhs;
    case Alu::bit_xor: return lhs ^ rhs;
    case Alu::shl: return lhs << shift;
    case Alu::shr: return (word ? lhs & 0xffffffffU : lhs) >> shift;
    case Alu::sar: return static_cast<std::uint64_t>(signed_bits(lhs) >> shift);
    case Alu::rotate_right:
        return word ? std::rotr(static_cast<std::uint32_t>(lhs), static_cast<int>(shift))
                    : std::rotr(lhs, static_cast<int>(shift));
    case Alu::less: return signed_bits(lhs) < signed_bits(word ? sign_extend<32>(rhs) : rhs);
    case Alu::less_unsigned: return word ? (lhs & 0xffffffffU) < (rhs & 0xffffffffU) : lhs < rhs;
    }
    return 0;
}

std::uint64_t signed_division(std::uint64_t lhs, std::uint64_t rhs, bool remainder) {
    if (rhs == 0) return remainder ? lhs : std::numeric_limits<std::uint64_t>::max();
    const auto dividend = signed_bits(lhs);
    const auto divisor = signed_bits(rhs);
    if (dividend == std::numeric_limits<std::int64_t>::min() && divisor == -1) {
        return remainder ? 0 : lhs;
    }
    return static_cast<std::uint64_t>(remainder ? dividend % divisor : dividend / divisor);
}

std::uint64_t multiply_divide(MulDiv op, std::uint64_t lhs, std::uint64_t rhs, bool word) {
    if (word) {
        lhs &= 0xffffffffU;
        rhs &= 0xffffffffU;
    }
    switch (op) {
    case MulDiv::multiply: return lhs * rhs;
    case MulDiv::multiply_high_signed:
        // Two's-complement signed high halves subtract the other operand for each sign bit.
        return high_product(lhs, rhs) - ((lhs >> 63) ? rhs : 0) - ((rhs >> 63) ? lhs : 0);
    case MulDiv::multiply_high_mixed:
        return high_product(lhs, rhs) - ((lhs >> 63) ? rhs : 0);
    case MulDiv::multiply_high_unsigned: return high_product(lhs, rhs);
    case MulDiv::divide_signed:
    case MulDiv::remainder_signed:
        if (word) {
            lhs = sign_extend<32>(lhs);
            rhs = sign_extend<32>(rhs);
        }
        return signed_division(lhs, rhs, op == MulDiv::remainder_signed);
    case MulDiv::divide_unsigned:
        return rhs == 0 ? std::numeric_limits<std::uint64_t>::max() : lhs / rhs;
    case MulDiv::remainder_unsigned:
        return rhs == 0 ? lhs : lhs % rhs;
    }
    return 0;
}

bool taken(Condition condition, std::uint64_t lhs, std::uint64_t rhs) {
    switch (condition) {
    case Condition::equal: return lhs == rhs;
    case Condition::unequal: return lhs != rhs;
    case Condition::less: return signed_bits(lhs) < signed_bits(rhs);
    case Condition::greater_equal: return signed_bits(lhs) >= signed_bits(rhs);
    case Condition::less_unsigned: return lhs < rhs;
    case Condition::greater_equal_unsigned: return lhs >= rhs;
    }
    return false;
}

std::uint64_t extend_load(std::uint64_t value, unsigned bytes) {
    switch (bytes) {
    case 1: return sign_extend<8>(value);
    case 2: return sign_extend<16>(value);
    case 4: return sign_extend<32>(value);
    default: return value;
    }
}

std::uint64_t bit_transform(const BitTransform& op, std::uint64_t value) {
    const bool narrow = is_32_bit(op.width);
    if (op.kind == BitTransformKind::count_leading_zero) {
        return static_cast<std::uint64_t>(narrow ? std::countl_zero(static_cast<std::uint32_t>(value)) :
                                                  std::countl_zero(value));
    }
    if (op.kind != BitTransformKind::reverse) {
        constexpr std::uint64_t bytes = 0x00ff00ff00ff00ffULL;
        value = ((value & bytes) << 8) | ((value >> 8) & bytes);
        if (op.kind == BitTransformKind::reverse_bytes16) return value;
        constexpr std::uint64_t words = 0x0000ffff0000ffffULL;
        value = ((value & words) << 16) | ((value >> 16) & words);
        return op.kind == BitTransformKind::reverse_bytes32 ? value : std::rotl(value, 32);
    }
    std::uint64_t reversed{};
    for (unsigned i = 0; i < (narrow ? 32U : 64U); ++i) {
        reversed = (reversed << 1) | (value & 1);
        value >>= 1;
    }
    return reversed;
}

void compare_float(Cpu& cpu, const FpCompare& op) {
    if (op.condition && !matches_flags(*op.condition, cpu.nzcv)) {
        cpu.nzcv = op.otherwise;
        return;
    }
    const auto left = little_endian(std::span(cpu.vectors[op.left]).first(op.bytes));
    const auto right = op.zero ? 0 : little_endian(std::span(cpu.vectors[op.right]).first(op.bytes));
    const auto sign = std::uint64_t{1} << (op.bytes * 8 - 1);
    const auto infinity = op.bytes == 4 ? std::uint64_t{0x7f800000} : std::uint64_t{0x7ff0000000000000};
    const auto quiet_bit = std::uint64_t{1} << (op.bytes == 4 ? 22 : 51);
    const auto lm = left & (sign - 1), rm = right & (sign - 1);
    const bool left_nan = lm > infinity, right_nan = rm > infinity;
    if (left_nan || right_nan) {
        if (op.signal_all_nans || (left_nan && (lm & quiet_bit) == 0) ||
            (right_nan && (rm & quiet_bit) == 0)) cpu.fpsr |= 1; // Invalid operation, cumulative.
        cpu.nzcv = 3;
    } else if (left == right || (lm == 0 && rm == 0)) {
        cpu.nzcv = 6;
    } else {
        const bool negative = (left & sign) != 0;
        const bool less = ((left ^ right) & sign) != 0 ? negative : (negative ? lm > rm : lm < rm);
        cpu.nzcv = less ? 8 : 2;
    }
}

std::optional<Fault> target_fault(std::uint64_t target, unsigned alignment) {
    if (target % alignment != 0) return Fault{Cause::instruction_misaligned, target};
    return {};
}

} // namespace

ResolvedAddress resolve_address(const Cpu& cpu, Reg base, std::uint64_t offset, const AddressForm& form) {
    const auto start = form.pc_relative ? cpu.pc : cpu.reg(base.index);
    const auto index = form.index ? modify(cpu.reg(form.index->index), form.index_modifier, ResultWidth::bits64) : 0;
    const auto updated = start + offset + index;
    return {form.update == AddressUpdate::after ? start : updated, updated};
}

namespace {

std::optional<Fault> data_alignment(const Cpu& cpu, Reg base, const AddressForm& form,
                                    std::uint64_t address, unsigned width, bool load) {
    const auto cause = load ? Cause::load_misaligned : Cause::store_misaligned;
    if (form.base_alignment != 1 && cpu.reg(base.index) % form.base_alignment != 0) {
        return Fault{cause, cpu.reg(base.index)};
    }
    if (address % width != 0) return Fault{cause, address};
    return {};
}

void put_bytes(std::span<std::uint8_t> bytes, std::uint64_t value) {
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::uint8_t>(value >> (8 * i));
}

std::optional<Fault> apply(Machine& machine, const Instruction& instruction, unsigned alignment,
                           const RunOptions& options, std::size_t& output_used, RunResult& result) {
    auto& cpu = machine.cpu;
    auto next = cpu.pc + instruction.length;
    const auto memory_alignment = [&](unsigned width) {
        return machine.profile == GuestProfile::aarch64 && machine.process ? 1U : width;
    };
    const auto fault = std::visit([&](const auto& op) -> std::optional<Fault> {
        using T = std::decay_t<decltype(op)>;
        if constexpr (std::is_same_v<T, Integer>) {
            const auto left = operand(cpu, op.left);
            auto right = operand(cpu, op.right);
            if (!op.modifier.plain()) right = modify(right, op.modifier, op.width);
            const auto value = integer(op.op, left, right, is_32_bit(op.width));
            if (op.flags != FlagWrite::preserve) cpu.nzcv = flags(op.flags, left, right, value, op.width);
            cpu.set_reg(op.destination.index, writeback(value, op.width));
        } else if constexpr (std::is_same_v<T, CarryArithmetic>) {
            const unsigned bits = is_32_bit(op.width) ? 32 : 64;
            const auto mask = low_mask(bits);
            const auto sign = std::uint64_t{1} << (bits - 1);
            const auto left = cpu.reg(op.left.index) & mask;
            const auto input = cpu.reg(op.right.index);
            const auto right = (op.subtract ? ~input : input) & mask;
            const auto sum = (left + right) & mask;
            const auto value = (sum + ((cpu.nzcv >> 1) & 1U)) & mask;
            if (op.set_flags) {
                const bool carry = sum < left || value < sum;
                const bool overflow = (~(left ^ right) & (left ^ value) & sign) != 0;
                cpu.nzcv = static_cast<std::uint8_t>(((value & sign) != 0) * 8 + (value == 0) * 4 + carry * 2 + overflow);
            }
            cpu.set_reg(op.destination.index, writeback(value, op.width));
        } else if constexpr (std::is_same_v<T, ProductQuotient>) {
            const auto right = cpu.reg(op.right.index);
            const auto divisor = is_32_bit(op.width) ? right & 0xffffffffU : right;
            const auto value = op.zero_divisor_returns_zero && divisor == 0 ? 0 :
                multiply_divide(op.op, cpu.reg(op.left.index), right, is_32_bit(op.width));
            cpu.set_reg(op.destination.index, writeback(value, op.width));
        } else if constexpr (std::is_same_v<T, MultiplyAdd>) {
            const auto product = writeback(cpu.reg(op.left.index), op.inputs) *
                                 writeback(cpu.reg(op.right.index), op.inputs);
            const auto acc = cpu.reg(op.accumulator.index);
            cpu.set_reg(op.destination.index, writeback(op.subtract ? acc - product : acc + product, op.width));
        } else if constexpr (std::is_same_v<T, Insert>) {
            cpu.set_reg(op.destination.index, writeback((cpu.reg(op.destination.index) & ~op.mask) | op.value, op.width));
        } else if constexpr (std::is_same_v<T, BitField>) {
            cpu.set_reg(op.destination.index, field_value(cpu, op));
        } else if constexpr (std::is_same_v<T, PcRelative>) {
            cpu.set_reg(op.destination.index, (cpu.pc & op.base_mask) + op.offset);
        } else if constexpr (std::is_same_v<T, Load>) {
            const auto [address, updated] = resolve_address(cpu, op.base, op.offset, op.address);
            if (auto invalid = data_alignment(cpu, op.base, op.address, address, memory_alignment(op.bytes), true)) return invalid;
            std::array<std::uint8_t, 8> buffer{};
            const auto bytes = std::span(buffer).first(op.bytes);
            if (!machine.memory.read(address, bytes)) return Fault{Cause::load_access, address};
            const auto value = little_endian(bytes);
            cpu.set_reg(op.destination.index, writeback(op.sign ? extend_load(value, op.bytes) : value, op.width));
            if (op.address.update != AddressUpdate::none) cpu.set_reg(op.base.index, updated);
        } else if constexpr (std::is_same_v<T, Store>) {
            const auto [address, updated] = resolve_address(cpu, op.base, op.offset, op.address);
            if (auto invalid = data_alignment(cpu, op.base, op.address, address, memory_alignment(op.bytes), false)) return invalid;
            std::array<std::uint8_t, 8> buffer{};
            const auto bytes = std::span(buffer).first(op.bytes);
            put_bytes(bytes, cpu.reg(op.source.index));
            if (!machine.memory.write(address, bytes)) return Fault{Cause::store_access, address};
            if (op.address.update != AddressUpdate::none) cpu.set_reg(op.base.index, updated);
        } else if constexpr (std::is_same_v<T, Pair>) {
            const auto [address, updated] = resolve_address(cpu, op.base, op.offset, op.address);
            if (auto invalid = data_alignment(cpu, op.base, op.address, address, memory_alignment(op.bytes), op.load)) return invalid;
            const auto second_address = address + op.bytes;
            std::array<std::uint8_t, 8> first_buffer{}, second_buffer{};
            const auto first = std::span(first_buffer).first(op.bytes);
            const auto second = std::span(second_buffer).first(op.bytes);
            if (op.load) {
                if (!machine.memory.read(address, first)) return Fault{Cause::load_access, address};
                if (!machine.memory.read(second_address, second)) return Fault{Cause::load_access, second_address};
                cpu.set_reg(op.first.index, little_endian(first));
                cpu.set_reg(op.second.index, little_endian(second));
            } else {
                // Baseline A64 STP performs two ordered writes. A fault on the
                // second transfer leaves the first visible without writeback.
                put_bytes(first, cpu.reg(op.first.index));
                put_bytes(second, cpu.reg(op.second.index));
                if (!machine.memory.write(address, first)) return Fault{Cause::store_access, address};
                if (!machine.memory.write(second_address, second)) return Fault{Cause::store_access, second_address};
            }
            if (op.address.update != AddressUpdate::none) cpu.set_reg(op.base.index, updated);
        } else if constexpr (std::is_same_v<T, Branch>) {
            if (taken(op.condition, cpu.reg(op.left.index), cpu.reg(op.right.index))) {
                next = cpu.pc + op.offset;
                return target_fault(next, alignment);
            }
        } else if constexpr (std::is_same_v<T, FlagBranch>) {
            if (matches_flags(op.condition, cpu.nzcv)) next = cpu.pc + op.offset;
        } else if constexpr (std::is_same_v<T, TestBranch>) {
            if (((cpu.reg(op.source.index) & op.mask) != 0) == op.nonzero) next = cpu.pc + op.offset;
        } else if constexpr (std::is_same_v<T, Select>) {
            const bool yes = matches_flags(op.condition, cpu.nzcv);
            auto value = cpu.reg(yes ? op.yes.index : op.no.index);
            if (!yes) {
                switch (op.otherwise) {
                case SelectElse::unchanged: break;
                case SelectElse::increment: ++value; break;
                case SelectElse::invert: value = ~value; break;
                case SelectElse::negate: value = 0 - value; break;
                }
            }
            cpu.set_reg(op.destination.index, writeback(value, op.width));
        } else if constexpr (std::is_same_v<T, Jump>) {
            const auto base = op.base ? cpu.reg(op.base->index) : cpu.pc;
            const auto target = (base + op.offset) & op.target_mask;
            if (op.fault_on_target) {
                if (const auto invalid = target_fault(target, alignment)) return invalid;
            }
            cpu.set_reg(op.link.index, next);
            next = target;
        } else if constexpr (std::is_same_v<T, ThreadPointer>) {
            if (op.write) cpu.thread_pointer = cpu.reg(op.reg.index);
            else cpu.set_reg(op.reg.index, cpu.thread_pointer);
        } else if constexpr (std::is_same_v<T, BitTransform>) {
            cpu.set_reg(op.destination.index, writeback(bit_transform(op, cpu.reg(op.source.index)), op.width));
        } else if constexpr (std::is_same_v<T, ExtractPair>) {
            const auto bits = is_32_bit(op.width) ? 32U : 64U;
            const auto low = cpu.reg(op.low.index) & low_mask(bits);
            const auto high = cpu.reg(op.high.index);
            const auto value = op.offset == 0 ? low : (low >> op.offset) | (high << (bits - op.offset));
            cpu.set_reg(op.destination.index, writeback(value, op.width));
        } else if constexpr (std::is_same_v<T, FlagCompare>) {
            if (matches_flags(op.condition, cpu.nzcv)) {
                const auto lhs = cpu.reg(op.left.index);
                const auto rhs = operand(cpu, op.right);
                const auto value = op.flags == FlagWrite::subtract ? lhs - rhs : lhs + rhs;
                cpu.nzcv = flags(op.flags, lhs, rhs, value, op.width);
            } else {
                cpu.nzcv = op.otherwise;
            }
        } else if constexpr (std::is_same_v<T, VectorTransfer>) {
            const auto [address, updated] = resolve_address(cpu, op.base, op.offset, op.address);
            if (auto invalid = data_alignment(cpu, op.base, op.address, address, memory_alignment(op.bytes), op.load)) return invalid;
            const auto second = address + op.bytes;
            if (op.load) {
                std::array<std::uint8_t, 16> value{}, next_value{};
                if (!machine.memory.read(address, std::span(value).first(op.bytes))) return Fault{Cause::load_access, address};
                if (op.second && !machine.memory.read(second, std::span(next_value).first(op.bytes))) {
                    return Fault{Cause::load_access, second};
                }
                cpu.vectors[op.vector] = value;
                if (op.second) cpu.vectors[*op.second] = next_value;
            } else {
                if (!machine.memory.write(address, std::span(cpu.vectors[op.vector]).first(op.bytes))) {
                    return Fault{Cause::store_access, address};
                }
                if (op.second && !machine.memory.write(second, std::span(cpu.vectors[*op.second]).first(op.bytes))) {
                    return Fault{Cause::store_access, second};
                }
            }
            if (op.address.update != AddressUpdate::none) cpu.set_reg(op.base.index, updated);
        } else if constexpr (std::is_same_v<T, VectorMove>) {
            auto& vector = cpu.vectors[op.vector];
            const auto lane = std::span(vector).subspan(op.offset, op.bytes);
            if (op.to_vector) {
                if (op.offset == 0) vector.fill(0);
                put_bytes(lane, cpu.reg(op.general.index));
            } else {
                cpu.set_reg(op.general.index, little_endian(lane));
            }
        } else if constexpr (std::is_same_v<T, VectorOr>) {
            std::array<std::uint8_t, 16> value{};
            for (unsigned i = 0; i < op.bytes; ++i) {
                value[i] = cpu.vectors[op.left][i] | cpu.vectors[op.right][i];
            }
            cpu.vectors[op.destination] = value;
        } else if constexpr (std::is_same_v<T, VectorDuplicateByte>) {
            std::array<std::uint8_t, 16> value{};
            std::fill_n(value.begin(), op.bytes, static_cast<std::uint8_t>(cpu.reg(op.source.index)));
            cpu.vectors[op.vector] = value;
        } else if constexpr (std::is_same_v<T, VectorConstant>) {
            std::array<std::uint8_t, 16> value{};
            put_bytes(std::span(value).first(std::min<unsigned>(op.bytes, 8)), op.bits);
            if (op.bytes == 16) put_bytes(std::span(value).last(8), op.bits);
            cpu.vectors[op.destination] = value;
        } else if constexpr (std::is_same_v<T, LaneShiftLeft>) {
            std::array<std::uint8_t, 16> value{};
            const auto bits = little_endian(std::span(cpu.vectors[op.source]).first(8));
            put_bytes(std::span(value).first(8), bits << op.amount);
            cpu.vectors[op.destination] = value;
        } else if constexpr (std::is_same_v<T, ScalarMove>) {
            std::array<std::uint8_t, 16> value{};
            std::ranges::copy(std::span(cpu.vectors[op.source]).first(op.bytes), value.begin());
            cpu.vectors[op.destination] = value;
        } else if constexpr (std::is_same_v<T, FpRegister>) {
            switch (op.access) {
            case FpRegisterAccess::read_control:
                // The supported process profile fixes FPCR to its startup value.
                cpu.set_reg(op.general.index, 0);
                break;
            case FpRegisterAccess::read_status: cpu.set_reg(op.general.index, cpu.fpsr); break;
            case FpRegisterAccess::write_status:
                cpu.fpsr = static_cast<std::uint32_t>(cpu.reg(op.general.index)) & 0xf800009fU;
                break;
            }
        } else if constexpr (std::is_same_v<T, FpCompare>) {
            compare_float(cpu, op);
        } else if constexpr (std::is_same_v<T, FpBinary>) {
            const auto left = little_endian(std::span(cpu.vectors[op.left]).first(op.bytes));
            const auto right = little_endian(std::span(cpu.vectors[op.right]).first(op.bytes));
            std::array<std::uint8_t, 16> value{};
            put_bytes(std::span(value).first(op.bytes), binary_float(left, right, op, cpu.fpsr));
            cpu.vectors[op.destination] = value;
        } else if constexpr (std::is_same_v<T, FpFromInteger>) {
            std::array<std::uint8_t, 16> value{};
            const auto* general = std::get_if<Reg>(&op.source);
            const auto input = general ? cpu.reg(general->index) :
                little_endian(std::span(cpu.vectors[std::get<std::uint8_t>(op.source)]).first(op.bytes));
            const auto bits = integer_to_float(input, op, cpu.fpsr);
            put_bytes(std::span(value).first(op.bytes), bits);
            cpu.vectors[op.destination] = value;
        } else if constexpr (std::is_same_v<T, FpUnary>) {
            const auto source = little_endian(std::span(cpu.vectors[op.source]).first(op.bytes));
            std::array<std::uint8_t, 16> value{};
            put_bytes(std::span(value).first(op.bytes), unary_float(source, op, cpu.fpsr));
            cpu.vectors[op.destination] = value;
        } else if constexpr (std::is_same_v<T, FpToInteger>) {
            const auto source = little_endian(std::span(cpu.vectors[op.source]).first(op.bytes));
            const auto converted = float_to_integer(source, op, cpu.fpsr);
            if (op.vector) {
                std::array<std::uint8_t, 16> value{};
                put_bytes(std::span(value).first(op.bytes), converted);
                cpu.vectors[op.destination] = value;
            } else {
                cpu.set_reg(op.destination, writeback(converted, op.width));
            }
        } else if constexpr (std::is_same_v<T, FpFused>) {
            const auto lane = [&](std::uint8_t index) {
                return little_endian(std::span(cpu.vectors[index]).first(op.bytes));
            };
            const auto bits = fused_float(lane(op.left), lane(op.right), lane(op.addend), op, cpu.fpsr);
            std::array<std::uint8_t, 16> value{};
            put_bytes(std::span(value).first(op.bytes), bits);
            cpu.vectors[op.destination] = value;
        } else if constexpr (std::is_same_v<T, Exclusive>) {
            const auto address = cpu.reg(op.base.index);
            auto& memory = machine.memory;
            const auto cause = op.load ? Cause::load_misaligned : Cause::store_misaligned;
            if (address % op.base_alignment != 0) return Fault{cause, address};
            const auto matched = !op.load && memory.matches_reservation(address, op.bytes);
            if (!op.load && op.check_store_on_match_only && !matched) {
                memory.clear_reservation();
                cpu.set_reg(op.result.index, 1);
                return {};
            }
            if (auto invalid = data_alignment(cpu, op.base, {}, address, op.bytes, op.load)) return invalid;
            std::array<std::uint8_t, 8> buffer{};
            const auto bytes = std::span(buffer).first(op.bytes);
            if (op.load) {
                if (!memory.read(address, bytes)) return Fault{Cause::load_access, address};
                memory.reserve(address, op.bytes);
                const auto value = little_endian(bytes);
                cpu.set_reg(op.result.index, op.sign_word ? sign_extend<32>(value) : value);
            } else {
                if (!memory.allows(address, op.bytes, Access::write)) return Fault{Cause::store_access, address};
                memory.clear_reservation();
                if (matched) {
                    put_bytes(bytes, cpu.reg(op.data.index));
                    memory.write(address, bytes);
                }
                cpu.set_reg(op.result.index, matched ? 0 : 1);
            }
        } else if constexpr (std::is_same_v<T, Effect>) {
            switch (op) {
            case Effect::fence: break;
            case Effect::clear_exclusive: machine.memory.clear_reservation(); break;
            case Effect::environment_call:
                machine.memory.clear_reservation();
                return linux_call(machine, options.output_limit, output_used, result);
            case Effect::breakpoint: return Fault{Cause::breakpoint, cpu.pc};
            }
        }
        return {};
    }, instruction.operation);
    if (!fault) cpu.pc = next;
    return fault;
}

void trace(std::ostream& output, std::uint64_t retired, std::uint64_t pc,
           const FetchResult& instruction, const std::optional<Fault>& fault,
           std::uint64_t next) {
    std::ostringstream line;
    line << retired << " pc=0x" << std::hex << pc;
    if (const auto* decoded = std::get_if<Instruction>(&instruction)) {
        line << " word=0x" << std::setw(decoded->length * 2) << std::setfill('0') << decoded->word;
    } else if (fault && fault->cause == Cause::illegal_instruction) {
        line << " word=0x" << std::setw(8) << std::setfill('0') << fault->value;
    }
    if (fault) line << " fault=" << name(fault->cause) << " value=0x" << fault->value;
    else line << " next=0x" << next;
    output << line.str() << '\n';
}

}

FetchResult fetch_instruction(const Machine& machine, const GuestFrontend& guest, std::uint64_t pc) {
    if (auto fault = target_fault(pc, guest.instruction_alignment)) return *fault;
    std::array<std::uint8_t, word_bytes> buffer{};
    if (guest.decode_parcel) {
        const auto first = std::span(buffer).first<2>();
        if (!machine.memory.fetch(pc, first)) return Fault{Cause::instruction_access, pc};
        const auto parcel = static_cast<std::uint16_t>(little_endian(first));
        if ((parcel & 3U) != 3U) {
            if (const auto operation = guest.decode_parcel(parcel)) {
                return Instruction{parcel, *operation, 2};
            }
            return Fault{Cause::illegal_instruction, parcel};
        }
        const auto second = std::span(buffer).last<2>();
        if (!machine.memory.fetch(pc + 2, second)) return Fault{Cause::instruction_access, pc + 2};
    } else if (!machine.memory.fetch(pc, buffer)) {
        return Fault{Cause::instruction_access, pc};
    }
    const auto bits = static_cast<std::uint32_t>(little_endian(buffer));
    if (auto operation = guest.decode_word(bits)) return Instruction{bits, *operation};
    return Fault{Cause::illegal_instruction, bits};
}

bool execute(Machine& machine, const FetchResult& instruction, unsigned alignment,
             const RunOptions& options, std::size_t& output_used, RunResult& result) {
    const auto pc = machine.cpu.pc;
    if (const auto* decoded = std::get_if<Instruction>(&instruction)) {
        result.fault = apply(machine, *decoded, alignment, options, output_used, result);
    } else {
        result.fault = std::get<Fault>(instruction);
    }
    if (options.trace) {
        trace(*options.trace, result.retired, pc, instruction, result.fault, machine.cpu.pc);
    }
    if (result.fault) {
        result.stop = Stop::fault;
        return false;
    }
    ++result.retired;
    return result.stop != Stop::exited;
}

}

RunResult run(Machine& machine, const RunOptions& options) {
    if (options.profile) *options.profile = {};
    if (options.backend != Backend::interpreter) return detail::run_blocks(machine, options);
    RunResult result;
    std::size_t output_used{};
    const auto& guest = frontend(machine.profile);
    while (result.retired < options.instruction_limit) {
        auto instruction = detail::fetch_instruction(machine, guest, machine.cpu.pc);
        if (!detail::execute(machine, instruction, guest.instruction_alignment, options, output_used, result)) break;
    }
    return result;
}

}
