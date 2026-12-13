#include "native.hpp"

#if defined(__linux__) && defined(__x86_64__)
#include <bit>
#include <cstring>
#include <sys/mman.h>

namespace xenarch::detail {
namespace {

using namespace ir;

// SysV AMD64 leaf function. RDI points to the guest register bank. Only
// RAX, RCX, RDX and flags are clobbered. RAX returns the successor guest PC.
class Emitter {
public:
    std::vector<std::uint8_t> bytes{0xf3, 0x0f, 0x1e, 0xfa}; // ENDBR64 for CET.

    bool lower(const Operation& operation, std::uint64_t pc) {
        if (const auto* op = std::get_if<Integer>(&operation)) {
            if (op->destination.index != 0) integer(*op);
            return true;
        }
        if (const auto* op = std::get_if<PcRelative>(&operation)) {
            put_reg(op->destination, pc + op->offset);
            return true;
        }
        if (const auto* op = std::get_if<Branch>(&operation)) {
            const auto target = pc + op->offset;
            if (target % rv64_instruction_bytes != 0) return false;
            operand(0, op->left);
            operand(1, op->right);
            emit({0x48, 0x39, 0xc8}); // cmp rax,rcx
            constant(0, pc + rv64_instruction_bytes);
            constant(2, target);
            emit({0x48, 0x0f, condition(op->condition), 0xc2}); // cmovcc rax,rdx
            terminal_ = true;
            return true;
        }
        if (const auto* op = std::get_if<Jump>(&operation)) {
            const auto target = (pc + op->offset) & op->target_mask;
            if (op->base || target % rv64_instruction_bytes != 0) return false;
            put_reg(op->link, pc + rv64_instruction_bytes);
            constant(0, target);
            terminal_ = true;
            return true;
        }
        return false;
    }

    void finish(std::uint64_t fallthrough) {
        if (!terminal_) constant(0, fallthrough);
        emit({0xc3});
    }

private:
    bool terminal_{};

    void emit(std::initializer_list<std::uint8_t> encoding) {
        bytes.insert(bytes.end(), encoding);
    }

    void little(std::uint64_t value, unsigned width) {
        for (unsigned i = 0; i < width; ++i) {
            bytes.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
        }
    }

    void constant(unsigned host, std::uint64_t value) {
        emit({0x48, static_cast<std::uint8_t>(0xb8 + host)}); // movabs r64,imm64
        little(value, 8);
    }

    void operand(unsigned host, const Operand& value) {
        if (const auto* reg = std::get_if<Reg>(&value)) {
            // mov host,[rdi+disp32]; the decoder bounds the register index to 0..31.
            emit({0x48, 0x8b, static_cast<std::uint8_t>(0x87 | (host << 3))});
            little(reg->index * sizeof(std::uint64_t), 4);
        } else {
            constant(host, std::get<std::uint64_t>(value));
        }
    }

    void store(Reg reg) {
        emit({0x48, 0x89, 0x87}); // mov [rdi+disp32],rax
        little(reg.index * sizeof(std::uint64_t), 4);
    }

    void put_reg(Reg reg, std::uint64_t value) {
        if (reg.index == 0) return;
        constant(0, value);
        store(reg);
    }

    static std::uint8_t condition(Condition test) {
        switch (test) {
        case Condition::equal: return 0x44;
        case Condition::unequal: return 0x45;
        case Condition::less: return 0x4c;
        case Condition::greater_equal: return 0x4d;
        case Condition::less_unsigned: return 0x42;
        case Condition::greater_equal_unsigned: return 0x43;
        }
        return 0x44;
    }

    void integer(const Integer& op) {
        operand(0, op.left);
        operand(1, op.right);
        if (!op.word) emit({0x48}); // Operate on r64, or r32 for W variants.
        switch (op.op) {
        case Alu::add: emit({0x01, 0xc8}); break;
        case Alu::sub: emit({0x29, 0xc8}); break;
        case Alu::bit_and: emit({0x21, 0xc8}); break;
        case Alu::bit_or: emit({0x09, 0xc8}); break;
        case Alu::bit_xor: emit({0x31, 0xc8}); break;
        case Alu::shl: emit({0xd3, 0xe0}); break;
        case Alu::shr: emit({0xd3, 0xe8}); break;
        case Alu::sar: emit({0xd3, 0xf8}); break;
        case Alu::less:
        case Alu::less_unsigned:
            emit({0x39, 0xc8, 0x0f, op.op == Alu::less ? std::uint8_t{0x9c} : std::uint8_t{0x92},
                  0xc0, 0x0f, 0xb6, 0xc0}); // cmp; setl/setb al; movzx eax,al
            break;
        }
        if (op.word) emit({0x48, 0x98}); // cdqe
        store(op.destination);
    }
};

}

void NativeCode::Release::operator()(void* mapping) const noexcept {
    munmap(mapping, length);
}

void NativeCode::execute(Cpu& cpu) const {
    using Entry = std::uint64_t (*)(std::uint64_t*);
    const auto entry = std::bit_cast<Entry>(mapping.get());
    cpu.pc = entry(cpu.registers_.data());
}

NativeCode compile_native(std::span<const FetchResult> block, std::uint64_t pc) {
    Emitter emitter;
    std::size_t count{};
    for (const auto& entry : block) {
        const auto* instruction = std::get_if<Instruction>(&entry);
        if (!instruction || !emitter.lower(instruction->operation, pc)) break;
        ++count;
        pc += rv64_instruction_bytes;
    }
    if (count == 0) return {};
    emitter.finish(pc);
    const auto length = emitter.bytes.size();
    void* raw = mmap(nullptr, length, PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) return {};
    std::unique_ptr<void, NativeCode::Release> mapping(raw, {length});
    std::memcpy(raw, emitter.bytes.data(), length);
    if (mprotect(raw, length, PROT_READ | PROT_EXEC) != 0) return {};
    return {std::move(mapping), count};
}

}

#else

namespace xenarch::detail {

void NativeCode::Release::operator()(void*) const noexcept {}
void NativeCode::execute(Cpu&) const {}
NativeCode compile_native(std::span<const FetchResult>, std::uint64_t) { return {}; }

}

#endif
