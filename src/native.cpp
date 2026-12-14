#include "native.hpp"

#if defined(__linux__) && defined(__x86_64__)
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <limits>
#include <iterator>
#include <sys/mman.h>
#include <unistd.h>

namespace xenarch::detail {
namespace {

using namespace ir;

struct Window {
    std::uint64_t guest_base;
    std::size_t size;
    std::uint8_t* host_base;
};

// SysV AMD64 leaf function. RDI points to the register bank and RSI to NZCV. Only
// RAX, RCX, RDX, R8 and flags are clobbered. Returns the materialized exit.
class Emitter {
public:
    std::vector<std::uint8_t> bytes{0xf3, 0x0f, 0x1e, 0xfa}; // ENDBR64 for CET.
    unsigned register_loads{}, register_stores{};

    bool lower(const Instruction& instruction, std::uint64_t pc, unsigned alignment) {
        const auto& operation = instruction.operation;
        const auto next = pc + instruction.length;
        if (const auto* op = std::get_if<Integer>(&operation)) {
            if (!op->modifier.plain() || !supports_flags(*op)) return false;
            if (op->destination.index != 0 || op->flags != FlagWrite::preserve) integer(*op);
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
            branch(next, target, condition(op->condition));
            return true;
        }
        if (const auto* op = std::get_if<FlagBranch>(&operation)) {
            const auto target = pc + op->offset;
            if (target % alignment != 0) return false;
            condition_bit(op->condition);
            branch(next, target, 0x42); // CMOVB uses the bit selected by BT.
            return true;
        }
        if (const auto* op = std::get_if<TestBranch>(&operation)) {
            const auto target = pc + op->offset;
            if (target % alignment != 0) return false;
            operand(0, op->source);
            constant(1, op->mask);
            emit({0x48, 0x85, 0xc8}); // test rax,rcx
            branch(next, target, op->nonzero ? 0x45 : 0x44);
            return true;
        }
        if (const auto* op = std::get_if<Select>(&operation)) {
            if (op->destination.index != 0) select_value(*op);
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
        checked_address(op.base, op.offset, op.bytes, op.bytes, op.address, window, pc, index);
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
        writeback(op.base, op.address);
    }

    void store_memory(const Store& op, Window window, std::uint64_t pc, std::size_t index) {
        checked_address(op.base, op.offset, op.bytes, op.bytes, op.address, window, pc, index);
        operand(2, op.source);
        // mov [rcx+rax],dl/dx/edx/rdx.
        if (op.bytes == 2) emit({0x66});
        if (op.bytes == 8) emit({0x48});
        emit({op.bytes == 1 ? std::uint8_t{0x88} : std::uint8_t{0x89}, 0x14, 0x01});
        writeback(op.base, op.address);
    }

    void pair(const Pair& op, Window window, std::uint64_t pc, std::size_t index) {
        // A single permitted window proves both transfers safe. If either
        // cannot be proved, the portable path reproduces ordered STP effects.
        checked_address(op.base, op.offset, op.bytes, 2U * op.bytes, op.address, window, pc, index);
        const auto transfer = [&](Reg reg, std::uint8_t displacement) {
            if (!op.load) operand(2, reg);
            if (op.bytes == 8) emit({0x48});
            emit({op.load ? std::uint8_t{0x8b} : std::uint8_t{0x89},
                  0x54, 0x01, displacement}); // mov between edx/rdx and [rcx+rax+disp8]
            if (op.load && reg.index != 0) store(reg, 2);
        };
        transfer(op.first, 0);
        transfer(op.second, op.bytes);
        writeback(op.base, op.address);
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

    void alignment_guard(std::uint8_t alignment, std::uint64_t pc, std::size_t index) {
        if (alignment > 1) {
            emit({0xa8, static_cast<std::uint8_t>(alignment - 1)}); // test al,alignment mask
            guard(0x85, pc, index);
        }
    }

    void checked_address(Reg base, std::uint64_t offset, std::uint8_t alignment, unsigned span,
                         const AddressForm& address, Window window, std::uint64_t pc,
                         std::size_t index) {
        operand(0, base);
        alignment_guard(address.base_alignment, pc, index);
        if (address.index) {
            operand(1, *address.index);
            const auto& modifier = address.index_modifier;
            if (modifier.extend_bits == 32) {
                if (modifier.sign) emit({0x48, 0x63, 0xc9}); // movsxd rcx,ecx
                else emit({0x89, 0xc9}); // mov ecx,ecx
            }
            if (modifier.amount != 0) emit({0x48, 0xc1, 0xe1, modifier.amount}); // shl rcx,imm8
            emit({0x48, 0x01, 0xc8});
        }
        if (address.update == AddressUpdate::after) {
            emit({0x49, 0x89, 0xc0}); // mov r8,rax, keeping the access address
            if (offset != 0) {
                constant(1, offset);
                emit({0x49, 0x01, 0xc8}); // add r8,rcx
            }
        } else if (offset != 0) {
            constant(1, offset);
            emit({0x48, 0x01, 0xc8}); // add rax,rcx (guest wraparound)
        }
        if (address.update == AddressUpdate::before) emit({0x49, 0x89, 0xc0});
        alignment_guard(alignment, pc, index);
        constant(1, window.guest_base);
        emit({0x48, 0x29, 0xc8}); // sub rax,rcx
        constant(1, window.size - span);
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
        const auto opcode = static_cast<std::uint8_t>(0xb8 + host);
        if (value <= std::numeric_limits<std::uint32_t>::max()) {
            emit({opcode}); // mov r32,imm32 zero-extends without changing flags.
            little(value, 4);
        } else {
            emit({0x48, opcode}); // movabs r64,imm64
            little(value, 8);
        }
    }

    void operand(unsigned host, const Operand& value) {
        if (const auto* reg = std::get_if<Reg>(&value)) {
            ++register_loads;
            // mov host,[rdi+disp32]; the frontend validates the register slot.
            emit({0x48, 0x8b, static_cast<std::uint8_t>(0x87 | (host << 3))});
            little(reg->index * sizeof(std::uint64_t), 4);
        } else {
            constant(host, std::get<std::uint64_t>(value));
        }
    }

    void store(Reg reg, unsigned host = 0) {
        ++register_stores;
        emit({static_cast<std::uint8_t>(host == 8 ? 0x4c : 0x48), 0x89,
              static_cast<std::uint8_t>(0x87 | ((host & 7) << 3))});
        little(reg.index * sizeof(std::uint64_t), 4);
    }

    void writeback(Reg base, const AddressForm& address) {
        if (address.update != AddressUpdate::none) store(base, 8);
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

    void branch(std::uint64_t next, std::uint64_t target, std::uint8_t cmov) {
        constant(0, next);
        constant(2, target);
        emit({0x48, 0x0f, cmov, 0xc2}); // cmovcc rax,rdx
        terminal_ = true;
    }

    void condition_bit(FlagCondition condition) {
        std::uint32_t mask{};
        for (std::uint8_t value = 0; value < 16; ++value) {
            if (matches_flags(condition, value)) mask |= std::uint32_t{1} << value;
        }
        emit({0x0f, 0xb6, 0x0e, 0x83, 0xe1, 0x0f}); // movzx ecx,[rsi]; and ecx,15
        emit({0xba}); // mov edx,imm32
        little(mask, 4);
        emit({0x0f, 0xa3, 0xca}); // bt edx,ecx
    }

    void select_value(const Select& op) {
        operand(0, op.no);
        switch (op.otherwise) {
        case SelectElse::unchanged: break;
        case SelectElse::increment: emit({0x48, 0xff, 0xc0}); break; // inc rax
        case SelectElse::invert: emit({0x48, 0xf7, 0xd0}); break; // not rax
        case SelectElse::negate: emit({0x48, 0xf7, 0xd8}); break; // neg rax
        }
        condition_bit(op.condition);
        operand(2, op.yes); // MOV preserves the carry flag from BT.
        emit({0x48, 0x0f, 0x42, 0xc2}); // cmovb rax,rdx
        if (op.width == ResultWidth::zero32) emit({0x89, 0xc0}); // mov eax,eax
        if (op.width == ResultWidth::sign32) emit({0x48, 0x98}); // cdqe
        store(op.destination);
    }

    static bool supports_flags(const Integer& op) {
        if (op.flags == FlagWrite::preserve) return true;
        if (op.flags == FlagWrite::add) return op.op == Alu::add;
        if (op.flags == FlagWrite::subtract) return op.op == Alu::sub;
        return op.op == Alu::bit_and || op.op == Alu::bit_or || op.op == Alu::bit_xor;
    }

    void save_flags(FlagWrite type) {
        // SETcc preserves the guest ALU's host flags until all have been copied.
        emit({0x0f, 0x98, 0xc2}); // sets dl
        emit({0x0f, 0x94, 0xc6}); // setz dh
        if (type != FlagWrite::logical) {
            // AArch64 subtraction uses no-borrow carry, the inverse of x86 CF.
            emit({0x0f, type == FlagWrite::subtract ? std::uint8_t{0x93} : std::uint8_t{0x92}, 0xc1});
            emit({0x0f, 0x90, 0xc5}); // seto ch
            emit({0xc0, 0xe1, 1, 0x08, 0xe9}); // shl cl,1; or cl,ch
        }
        emit({0xc0, 0xe2, 3, 0xc0, 0xe6, 2, 0x08, 0xf2}); // Pack N and Z into DL.
        if (type != FlagWrite::logical) emit({0x08, 0xca}); // or dl,cl
        emit({0x88, 0x16}); // mov [rsi],dl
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
        if (op.flags != FlagWrite::preserve) save_flags(op.flags);
        if (op.width == ResultWidth::sign32) emit({0x48, 0x98}); // cdqe
        if (op.destination.index != 0) store(op.destination);
    }
};

}

void NativeCode::Release::operator()(void* mapping) const noexcept {
    munmap(mapping, length);
}

NativeCode NativeCode::compile(std::span<const FetchResult> block, Machine& machine,
                               std::uint64_t pc, TranslationProfile* profile, std::size_t executable_limit) {
    // Sample a permitted contiguous region. The dispatcher checks its version
    // after mapping changes. Every access still checks its actual address.
    std::vector<Dependency> dependencies;
    const auto select = [&](Reg base, std::uint64_t offset, unsigned width,
                            const AddressForm& form, Access access) -> std::optional<Window> {
        if (form.pc_relative) return {};
        if (form.index) {
            const auto& modifier = form.index_modifier;
            if (form.update != AddressUpdate::none || modifier.shift != ShiftKind::left || modifier.invert ||
                (modifier.extend_bits != 0 && modifier.extend_bits != 32 && modifier.extend_bits != 64)) return {};
        }
        const auto address = resolve_address(machine.cpu, base, offset, form).access;
        auto& regions = machine.memory.regions_;
        auto region = regions.upper_bound(address);
        if (region == regions.begin()) return {};
        --region;
        const auto prefix = region->second.guard_prefix;
        const auto guest_base = region->first + prefix;
        auto backing = std::span(region->second.bytes).subspan(prefix);
        if ((region->second.permissions & static_cast<unsigned>(access)) == 0 ||
            width > backing.size() || address - guest_base > backing.size() - width) return {};
        if (machine.process && std::ranges::none_of(dependencies, [&](const Dependency& dependency) {
                return dependency.base == region->first;
            })) dependencies.push_back({region->first, region->second.version});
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
            const auto window = select(load->base, load->offset, load->bytes, load->address, Access::read);
            if (!window) break;
            emitter.load(*load, *window, pc, count);
            memory_mask |= std::uint32_t{1} << count;
        } else if (const auto* store = std::get_if<Store>(&instruction->operation)) {
            const auto window = select(store->base, store->offset, store->bytes, store->address, Access::write);
            if (!window) break;
            emitter.store_memory(*store, *window, pc, count);
            memory_mask |= std::uint32_t{1} << count;
        } else if (const auto* pair = std::get_if<Pair>(&instruction->operation)) {
            const auto window = select(pair->base, pair->offset, 2U * pair->bytes, pair->address,
                                       pair->load ? Access::read : Access::write);
            if (!window) break;
            emitter.pair(*pair, *window, pc, count);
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
    static const auto page = static_cast<std::size_t>(getpagesize());
    const auto mapped = ((length + page - 1) / page) * page;
    if (mapped > executable_limit) return {};
    const auto allocation_start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    void* raw = mmap(nullptr, length, PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) return {};
    std::unique_ptr<void, NativeCode::Release> mapping(raw, {length});
    std::memcpy(raw, emitter.bytes.data(), length);
    if (mprotect(raw, length, PROT_READ | PROT_EXEC) != 0) return {};
    if (profile) {
        const auto elapsed = std::chrono::steady_clock::now() - allocation_start;
        profile->allocation_ns += static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
        ++profile->compiled_blocks;
        profile->code_bytes += length;
        profile->executable_bytes += mapped;
        profile->register_loads += emitter.register_loads;
        profile->register_stores += emitter.register_stores;
    }
    return {std::move(mapping), count, memory_mask, static_cast<unsigned>(std::popcount(memory_mask)),
            mapped, std::move(dependencies)};
}

}

#else

namespace xenarch::detail {

void NativeCode::Release::operator()(void*) const noexcept {}
NativeCode NativeCode::compile(std::span<const FetchResult>, Machine&, std::uint64_t, TranslationProfile*, std::size_t) { return {}; }

}

#endif
