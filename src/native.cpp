#include "native.hpp"

#if defined(__linux__) && defined(__x86_64__)
#include <bit>
#include <cstring>
#include <iterator>
#include <sys/mman.h>

namespace xenarch::detail {
namespace {

using namespace ir;

struct Window {
    std::uint64_t guest_base;
    std::size_t size;
    std::uint8_t* host_base;
};

// System V returns this pair of INTEGER-class eightbytes in RAX and RDX.
struct Exit {
    std::uint64_t pc;
    std::uint64_t retired;
};

// SysV AMD64 leaf function. RDI points to the guest register bank. Only
// RAX, RCX, RDX and flags are clobbered. Returns the materialized exit.
class Emitter {
public:
    std::vector<std::uint8_t> bytes{0xf3, 0x0f, 0x1e, 0xfa}; // ENDBR64 for CET.

    bool lower(const Instruction& instruction, std::uint64_t pc, unsigned alignment) {
        const auto& operation = instruction.operation;
        const auto next = pc + instruction.length;
        if (const auto* op = std::get_if<Integer>(&operation)) {
            if (op->flags != FlagWrite::preserve || !op->modifier.plain()) return false;
            if (op->destination.index != 0) integer(*op);
            return true;
        }
        if (const auto* op = std::get_if<PcRelative>(&operation)) {
            put_reg(op->destination, (pc & op->base_mask) + op->offset);
            return true;
        }
        if (const auto* op = std::get_if<Branch>(&operation)) {
            const auto target = pc + op->offset;
            if (target % alignment != 0) return false;
            operand(0, op->left);
            operand(1, op->right);
            emit({0x48, 0x39, 0xc8}); // cmp rax,rcx
            constant(0, next);
            constant(2, target);
            emit({0x48, 0x0f, condition(op->condition), 0xc2}); // cmovcc rax,rdx
            terminal_ = true;
            return true;
        }
        if (const auto* op = std::get_if<Jump>(&operation)) {
            const auto target = (pc + op->offset) & op->target_mask;
            if (op->base || target % alignment != 0) return false;
            put_reg(op->link, next);
            constant(0, target);
            terminal_ = true;
            return true;
        }
        return false;
    }

    void load(const Load& op, Window window, std::uint64_t pc, std::size_t index) {
        checked_address(op.base, op.offset, op.bytes, window, pc, index);
        // mov/movsx/movzx from [rcx+rax] into the guest result register.
        switch (op.bytes) {
        case 1:
            if (op.sign) emit({0x48, 0x0f, 0xbe, 0x04, 0x01});
            else emit({0x0f, 0xb6, 0x04, 0x01});
            break;
        case 2:
            if (op.sign) emit({0x48, 0x0f, 0xbf, 0x04, 0x01});
            else emit({0x0f, 0xb7, 0x04, 0x01});
            break;
        case 4:
            if (op.sign) emit({0x48, 0x63, 0x04, 0x01});
            else emit({0x8b, 0x04, 0x01});
            break;
        case 8:
            emit({0x48, 0x8b, 0x04, 0x01});
            break;
        }
        if (op.width == ResultWidth::zero32 && op.sign) emit({0x89, 0xc0});
        if (op.destination.index != 0) store(op.destination);
    }

    void store_memory(const Store& op, Window window, std::uint64_t pc, std::size_t index) {
        checked_address(op.base, op.offset, op.bytes, window, pc, index);
        operand(2, op.source);
        // mov [rcx+rax],dl/dx/edx/rdx.
        if (op.bytes == 2) emit({0x66});
        if (op.bytes == 8) emit({0x48});
        emit({op.bytes == 1 ? std::uint8_t{0x88} : std::uint8_t{0x89}, 0x14, 0x01});
    }

    void finish(std::uint64_t fallthrough, std::size_t count) {
        if (!terminal_) constant(0, fallthrough);
        return_count(count);
        for (const auto& guard : guards_) {
            // The guard targets the next stub in this same bounded buffer.
            const auto displacement = bytes.size() - (guard.relocation + 4);
            for (unsigned i = 0; i < 4; ++i) {
                bytes[guard.relocation + i] = static_cast<std::uint8_t>(displacement >> (8 * i));
            }
            constant(0, guard.pc);
            return_count(guard.index);
        }
    }

private:
    struct Guard { std::size_t relocation; std::uint64_t pc; std::size_t index; };
    std::vector<Guard> guards_;
    bool terminal_{};

    void return_count(std::size_t count) {
        constant(2, count);
        emit({0xc3});
    }

    void guard(std::uint8_t condition, std::uint64_t pc, std::size_t index) {
        emit({0x0f, condition}); // jcc rel32
        guards_.push_back({bytes.size(), pc, index});
        little(0, 4);
    }

