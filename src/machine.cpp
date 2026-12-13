#include "execution.hpp"

#include "xenarch/bits.hpp"
#include "xenarch/rv64.hpp"

#include <bit>
#include <iomanip>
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

std::optional<Fault> target_fault(std::uint64_t target) {
    if (target % rv64_instruction_bytes != 0) return Fault{Cause::instruction_misaligned, target};
    return {};
}

std::optional<Fault> apply(Machine& machine, const Operation& operation,
                           const RunOptions& options, std::size_t& output_used, RunResult& result) {
    auto& cpu = machine.cpu;
    auto next = cpu.pc + rv64_instruction_bytes;
    const auto fault = std::visit([&](const auto& op) -> std::optional<Fault> {
        using T = std::decay_t<decltype(op)>;
        if constexpr (std::is_same_v<T, Integer>) {
            const auto value = integer(op.op, operand(cpu, op.left), operand(cpu, op.right), op.word);
            cpu.set_reg(op.destination.index, op.word ? sign_extend<32>(value) : value);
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
                return target_fault(next);
            }
        } else if constexpr (std::is_same_v<T, Jump>) {
            const auto base = op.base ? cpu.reg(op.base->index) : cpu.pc;
            const auto target = (base + op.offset) & op.target_mask;
            if (const auto invalid = target_fault(target)) return invalid;
            cpu.set_reg(op.link.index, next);
            next = target;
        } else if constexpr (std::is_same_v<T, Effect>) {
            switch (op) {
            case Effect::fence: break;
            case Effect::environment_call:
                return linux_call(machine.memory, cpu, options.output_limit, output_used, result);
            case Effect::breakpoint: return Fault{Cause::breakpoint, cpu.pc};
            }
        }
        return {};
    }, operation);
    if (!fault) cpu.pc = next;
    return fault;
}

void trace(std::ostream& output, std::uint64_t retired, std::uint64_t pc,
           const FetchResult& instruction, const std::optional<Fault>& fault,
           std::uint64_t next) {
    std::ostringstream line;
    line << retired << " pc=0x" << std::hex << pc;
    if (const auto* decoded = std::get_if<Instruction>(&instruction)) {
        line << " word=0x" << std::setw(8) << std::setfill('0') << decoded->word;
    } else if (fault && fault->cause == Cause::illegal_instruction) {
        line << " word=0x" << std::setw(8) << std::setfill('0') << fault->value;
    }
    if (fault) line << " fault=" << name(fault->cause) << " value=0x" << fault->value;
    else line << " next=0x" << next;
    output << line.str() << '\n';
}

}

FetchResult fetch_instruction(const Machine& machine, std::uint64_t pc) {
    if (auto fault = target_fault(pc)) return *fault;
    std::array<std::uint8_t, rv64_instruction_bytes> buffer{};
    if (!machine.memory.fetch(pc, buffer)) return Fault{Cause::instruction_access, pc};
    const auto bits = static_cast<std::uint32_t>(little_endian(buffer));
    if (auto operation = rv64::decode(bits)) return Instruction{bits, *operation};
    // Short encodings are rejected even if only the first parcel belongs to C.
    return Fault{Cause::illegal_instruction, bits};
}

bool execute(Machine& machine, const FetchResult& instruction,
             const RunOptions& options, std::size_t& output_used, RunResult& result) {
    const auto pc = machine.cpu.pc;
    if (const auto* decoded = std::get_if<Instruction>(&instruction)) {
        result.fault = apply(machine, decoded->operation, options, output_used, result);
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
    if (options.backend == Backend::blocks) return detail::run_blocks(machine, options);
    RunResult result;
    std::size_t output_used{};
    while (result.retired < options.instruction_limit) {
        auto instruction = detail::fetch_instruction(machine, machine.cpu.pc);
        if (!detail::execute(machine, instruction, options, output_used, result)) break;
    }
    return result;
}

}
