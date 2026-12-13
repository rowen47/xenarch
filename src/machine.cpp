#include "execution.hpp"

#include "xenarch/bits.hpp"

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
    case Alu::less: return signed_bits(lhs) < signed_bits(rhs);
    case Alu::less_unsigned: return lhs < rhs;
    }
    return 0;
}

// Combine four unsigned 32 x 32 products without a nonstandard wide type.
std::uint64_t high_product(std::uint64_t lhs, std::uint64_t rhs) {
    constexpr std::uint64_t mask = 0xffffffffU;
    const auto low = (lhs & mask) * (rhs & mask);
    const auto middle_left = (lhs >> 32) * (rhs & mask) + (low >> 32);
    const auto middle_right = (lhs & mask) * (rhs >> 32) + (middle_left & mask);
    return (lhs >> 32) * (rhs >> 32) + (middle_left >> 32) + (middle_right >> 32);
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

std::optional<Fault> target_fault(std::uint64_t target, unsigned alignment) {
    if (target % alignment != 0) return Fault{Cause::instruction_misaligned, target};
    return {};
}

std::optional<Fault> apply(Machine& machine, const Instruction& instruction, unsigned alignment,
                           const RunOptions& options, std::size_t& output_used, RunResult& result) {
    auto& cpu = machine.cpu;
    auto next = cpu.pc + instruction.length;
    const auto fault = std::visit([&](const auto& op) -> std::optional<Fault> {
        using T = std::decay_t<decltype(op)>;
        if constexpr (std::is_same_v<T, Integer>) {
            const auto value = integer(op.op, operand(cpu, op.left), operand(cpu, op.right), is_32_bit(op.width));
            cpu.set_reg(op.destination.index, writeback(value, op.width));
        } else if constexpr (std::is_same_v<T, ProductQuotient>) {
            const auto value = multiply_divide(op.op, cpu.reg(op.left.index),
                                               cpu.reg(op.right.index), is_32_bit(op.width));
            cpu.set_reg(op.destination.index, writeback(value, op.width));
        } else if constexpr (std::is_same_v<T, PcRelative>) {
            cpu.set_reg(op.destination.index, cpu.pc + op.offset);
        } else if constexpr (std::is_same_v<T, Load>) {
            const auto address = cpu.reg(op.base.index) + op.offset;
            if (address % op.bytes != 0) return Fault{Cause::load_misaligned, address};
            std::array<std::uint8_t, 8> buffer{};
            const auto bytes = std::span(buffer).first(op.bytes);
            if (!machine.memory.read(address, bytes)) return Fault{Cause::load_access, address};
            const auto value = little_endian(bytes);
            cpu.set_reg(op.destination.index, op.sign ? extend_load(value, op.bytes) : value);
        } else if constexpr (std::is_same_v<T, Store>) {
            const auto address = cpu.reg(op.base.index) + op.offset;
            if (address % op.bytes != 0) return Fault{Cause::store_misaligned, address};
            std::array<std::uint8_t, 8> buffer{};
            const auto value = cpu.reg(op.source.index);
            for (unsigned i = 0; i < op.bytes; ++i) {
                buffer[i] = static_cast<std::uint8_t>(value >> (8 * i));
            }
            if (!machine.memory.write(address, std::span(buffer).first(op.bytes))) {
                return Fault{Cause::store_access, address};
            }
        } else if constexpr (std::is_same_v<T, Branch>) {
            if (taken(op.condition, cpu.reg(op.left.index), cpu.reg(op.right.index))) {
                next = cpu.pc + op.offset;
                return target_fault(next, alignment);
            }
        } else if constexpr (std::is_same_v<T, Jump>) {
            const auto base = op.base ? cpu.reg(op.base->index) : cpu.pc;
            const auto target = (base + op.offset) & op.target_mask;
            if (const auto invalid = target_fault(target, alignment)) return invalid;
            cpu.set_reg(op.link.index, next);
            next = target;
        } else if constexpr (std::is_same_v<T, Effect>) {
            switch (op) {
            case Effect::fence: break;
            case Effect::environment_call:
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