    void checked_address(Reg base, std::uint64_t offset, std::uint8_t width,
                         Window window, std::uint64_t pc, std::size_t index) {
        operand(0, base);
        if (offset != 0) {
            constant(1, offset);
            emit({0x48, 0x01, 0xc8}); // add rax,rcx (guest wraparound)
        }
        if (width > 1) {
            emit({0xa8, static_cast<std::uint8_t>(width - 1)}); // test al,alignment mask
            guard(0x85, pc, index);
        }
        constant(1, window.guest_base);
        emit({0x48, 0x29, 0xc8}); // sub rax,rcx
        constant(1, window.size - width);
        emit({0x48, 0x39, 0xc8}); // cmp rax,rcx
        guard(0x87, pc, index); // ja, unsigned bounds check
        constant(1, reinterpret_cast<std::uintptr_t>(window.host_base));
    }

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
            // mov host,[rdi+disp32]; the frontend validates the register slot.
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
        if (!is_32_bit(op.width)) emit({0x48}); // Operate on r64, or r32 for W variants.
        switch (op.op) {
        case Alu::add: emit({0x01, 0xc8}); break;
        case Alu::sub: emit({0x29, 0xc8}); break;
        case Alu::bit_and: emit({0x21, 0xc8}); break;
        case Alu::bit_or: emit({0x09, 0xc8}); break;
        case Alu::bit_xor: emit({0x31, 0xc8}); break;
        case Alu::shl: emit({0xd3, 0xe0}); break;
        case Alu::shr: emit({0xd3, 0xe8}); break;
        case Alu::sar: emit({0xd3, 0xf8}); break;
        case Alu::rotate_right: emit({0xd3, 0xc8}); break;
        case Alu::less:
        case Alu::less_unsigned:
            emit({0x39, 0xc8, 0x0f, op.op == Alu::less ? std::uint8_t{0x9c} : std::uint8_t{0x92},
                  0xc0, 0x0f, 0xb6, 0xc0}); // cmp; setl/setb al; movzx eax,al
            break;
        }
        if (op.width == ResultWidth::sign32) emit({0x48, 0x98}); // cdqe
        store(op.destination);
    }
};

}

void NativeCode::Release::operator()(void* mapping) const noexcept {
    munmap(mapping, length);
}

std::size_t NativeCode::execute(Cpu& cpu) const {
    using Entry = Exit (*)(std::uint64_t*);
    const auto entry = std::bit_cast<Entry>(mapping.get());
    const auto exit = entry(cpu.registers_.data());
    cpu.pc = exit.pc;
    return static_cast<std::size_t>(exit.retired);
}

NativeCode NativeCode::compile(std::span<const FetchResult> block, Machine& machine,
                               std::uint64_t pc) {
    // Sample a permitted contiguous region. Its address, rights and backing
    // storage stay fixed throughout this run. Generated guards recheck the
    // actual effective address before entering it.
    const auto select = [&](Reg base, std::uint64_t offset, std::uint8_t width,
                            Access access) -> std::optional<Window> {
        const auto address = machine.cpu.reg(base.index) + offset;
        auto& regions = machine.memory.regions_;
        auto region = regions.upper_bound(address);
        if (region == regions.begin()) return {};
        --region;
        const auto guest_base = region->first;
        auto& backing = region->second.bytes;
        if ((region->second.permissions & static_cast<unsigned>(access)) == 0 ||
            width > backing.size() || address - guest_base > backing.size() - width) return {};
        return Window{guest_base, backing.size(), backing.data()};
    };
    Emitter emitter;
    const auto alignment = machine.instruction_alignment();
    std::size_t count{};
    std::uint32_t memory_mask{};
    for (const auto& entry : block) {
        const auto* instruction = std::get_if<Instruction>(&entry);
        if (!instruction) break;
        if (const auto* load = std::get_if<Load>(&instruction->operation)) {
            if (!load->address.plain()) break;
            const auto window = select(load->base, load->offset, load->bytes, Access::read);
            if (!window) break;
            emitter.load(*load, *window, pc, count);
            memory_mask |= std::uint32_t{1} << count;
        } else if (const auto* store = std::get_if<Store>(&instruction->operation)) {
            if (!store->address.plain()) break;
            const auto window = select(store->base, store->offset, store->bytes, Access::write);
            if (!window) break;
            emitter.store_memory(*store, *window, pc, count);
            memory_mask |= std::uint32_t{1} << count;
        } else if (!emitter.lower(*instruction, pc, alignment)) {
            break;
        }
        ++count;
        pc += instruction->length;
    }
    if (count == 0) return {};
    emitter.finish(pc, count);
    const auto length = emitter.bytes.size();
    void* raw = mmap(nullptr, length, PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) return {};
    std::unique_ptr<void, NativeCode::Release> mapping(raw, {length});
    std::memcpy(raw, emitter.bytes.data(), length);
    if (mprotect(raw, length, PROT_READ | PROT_EXEC) != 0) return {};
    return {std::move(mapping), count, memory_mask};
}

}

#else

namespace xenarch::detail {

void NativeCode::Release::operator()(void*) const noexcept {}
std::size_t NativeCode::execute(Cpu&) const { return 0; }
NativeCode NativeCode::compile(std::span<const FetchResult>, Machine&, std::uint64_t) { return {}; }

}

#endif
