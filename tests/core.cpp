#include "xenarch/bits.hpp"
#include "xenarch/elf.hpp"
#include "xenarch/rv64.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <elf.h>
#include <iostream>
#include <limits>
#include <random>
#include <sstream>
#include <source_location>

namespace {

using namespace xenarch;
constexpr unsigned r = static_cast<unsigned>(Access::read);
constexpr unsigned w = static_cast<unsigned>(Access::write);
constexpr unsigned x = static_cast<unsigned>(Access::execute);
constexpr std::uint64_t base = 0x10000;
constexpr auto ones = std::numeric_limits<std::uint64_t>::max();
constexpr auto high = std::uint64_t{1} << 63;
std::size_t checks{};
Backend backend{Backend::interpreter};

RunResult run_selected(Machine& machine, RunOptions options = {}) {
    options.backend = backend;
    return run(machine, options);
}

void check(bool condition, std::source_location where = std::source_location::current()) {
    ++checks;
    if (!condition) {
        std::cerr << where.file_name() << ':' << where.line() << " failed check " << checks << '\n';
        std::exit(1);
    }
}

constexpr std::uint32_t reg(unsigned opcode, unsigned f3, unsigned f7, unsigned rd = 3,
                            unsigned a = 1, unsigned b = 2) {
    return (f7 << 25) | (b << 20) | (a << 15) | (f3 << 12) | (rd << 7) | opcode;
}

constexpr std::uint32_t imm(unsigned opcode, unsigned f3, unsigned value, unsigned rd = 3,
                            unsigned a = 1) {
    return ((value & 0xfff) << 20) | (a << 15) | (f3 << 12) | (rd << 7) | opcode;
}

constexpr std::uint32_t branch(unsigned f3, unsigned offset) {
    return ((offset & 0x1000) << 19) | ((offset & 0x7e0) << 20) | (2U << 20) |
           (1U << 15) | (f3 << 12) | ((offset & 0x1e) << 7) | ((offset & 0x800) >> 4) | 0x63;
}

constexpr std::uint32_t jump(unsigned rd, unsigned offset) {
    return ((offset & 0x100000) << 11) | ((offset & 0x7fe) << 20) |
           ((offset & 0x800) << 9) | (offset & 0xff000) | (rd << 7) | 0x6f;
}

void put(std::span<std::uint8_t> bytes, std::size_t offset, unsigned width, std::uint64_t value) {
    for (unsigned i = 0; i < width; ++i) bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

Machine program(std::initializer_list<std::uint32_t> words) {
    std::vector<std::uint8_t> bytes(words.size() * 4);
    std::size_t offset = 0;
    for (auto word : words) {
        put(bytes, offset, 4, word);
        offset += 4;
    }
    Machine machine;
    check(machine.memory.map(base, bytes.size(), x, bytes));
    machine.cpu.pc = base;
    return machine;
}

void evaluate(std::uint32_t word, std::uint64_t lhs, std::uint64_t rhs, std::uint64_t expected,
              std::source_location where = std::source_location::current()) {
    auto machine = program({word});
    machine.cpu.set_reg(1, lhs);
    machine.cpu.set_reg(2, rhs);
    auto result = run_selected(machine, {.instruction_limit = 1});
    check(result.stop == Stop::instruction_limit && result.retired == 1, where);
    check(machine.cpu.reg(3) == expected && machine.cpu.pc == base + 4 && machine.cpu.reg(0) == 0, where);
}

void fault_is(const RunResult& result, Cause cause, std::uint64_t value,
              std::source_location where = std::source_location::current()) {
    check(result.stop == Stop::fault && result.fault == Fault{cause, value}, where);
}

void arithmetic() {
    evaluate(reg(0x33, 0, 0), ones, 1, 0);
    evaluate(reg(0x33, 0, 0x20), 0, 1, ones);
    evaluate(reg(0x33, 1, 0), 1, 127, high);
    evaluate(reg(0x33, 2, 0), high, 0, 1);
    evaluate(reg(0x33, 3, 0), high, 0, 0);
    evaluate(reg(0x33, 4, 0), 0xff00, 0xf0f0, 0x0ff0);
    evaluate(reg(0x33, 5, 0), high, 127, 1);
    evaluate(reg(0x33, 5, 0x20), high, 127, ones);
    evaluate(reg(0x33, 6, 0), 0xf00, 0xf0, 0xff0);
    evaluate(reg(0x33, 7, 0), 0xf00, 0xf0f, 0xf00);

    evaluate(imm(0x13, 0, 0x800), 0, 0, ones - 2047);
    evaluate(imm(0x13, 2, 0xfff), high, 0, 1);
    evaluate(imm(0x13, 3, 0xfff), ones - 1, 0, 1);
    evaluate(imm(0x13, 4, 0xfff), 0xf, 0, ones - 15);
    evaluate(imm(0x13, 6, 0x800), 1, 0, ones - 2046);
    evaluate(imm(0x13, 7, 0x7ff), ones, 0, 2047);
    evaluate(imm(0x13, 1, 63), 1, 0, high);
    evaluate(imm(0x13, 5, 63), high, 0, 1);
    evaluate(imm(0x13, 5, 0x43f), high, 0, ones);

    evaluate(reg(0x3b, 0, 0), 0x7fffffff, 1, 0xffffffff80000000ULL);
    evaluate(reg(0x3b, 0, 0x20), 0x123400000000ULL, 1, ones);
    evaluate(reg(0x3b, 1, 0), 1, 63, 0xffffffff80000000ULL);
    evaluate(reg(0x3b, 5, 0), 0xaabbccdd80000000ULL, 63, 1);
    evaluate(reg(0x3b, 5, 0x20), 0x80000000, 63, ones);
    evaluate(imm(0x1b, 0, 1), 0x7fffffff, 0, 0xffffffff80000000ULL);
    evaluate(imm(0x1b, 1, 31), 1, 0, 0xffffffff80000000ULL);
    evaluate(imm(0x1b, 5, 31), 0x80000000, 0, 1);
    evaluate(imm(0x1b, 5, 0x41f), 0x80000000, 0, ones);
    evaluate(0x800001b7, 0, 0, 0xffffffff80000000ULL);
    evaluate(0xfffff197, 0, 0, base - 4096);
    evaluate(0x7ffff1b7, 0, 0, 0x7ffff000);

    auto zero = program({imm(0x13, 0, 99, 0, 0), imm(0x13, 0, 7, 3, 0)});
    zero.cpu.set_reg(0, 42);
    check(run_selected(zero, {.instruction_limit = 2}).retired == 2);
    check(zero.cpu.reg(0) == 0 && zero.cpu.reg(3) == 7);
}

void multiplication_division() {
    evaluate(reg(0x33, 0, 1), high, 3, high);
    evaluate(reg(0x33, 1, 1), high, high, 1ULL << 62);
    evaluate(reg(0x33, 2, 1), ones, ones, ones);
    evaluate(reg(0x33, 3, 1), ones, ones, ones - 1);
    evaluate(reg(0x33, 4, 1), high, ones, high);
    evaluate(reg(0x33, 4, 1), ones - 6, 3, ones - 1);
    evaluate(reg(0x33, 5, 1), ones, 2, high - 1);
    evaluate(reg(0x33, 6, 1), high, ones, 0);
    evaluate(reg(0x33, 6, 1), ones - 6, 3, ones);
    evaluate(reg(0x33, 7, 1), ones, 2, 1);
    for (unsigned f3 = 4; f3 <= 7; ++f3) {
        evaluate(reg(0x33, f3, 1), high, 0, f3 < 6 ? ones : high);
        evaluate(reg(0x3b, f3, 1), 0xaabbccdd80000000ULL, 1ULL << 32,
                 f3 < 6 ? ones : 0xffffffff80000000ULL);
    }
    evaluate(reg(0x3b, 0, 1), 0x80000000, 3, 0xffffffff80000000ULL);
    evaluate(reg(0x3b, 4, 1), 0x80000000, ones, 0xffffffff80000000ULL);
    evaluate(reg(0x3b, 5, 1), 0xffffffff, 1, ones);
    evaluate(reg(0x3b, 6, 1), 0x80000000, 0xffffffff, 0);
    evaluate(reg(0x3b, 7, 1), 0x80000000, 0xffffffff, 0xffffffff80000000ULL);
}

void memory() {
    Memory memory(16);
    check(memory.map(100, 4, r | w));
    check(memory.map(104, 4, r));
    check(memory.map(108, 4, x));
    check(!memory.map(103, 1, r));
    check(!memory.map(110, 4, r));
    check(!memory.map(200, 1, w | x));
    check(!memory.map(200, 5, r));
    check(!memory.map(ones - 2, 8, r));
    const std::array<std::uint8_t, 4> data{1, 2, 3, 4};
    check(memory.write(100, data));
    check(!memory.write(102, data));
    std::array<std::uint8_t, 4> buffer{9, 9, 9, 9};
    check(memory.read(102, buffer));
    check(buffer == std::array<std::uint8_t, 4>{3, 4, 0, 0});
    check(!memory.read(105, buffer) && buffer == std::array<std::uint8_t, 4>{3, 4, 0, 0});
    check(!memory.read(ones - 1, buffer));
    check(!memory.fetch(104, buffer) && memory.fetch(108, buffer));
    check(memory.write(ones, {}));

    memory.reserve(100, 4);
    const auto generation = memory.mapping_generation();
    check(!memory.remap_data(100, 98, 4)); // Overlap with the source.
    check(!memory.remap_data(100, 110, 4)); // Overlap with executable memory.
    check(!memory.remap_data(108, 80, 4)); // Cannot relocate code.
    check(!memory.remap_data(100, 80, 9)); // Capacity still applies.
    check(!memory.remap_data(100, ones - 1, 4));
    check(memory.mapping_generation() == generation && memory.matches_reservation(100, 4));
    check(memory.remap_data(100, 80, 8));
    check(memory.mapping_generation() == generation + 1 && !memory.has_reservation());
    check(memory.read(80, buffer) && buffer == data && !memory.allows(100, 1, Access::read));
    check(memory.read(84, buffer) && buffer == std::array<std::uint8_t, 4>{});

    constexpr std::array<std::uint8_t, 8> sign_data{0x80, 0x80, 0x80, 0x80, 1, 2, 3, 0x80};
    constexpr std::array<std::uint64_t, 7> expected{
        0xffffffffffffff80ULL, 0xffffffffffff8080ULL, 0xffffffff80808080ULL,
        0x8003020180808080ULL, 0x80, 0x8080, 0x80808080
    };
    for (unsigned f3 = 0; f3 < expected.size(); ++f3) {
        auto machine = program({imm(0x03, f3, 0xff8)});
        check(machine.memory.map(0x20000, 8, r, sign_data));
        machine.cpu.set_reg(1, 0x20008);
        check(run_selected(machine, {.instruction_limit = 1}).retired == 1);
        check(machine.cpu.reg(3) == expected[f3]);
    }
    for (unsigned f3 = 0; f3 < 4; ++f3) {
        // S-type -8 uses high 7 bits 0x7f and low 5 bits 24.
        auto machine = program({reg(0x23, f3, 0x7f, 24)});
        check(machine.memory.map(0x20000, 8, r | w));
        machine.cpu.set_reg(1, 0x20008);
        machine.cpu.set_reg(2, 0x123456789abcdef0ULL);
        check(run_selected(machine, {.instruction_limit = 1}).retired == 1);
        std::array<std::uint8_t, 8> actual{}, expected_bytes{};
        put(expected_bytes, 0, 1U << f3, 0x123456789abcdef0ULL);
        check(machine.memory.read(0x20000, actual) && actual == expected_bytes);
    }
    auto to_zero = program({imm(0x03, 2, 0, 0)});
    to_zero.cpu.set_reg(1, 0x20000);
    fault_is(run_selected(to_zero), Cause::load_access, 0x20000);
    check(to_zero.cpu.pc == base);

    auto misload = program({imm(0x03, 3, 0)});
    misload.cpu.set_reg(1, 0x20001);
    misload.cpu.set_reg(3, 123);
    fault_is(run_selected(misload), Cause::load_misaligned, 0x20001);
    check(misload.cpu.reg(3) == 123);

    auto store = program({reg(0x23, 3, 0, 0)});
    store.cpu.set_reg(1, base + 1);
    fault_is(run_selected(store), Cause::store_misaligned, base + 1);
    store.cpu.set_reg(1, base);
    fault_is(run_selected(store), Cause::store_access, base);
}

void native_memory_guards() {
    constexpr std::uint64_t address = 0x30000;
    for (const auto permissions : {r, r | w}) {
        auto machine = program({imm(0x13, 0, 8, 1), reg(0x23, 3, 0, 0)});
        check(machine.memory.map(address, 12, r | w));
        check(machine.memory.map(address + 12, 12, permissions));
        machine.cpu.set_reg(1, address);
        machine.cpu.set_reg(2, 0xffffaa55'12345678ULL);
        const auto result = run_selected(machine, {.instruction_limit = 2});
        std::array<std::uint8_t, 8> bytes{};
        check(machine.memory.read(address + 8, bytes));
        if (permissions == r) {
            fault_is(result, Cause::store_access, address + 8);
            check(result.retired == 1 && machine.cpu.pc == base + 4 && little_endian(bytes) == 0);
        } else {
            check(result.retired == 2 && machine.cpu.pc == base + 8 &&
                  little_endian(bytes) == machine.cpu.reg(2));
        }
#if defined(__linux__) && defined(__x86_64__)
        if (backend == Backend::native) {
            check(result.native_retired == 1 && result.native_memory_retired == 0 &&
                  result.native_guard_misses == 1);
        }
#endif
    }

    auto misaligned = program({imm(0x13, 0, 1, 1), imm(0x03, 3, 0, 0)});
    check(misaligned.memory.map(address, 16, r));
    misaligned.cpu.set_reg(1, address);
    const auto result = run_selected(misaligned, {.instruction_limit = 2});
    fault_is(result, Cause::load_misaligned, address + 1);
    check(result.retired == 1 && misaligned.cpu.pc == base + 4 && misaligned.cpu.reg(0) == 0);
#if defined(__linux__) && defined(__x86_64__)
    if (backend == Backend::native) check(result.native_guard_misses == 1);
#endif
}

void control_flow() {
    constexpr std::array<unsigned, 6> f3s{0, 1, 4, 5, 6, 7};
    constexpr std::array<bool, 6> is_taken{false, true, true, false, false, true};
    for (std::size_t i = 0; i < f3s.size(); ++i) {
        auto machine = program({branch(f3s[i], 8)});
        machine.cpu.set_reg(1, ones);
        machine.cpu.set_reg(2, 1);
        check(run_selected(machine, {.instruction_limit = 1}).retired == 1);
        check(machine.cpu.pc == base + (is_taken[i] ? 8 : 4));
    }
    auto backward = program({branch(0, 0x1ffc)});
    check(run_selected(backward, {.instruction_limit = 1}).retired == 1);
    check(backward.cpu.pc == base - 4);

    auto no_target_fault = program({branch(1, 2)});
    check(run_selected(no_target_fault, {.instruction_limit = 1}).retired == 1);
    auto target_fault = program({branch(0, 2)});
    fault_is(run_selected(target_fault), Cause::instruction_misaligned, base + 2);
    check(target_fault.cpu.pc == base);

    auto jal = program({jump(3, 0x100800)});
    check(run_selected(jal, {.instruction_limit = 1}).retired == 1);
    check(jal.cpu.reg(3) == base + 4 && jal.cpu.pc == base - 0xff800);
    auto jalr = program({imm(0x67, 0, 1, 1, 1)});
    jalr.cpu.set_reg(1, base + 8);
    check(run_selected(jalr, {.instruction_limit = 1}).retired == 1);
    check(jalr.cpu.reg(1) == base + 4 && jalr.cpu.pc == base + 8);

    auto misjump = program({jump(3, 2)});
    misjump.cpu.set_reg(3, 55);
    fault_is(run_selected(misjump), Cause::instruction_misaligned, base + 2);
    check(misjump.cpu.reg(3) == 55 && misjump.cpu.pc == base);
    auto bad_fetch = program({jump(3, 4)});
    auto result = run_selected(bad_fetch);
    fault_is(result, Cause::instruction_access, base + 4);
    check(result.retired == 1 && bad_fetch.cpu.reg(3) == base + 4);

    auto odd_fetch = program({0x13});
    odd_fetch.cpu.pc += 2;
    fault_is(run_selected(odd_fetch), Cause::instruction_misaligned, base + 2);
    auto no_exec = Machine{};
    check(no_exec.memory.map(0, 4, r));
    fault_is(run_selected(no_exec), Cause::instruction_access, 0);
}

void faults_and_limits() {
    for (const auto bits : {0U, 0xffffffffU, 0x040081b3U, reg(0x3b, 1, 1), reg(0x3b, 2, 1), reg(0x3b, 3, 1), 0x0000100fU, 0x001000f3U,
                            imm(0x1b, 1, 32), imm(0x13, 5, 0x200), imm(0x67, 1, 0),
                            imm(0x03, 7, 0), reg(0x23, 4, 0), branch(2, 0)}) {
        auto machine = program({bits});
        const auto result = run_selected(machine);
        fault_is(result, Cause::illegal_instruction, bits);
        check(result.retired == 0 && machine.cpu.pc == base);
    }
    auto fence = program({0x0ff0000f, 0x8330000f, 0xf331820f});
    check(run_selected(fence, {.instruction_limit = 3}).retired == 3);
    auto breakpoint = program({0x00100073});
    fault_is(run_selected(breakpoint), Cause::breakpoint, base);
    auto syscall = program({0x00000073});
    syscall.cpu.set_reg(17, 999);
    fault_is(run_selected(syscall), Cause::unsupported_syscall, 999);
    auto loop = program({imm(0x13, 0, 1, 3, 3), jump(0, 0x1ffffc)});
    auto result = run_selected(loop, {.instruction_limit = 0});
    check(result.stop == Stop::instruction_limit && result.retired == 0 && loop.cpu.pc == base);
    result = run_selected(loop, {.instruction_limit = 17});
    check(result.stop == Stop::instruction_limit && result.retired == 17 &&
          loop.cpu.reg(3) == 9 && loop.cpu.pc == base + 4);
#if defined(__linux__) && defined(__x86_64__)
    // The loop's two-instruction cached prefix must yield to a one-step budget.
    if (backend == Backend::native) check(result.native_retired == 16);
#endif

    auto successor = program({jump(0, 8), 0, imm(0x13, 0, 7), 0x00100073});
    result = run_selected(successor, {.instruction_limit = 1, .adaptive = {.hot_threshold = 1}});
    check(result.stop == Stop::instruction_limit && result.retired == 1 && successor.cpu.pc == base + 8);
#if defined(__linux__) && defined(__x86_64__)
    if (backend == Backend::native || backend == Backend::adaptive) check(result.native_retired == 1);
#endif
    result = run_selected(successor);
    fault_is(result, Cause::breakpoint, base + 12);
    check(result.retired == 1 && successor.cpu.pc == base + 12 && successor.cpu.reg(3) == 7);

    auto tracing = program({0x13, 0});
    std::ostringstream trace;
    result = run_selected(tracing, {.trace = &trace});
    check(result.native_retired == 0);
    check(trace.str() == "0 pc=0x10000 word=0x00000013 next=0x10004\n"
                         "1 pc=0x10004 word=0x00000000 fault=illegal-instruction value=0x0\n");
}

std::vector<std::uint8_t> elf_fixture() {
    std::vector<std::uint8_t> bytes(132);
    bytes[0] = 0x7f;
    bytes[1] = 'E';
    bytes[2] = 'L';
    bytes[3] = 'F';
    bytes[4] = 2;
    bytes[5] = 1;
    bytes[6] = 1;
    put(bytes, 16, 2, 2);
    put(bytes, 18, 2, 243);
    put(bytes, 20, 4, 1);
    put(bytes, 24, 8, base);
    put(bytes, 32, 8, 64);
    put(bytes, 52, 2, 64);
    put(bytes, 54, 2, 56);
    put(bytes, 56, 2, 1);
    put(bytes, 64, 4, 1);
    put(bytes, 68, 4, 5);
    put(bytes, 72, 8, 128);
    put(bytes, 80, 8, base);
    put(bytes, 96, 8, 4);
    put(bytes, 104, 8, 8);
    put(bytes, 112, 8, 4);
    put(bytes, 128, 4, 0x13);
    return bytes;
}

void executable_validation() {
    const auto valid = elf_fixture();
    auto image = load_elf(valid);
    auto* machine = std::get_if<Machine>(&image);
    check(machine && machine->cpu.pc == base && machine->cpu.reg(2) == stack_top);
    std::array<std::uint8_t, 4> bss{1, 1, 1, 1};
    check(machine->memory.read(base + 4, bss) && little_endian(bss) == 0);
    check(!machine->memory.write(base, bss) && !machine->memory.fetch(stack_top - 4, bss));
    for (std::size_t size = 0; size < valid.size(); ++size) {
        check(std::holds_alternative<LoadError>(load_elf(std::span(valid).first(size))));
    }
    struct Patch { std::size_t offset; unsigned width; std::uint64_t value; };
    constexpr std::array corrupt{
        Patch{0, 1, 0}, Patch{4, 1, 1}, Patch{5, 1, 2}, Patch{6, 1, 0},
        Patch{7, 1, 1}, Patch{8, 1, 1}, Patch{16, 2, 3}, Patch{18, 2, 62},
        Patch{20, 4, 0}, Patch{24, 8, base + 2}, Patch{24, 8, base + 4},
        Patch{32, 8, ones}, Patch{48, 4, 2}, Patch{52, 2, 0}, Patch{54, 2, 0},
        Patch{56, 2, 0}, Patch{56, 2, 129}, Patch{64, 4, 2}, Patch{64, 4, 3},
        Patch{64, 4, 7}, Patch{68, 4, 7}, Patch{68, 4, 4}, Patch{68, 4, 13},
        Patch{72, 8, ones}, Patch{80, 8, ones - 3}, Patch{96, 8, 9},
        Patch{104, 8, 3}, Patch{104, 8, Memory::default_capacity + 1},
        Patch{112, 8, 3}, Patch{112, 8, 4096},
    };
    for (const auto& patch : corrupt) {
        auto bytes = valid;
        put(bytes, patch.offset, patch.width, patch.value);
        check(std::holds_alternative<LoadError>(load_elf(bytes)));
    }
    auto overlap = valid;
    overlap.resize(192);
    std::ranges::copy(std::span(valid).subspan(64, 56), overlap.begin() + 120);
    put(overlap, 56, 2, 2);
    check(std::holds_alternative<LoadError>(load_elf(overlap)));
    auto stack_collision = valid;
    put(stack_collision, 24, 8, stack_top - 4);
    put(stack_collision, 80, 8, stack_top - 4);
    check(std::holds_alternative<LoadError>(load_elf(stack_collision)));
}

std::uint64_t guest_word(const Memory& memory, std::uint64_t address) {
    std::array<std::uint8_t, 8> bytes;
    check(memory.read(address, bytes));
    return little_endian(bytes);
}

void process_startup() {
    auto file = elf_fixture();
    ProcessConfig config{{"cat", "sample"}, {"MODE=fixture"}, {}};
    check(std::holds_alternative<LoadError>(load_elf(file, config))); // Headers outside PT_LOAD.
    put(file, 72, 8, 0);
    put(file, 96, 8, file.size());
    put(file, 104, 8, file.size());
    put(file, 24, 8, base + 128);
    const auto verify = [&](std::uint8_t sp) {
        auto image = load_elf(file, config);
        auto* machine = std::get_if<Machine>(&image);
        check(machine && machine->process && machine->cpu.pc == base + 128);
        auto cursor = machine->cpu.reg(sp);
        const auto word = [&] {
            const auto value = guest_word(machine->memory, cursor);
            cursor += 8;
            return value;
        };
        const auto text = [&](std::uint64_t address, std::string_view expected) {
            std::vector<std::uint8_t> bytes(expected.size() + 1);
            check(machine->memory.read(address, bytes) && bytes.back() == 0 &&
                  std::ranges::equal(expected, std::span(bytes).first(expected.size())));
        };
        check(cursor % 16 == 0 && word() == 2);
        const auto execfn = word();
        text(execfn, "cat");
        text(word(), "sample");
        check(word() == 0);
        text(word(), "MODE=fixture");
        check(word() == 0);
        std::map<std::uint64_t, std::uint64_t> auxiliary;
        while (const auto key = word()) auxiliary.emplace(key, word());
        check(word() == 0 && auxiliary.at(AT_PHDR) == base + 64 && auxiliary.at(AT_PHNUM) == 1 &&
              auxiliary.at(AT_PHENT) == 56 && auxiliary.at(AT_ENTRY) == base + 128 &&
              auxiliary.at(AT_PAGESZ) == 4096 && auxiliary.at(AT_EXECFN) == execfn &&
              machine->memory.allows(auxiliary.at(AT_RANDOM), 16, Access::read));
    };
    verify(2);
    put(file, 18, 2, EM_AARCH64);
    put(file, 128, 4, 0xd503201f);
    verify(32);
    auto invalid = config;
    invalid.environment = {"=invalid"};
    check(std::holds_alternative<LoadError>(load_elf(file, invalid)));
    invalid = config;
    invalid.arguments.emplace_back(stack_size, 'a');
    check(std::holds_alternative<LoadError>(load_elf(file, invalid)));
    invalid = config;
    invalid.files = {{"same", {}}, {"same", {}}};
    check(std::holds_alternative<LoadError>(load_elf(file, invalid)));
}

void process_program_headers() {
    auto file = elf_fixture();
    std::array<std::uint8_t, 56> load{};
    std::ranges::copy(std::span(file).subspan(64, 56), load.begin());
    file.resize(248);
    put(file, 24, 8, base + 240);
    put(file, 56, 2, 3);
    std::ranges::fill(std::span(file).subspan(64, 176), std::uint8_t{});
    std::ranges::copy(load, file.begin() + 176);
    put(file, 184, 8, 0);
    put(file, 208, 8, file.size());
    put(file, 216, 8, file.size());
    put(file, 64, 4, PT_PHDR);
    put(file, 72, 8, 64);
    put(file, 80, 8, base + 64);
    put(file, 96, 8, 168);
    put(file, 104, 8, 168);
    const ProcessConfig config{{"fixture"}, {}, {}};
    for (const auto machine : {EM_RISCV, EM_AARCH64}) {
        put(file, 18, 2, static_cast<unsigned>(machine));
        put(file, 240, 4, machine == EM_RISCV ? 0x13 : 0xd503201f);
        check(std::holds_alternative<Machine>(load_elf(file, config)));
        for (const auto offset : {72U, 80U, 96U, 104U}) {
            auto bad = file;
            put(bad, offset, 8, 1);
            check(std::holds_alternative<LoadError>(load_elf(bad, config)));
        }
        auto duplicate = file;
        std::ranges::copy(std::span(file).subspan(64, 56), duplicate.begin() + 120);
        check(std::holds_alternative<LoadError>(load_elf(duplicate, config)));
        auto late = file;
        std::swap_ranges(late.begin() + 64, late.begin() + 120, late.begin() + 176);
        check(std::holds_alternative<LoadError>(load_elf(late, config)));
        auto alias = file;
        std::ranges::copy(std::span(file).subspan(176, 56), alias.begin() + 120);
        put(alias, 136, 8, base - 4096);
        put(alias, 192, 8, base + 4096);
        put(alias, 24, 8, base + 4096 + 240);
        put(alias, 80, 8, base - 4096 + 64);
        check(std::holds_alternative<Machine>(load_elf(alias, config)));
    }
}

void static_tls_headers() {
    auto file = elf_fixture();
    file.resize(264);
    put(file, 24, 8, base + 224);
    put(file, 56, 2, 2);
    put(file, 72, 8, 0);
    put(file, 96, 8, file.size());
    put(file, 104, 8, file.size());
    put(file, 224, 4, 0x13);
    constexpr std::size_t tls = 120;
    put(file, tls, 4, PT_TLS);
    put(file, tls + 8, 8, 256);
    put(file, tls + 16, 8, base + 256);
    put(file, tls + 32, 8, 8);
    put(file, tls + 40, 8, 4096);
    put(file, tls + 48, 8, 64);
    const ProcessConfig config{{"fixture"}, {}, {}};
    check(std::holds_alternative<Machine>(load_elf(file, config)));
    check(std::holds_alternative<LoadError>(load_elf(file)));
    const auto reject = [&](std::size_t field, std::uint64_t value) {
        auto corrupted = file;
        put(corrupted, tls + field, 8, value);
        check(std::holds_alternative<LoadError>(load_elf(corrupted, config)));
    };
    reject(8, 257);          // File template truncated.
    reject(16, base + 248);  // Readable mapping, but the wrong file bytes.
    reject(40, 4);
    reject(40, 2U * 1024U * 1024U);
    reject(48, 0);
    reject(48, 24);
    reject(48, 8192);
    put(file, tls + 32, 8, 0);
    check(std::holds_alternative<Machine>(load_elf(file, config)));
}

void process_syscalls(GuestProfile profile, std::uint32_t instruction) {
    auto machine = program({instruction});
    machine.profile = profile;
    auto& process = machine.process.emplace();
    process.files = {{"sample", {1, 2, 3, 4, 5}}};
    constexpr auto buffer = base + 0x4000;
    constexpr auto heap = base + 0x8000;
    process.heap_base = process.program_break = heap;
    check(machine.memory.map(buffer, 32, r | w));
    const std::array<std::uint8_t, 7> path{'s', 'a', 'm', 'p', 'l', 'e', 0};
    check(machine.memory.write(buffer, path));
    const auto abi = frontend(profile).linux_registers;
    std::vector<Output> captured;
    const auto call = [&](std::uint64_t syscall, std::initializer_list<std::uint64_t> arguments) {
        constexpr auto minus_one = std::uint64_t{0} - 1;
        check(arguments.size() <= 6);
        const std::array registers{abi.result, abi.arg1, abi.arg2, abi.arg3, abi.arg4, abi.arg5};
        for (const auto slot : registers) machine.cpu.set_reg(slot, minus_one);
        std::size_t i{};
        for (auto value : arguments) machine.cpu.set_reg(registers[i++], value);
        machine.cpu.set_reg(abi.syscall_number, syscall);
        machine.cpu.pc = base;
        auto result = run_selected(machine, {.instruction_limit = 1});
        check(result.retired == 1 && result.stop == Stop::instruction_limit);
        captured = std::move(result.output);
        return machine.cpu.reg(abi.result);
    };
    const auto err = [](unsigned code) { return std::uint64_t{0} - code; };
    constexpr auto cwd = std::uint64_t{0} - 100;
    check(call(56, {cwd, buffer, 1}) == err(EACCES));
    check(call(56, {cwd, buffer + 1, 0}) == err(ENOENT));
    check(call(56, {cwd, ones, 0}) == err(EFAULT));
    check(call(56, {cwd, buffer, 0}) == 3 && call(56, {cwd, buffer, 0}) == 4);
    check(call(63, {3, buffer + 31, 2}) == err(EFAULT));
    check(call(63, {3, buffer + 16, 2}) == 2 && guest_word(machine.memory, buffer + 16) == 0x0201);
    check(call(63, {4, buffer + 16, 5}) == 5 && guest_word(machine.memory, buffer + 16) == 0x0504030201);
    check(call(63, {3, buffer + 16, 5}) == 3 && call(63, {3, ones, 5}) == 0);
    check(call(57, {3}) == 0 && call(57, {3}) == err(EBADF) && call(63, {3, buffer, 1}) == err(EBADF));
    check(call(56, {cwd, buffer, 0}) == 3 && call(63, {0, buffer, 1}) == 0);
    const auto vector_address = buffer + 4096;
    check(machine.memory.map(vector_address, 64, r | w));
    std::array<std::uint8_t, 32> iov{};
    put(iov, 0, 8, buffer + 16);
    put(iov, 8, 8, 2);
    put(iov, 16, 8, buffer + 31);
    put(iov, 24, 8, 3);
    check(machine.memory.write(vector_address, iov));
    check(call(65, {3, vector_address, 2}) == err(EFAULT));
    check(call(65, {3, vector_address, 65}) == err(EINVAL));
    put(iov, 16, 8, buffer + 24);
    check(machine.memory.write(vector_address, iov));
    check(call(65, {3, vector_address, 2}) == 5);
    check(guest_word(machine.memory, buffer + 16) % 65536 == 0x0201);
    check(guest_word(machine.memory, buffer + 24) == 0x050403);
    check(call(66, {1, vector_address, 2}) == 5 && captured == std::vector<Output>{{1, {1, 2, 3, 4, 5}}});
    put(iov, 16, 8, ones);
    check(machine.memory.write(vector_address, iov));
    check(call(66, {1, vector_address, 2}) == err(EFAULT) && captured.empty());
    check(call(62, {3, std::uint64_t{0} - 3, 2}) == 2 && call(63, {3, buffer + 16, 1}) == 1);
    check(guest_word(machine.memory, buffer + 16) % 256 == 3);
    check(call(62, {3, 1000, 0}) == 1000 && call(63, {3, ones, 1}) == 0);
    check(call(62, {3, ones, 0}) == err(EINVAL) && call(62, {1, 0, 1}) == err(ESPIPE));
    check(call(29, {1, 0x5413, ones}) == err(ENOTTY));
    check(call(57, {1}) == 0 && call(66, {1, vector_address, 2}) == err(EBADF) &&
          call(29, {1, 0x5413, ones}) == err(EBADF));

    check(call(113, {0, buffer}) == 0 && guest_word(machine.memory, buffer) == 946684800 &&
          guest_word(machine.memory, buffer + 8) == 0);
    check(call(113, {1, buffer}) == err(EINVAL));
    check(call(113, {0, buffer + 24}) == err(EFAULT));
    check(call(135, {2, 0, buffer, 16}) == err(EINVAL));
    std::array<std::uint8_t, 32> sig_data{};
    constexpr auto int_mask = 2U;
    constexpr auto kill_stop_mask = (1U << 8) | (1U << 18);
    put(sig_data, 0, 8, int_mask | kill_stop_mask);
    check(machine.memory.write(buffer, sig_data));
    check(call(135, {0, buffer, buffer + 8, 8}) == 0 && guest_word(machine.memory, buffer + 8) == 0);
    check(call(135, {2, 0, buffer + 8, 8}) == 0 && guest_word(machine.memory, buffer + 8) == int_mask);
    check(call(135, {1, buffer, ones, 8}) == err(EFAULT));
    check(call(135, {2, 0, buffer + 8, 8}) == 0 && guest_word(machine.memory, buffer + 8) == int_mask);
    check(call(135, {1, buffer, buffer + 8, 8}) == 0);
    check(call(135, {2, 0, buffer + 8, 8}) == 0 && guest_word(machine.memory, buffer + 8) == 0);

    const auto mask_offset = profile == GuestProfile::aarch64 ? 24U : 16U;
    put(sig_data, 0, 8, base);
    put(sig_data, 8, 8, 0x10000000);
    put(sig_data, mask_offset, 8, int_mask | kill_stop_mask);
    check(machine.memory.write(buffer, sig_data));
    check(call(134, {2, buffer, buffer, 8}) == 0 && guest_word(machine.memory, buffer) == 0);
    check(call(134, {2, 0, buffer, 8}) == 0 && guest_word(machine.memory, buffer) == base &&
          guest_word(machine.memory, buffer + mask_offset) == int_mask);
    check(call(134, {2, 0, buffer + 16, 8}) == err(EFAULT));
    check(call(134, {9, buffer, 0, 8}) == err(EINVAL));
    check(call(134, {2, buffer, 0, 16}) == err(EINVAL));

    check(call(214, {0}) == heap && !machine.memory.allows(heap, 1, Access::read));
    check(call(214, {heap + 4100}) == heap + 4100 && guest_word(machine.memory, heap + 4096) == 0);
    check(machine.memory.write(heap + 4096, path));
    check(call(214, {heap + 1}) == heap + 1 && !machine.memory.allows(heap + 4096, 1, Access::read));
    check(call(214, {heap + 4100}) == heap + 4100 && guest_word(machine.memory, heap + 4096) == 0);
    check(call(214, {ones}) == heap + 4100 && !machine.memory.allows(heap, 1, Access::execute));
    check(call(222, {heap, 8192, 0, 0x32, ones, 0}) == err(EINVAL));
    check(call(222, {heap + 4096, 4096, 0, 0x32, ones, 0}) == err(EINVAL));
    check(call(222, {heap, 4096, 0, 0x32, ones, 0}) == heap);
    check(!machine.memory.allows(heap, 1, Access::read) && !machine.memory.allows(heap, 1, Access::write));
    check(!machine.memory.allows(heap + 4095, 2, Access::read) &&
          machine.memory.allows(heap + 4096, 1, Access::write));

    check(call(222, {0, 4096, 7, 0x22, ones, 0}) == err(EINVAL));
    check(call(222, {0, 4096, 3, 0x32, ones, 0}) == err(EINVAL));
    check(call(222, {0, ones, 3, 0x22, ones, 0}) == err(ENOMEM));
    const auto mapping = call(222, {0, 4097, 3, 0x22, ones, 0});
    check(mapping % 4096 == 0 && machine.memory.allows(mapping, 8192, Access::write) &&
          !machine.memory.allows(mapping, 1, Access::execute));
    check(call(215, {mapping, 4096}) == err(EINVAL) && guest_word(machine.memory, mapping) == 0);
    check(call(215, {mapping, 4097}) == 0 && !machine.memory.allows(mapping, 1, Access::read));
    const auto readonly = call(222, {0, 4096, 1, 0x22, ones, 0});
    check(guest_word(machine.memory, readonly) == 0 && !machine.memory.write(readonly, path));

    const auto first = call(222, {0, 4096, 3, 0x22, ones, 0});
    const auto adjacent = call(222, {0, 4096, 3, 0x22, ones, 0});
    check(adjacent == first + 4096 && machine.memory.write(first, path));
    check(machine.memory.write(adjacent, path));
    const auto generation = machine.memory.mapping_generation();
    check(call(216, {first, 4096, 0, 0}) == err(EINVAL));
    check(call(216, {first, 4096, 8192, 3}) == err(EINVAL)); // No fixed replacement.
    check(call(216, {first, 8192, 12288, 1}) == err(EFAULT)); // Exact tracked region.
    check(call(216, {readonly, 4096, 8192, 1}) == err(EFAULT));
    check(call(216, {first, 4096, ones, 1}) == err(ENOMEM));
    check(call(216, {first, 4096, 8192, 0}) == err(ENOMEM));
    check(call(216, {first, 1, 4096, 0}) == first);
    check(machine.memory.mapping_generation() == generation);
    check(guest_word(machine.memory, first) == guest_word(machine.memory, adjacent));

    const auto moved = call(216, {first, 4096, 4097, 1});
    check(moved == adjacent + 4096 && !machine.memory.allows(first, 1, Access::read));
    check(machine.memory.mapping_generation() == generation + 1);
    check(guest_word(machine.memory, moved) == guest_word(machine.memory, adjacent));
    check(guest_word(machine.memory, moved + 4096) == 0 && !machine.memory.allows(moved, 8192, Access::execute));
    check(machine.memory.write(moved + 4096, path));
    check(call(216, {moved, 8192, 4096, 0}) == moved && !machine.memory.allows(moved + 4096, 1, Access::read));
    check(call(216, {moved, 4096, 12288, 0}) == moved && guest_word(machine.memory, moved + 4096) == 0);
    check(call(222, {0, 4096, 3, 0x22, ones, 0}) == moved + 12288);
    check(call(215, {first, 4096}) == err(EINVAL) && call(215, {moved, 12288}) == 0);
}

void reservation_boundaries() {
    constexpr auto data = base + 0x4000;
    const auto lr = reg(0x2f, 2, 8, 5, 1, 0);
    const auto sc = reg(0x2f, 2, 12, 6, 1, 7);
    auto machine = program({lr, jump(0, 4), reg(0x23, 2, 0, 0, 1, 7), sc});
    check(machine.memory.map(data, 8, r | w));
    machine.cpu.set_reg(1, data);
    machine.cpu.set_reg(7, 77);
    const auto result = run_selected(machine, {.instruction_limit = 4});
    check(result.retired == 4 && machine.cpu.reg(6) == 1 && guest_word(machine.memory, data) == 77 &&
          !machine.memory.has_reservation());

    auto denied = program({lr, sc});
    check(denied.memory.map(data, 4, r));
    denied.cpu.set_reg(1, data);
    denied.cpu.set_reg(6, 123);
    const auto fault = run_selected(denied, {.instruction_limit = 2});
    fault_is(fault, Cause::store_access, data);
    check(fault.retired == 1 && denied.cpu.pc == base + 4 && denied.cpu.reg(6) == 123);
    check(!rv64::decode(reg(0x2f, 2, 8, 5, 1, 7))); // LR requires rs2=x0.

    // A caller may enter run() with a reservation from an earlier step.
    // The first store has a valid native window but must clear the monitor.
    auto resumed = program({reg(0x23, 2, 0, 0, 1, 7), sc});
    check(resumed.memory.map(data, 8, r | w));
    resumed.memory.reserve(data, 4);
    resumed.cpu.set_reg(1, data);
    resumed.cpu.set_reg(7, 101);
    const auto resumed_result = run_selected(resumed, {.instruction_limit = 2});
    check(resumed_result.retired == 2 && resumed_result.native_memory_retired == 0 &&
          resumed.cpu.reg(6) == 1 && guest_word(resumed.memory, data) == 101 && !resumed.memory.has_reservation());
}

void mapped_region_edits() {
    Memory memory(32);
    constexpr std::array<std::uint8_t, 8> original{1, 2, 3, 4, 5, 6, 7, 8};
    check(memory.map(16, original.size(), r | w, original));
    check(memory.map(24, original.size(), r | w, original));
    const auto generation = memory.mapping_generation();
    check(!memory.protect(19, 14, r) && !memory.protect(16, 1, w | x));
    check(!memory.replace(15, 4, r, {}) && !memory.unmap(30, 3));
    check(memory.mapping_generation() == generation && memory.allows(16, 16, Access::write));
    memory.reserve(19, 1);
    check(memory.protect(19, 8, r) && !memory.has_reservation());
    check(memory.allows(16, 3, Access::write) && !memory.allows(18, 2, Access::write));
    check(memory.allows(27, 5, Access::write));
    std::array<std::uint8_t, 8> readback{};
    check(memory.read(16, readback) && readback == original);
    const auto executable = memory.executable_generation();
    check(memory.replace(20, 8, r | x, std::span(original).first(2)));
    check(memory.executable_generation() == executable + 1 && memory.allows(20, 8, Access::execute));
    check(!memory.allows(19, 2, Access::execute) && !memory.allows(20, 8, Access::write));
    check(memory.read(20, readback) && readback == std::array<std::uint8_t, 8>{1, 2});
    check(memory.unmap(22, 4) && memory.executable_generation() == executable + 2);
    check(!memory.allows(20, 8, Access::read) && memory.map(22, 4, r));
}

void dynamic_code_replacement() {
    constexpr auto address = anonymous_mapping_base;
    constexpr auto entry = address + 256;
    for (const auto executable : {true, false}) {
        const auto call = imm(0x67, 0, 0, 5, 4);
        auto machine = program({call, 0x73, call, 0x00100073});
        std::vector<std::uint8_t> bytes(264);
        bytes[0] = 0x7f;
        bytes[1] = 'E';
        bytes[2] = 'L';
        bytes[3] = 'F';
        bytes[4] = 2;
        bytes[5] = 1;
        bytes[6] = 1;
        put(bytes, 16, 2, 3); // ET_DYN
        put(bytes, 18, 2, 243);
        put(bytes, 256, 4, imm(0x13, 0, 11, 6, 0));
        put(bytes, 260, 4, imm(0x67, 0, 0, 0, 5));
        check(machine.memory.map(address, 4096, r | x, bytes));
        put(bytes, 256, 4, imm(0x13, 0, 22, 6, 0));
        auto& process = machine.process.emplace();
        process.dynamic = true;
        process.files.push_back({"/controlled.so", std::move(bytes)});
        process.descriptors[0] = LinuxProcess::Descriptor{0};
        machine.cpu.set_reg(4, entry);
        machine.cpu.set_reg(10, address);
        machine.cpu.set_reg(11, 4096);
        machine.cpu.set_reg(12, executable ? r | x : r);
        machine.cpu.set_reg(13, 0x12); // MAP_PRIVATE | MAP_FIXED
        machine.cpu.set_reg(14, 3);
        machine.cpu.set_reg(17, 222);
        TranslationProfile profile;
        const auto result = run_selected(machine, {.instruction_limit = 16, .profile = &profile,
                                                   .adaptive = {.hot_threshold = 1}});
        fault_is(result, executable ? Cause::breakpoint : Cause::instruction_access,
                 executable ? base + 12 : entry);
        check(machine.cpu.pc == (executable ? base + 12 : entry));
        check(result.retired == (executable ? 7 : 5) && machine.cpu.reg(6) == (executable ? 22 : 11));
        check(machine.cpu.reg(10) == address);
#if defined(__linux__) && defined(__x86_64__)
        if (backend == Backend::native || backend == Backend::adaptive) check(profile.native_invalidations != 0);
#endif
    }
}

void native_mapping_change() {
    for (const auto& [syscall, growth] : {std::pair{214U, false}, {214U, true}, {215U, false},
                                          {216U, false}, {222U, false}, {226U, false}, {0U, false}}) {
        const auto data = syscall == 215 || syscall == 216 ? anonymous_mapping_base : base + 0x8000;
        // Prime the translated LD twice and revisit it after a mapping syscall.
        auto machine = program({
            imm(0x03, 3, 0, 3, 4), branch(0, 12), 0x73,
            jump(0, static_cast<unsigned>(-12)), imm(0x13, 0, 1, 1, 0),
            jump(0, static_cast<unsigned>(-20)),
        });
        auto& process = machine.process.emplace();
        process.dynamic = syscall == 226;
        process.heap_base = data;
        process.program_break = data + (growth ? 4096 : 8192);
        if (syscall == 215 || syscall == 216) {
            check(machine.memory.map(data, 4096, r | w) && machine.memory.map(data + 4096, 4096, r | w));
            process.mappings.emplace(data, 4096);
            process.mappings.emplace(data + 4096, 4096);
            process.next_mapping = data + 8192;
        } else {
            check(machine.memory.map(data, process.program_break - data, r | w));
        }
        machine.cpu.set_reg(4, data);
        machine.cpu.set_reg(10, growth ? data + 8192 : data);
        machine.cpu.set_reg(11, 4096);
        machine.cpu.set_reg(12, syscall == 216 ? 8192 : 0);
        machine.cpu.set_reg(13, syscall == 216 ? 1 : 0x32);
        machine.cpu.set_reg(14, ones);
        machine.cpu.set_reg(17, syscall == 0 ? 222 : syscall);
        if (syscall == 0) {
            machine.cpu.set_reg(10, 0);
            machine.cpu.set_reg(12, 3);
            machine.cpu.set_reg(13, 0x22);
        }
        TranslationProfile profile;
        const auto result = run_selected(machine, {.instruction_limit = 10, .profile = &profile,
                                                   .adaptive = {.hot_threshold = 1}});
        if (syscall == 0 || growth) {
            check(result.stop == Stop::instruction_limit && result.retired == 10);
            if (backend != Backend::interpreter) check(profile.mapping_changes == 1);
            if (growth) {
                std::array<std::uint8_t, 8> tail;
                tail.fill(0xff);
                check(process.program_break == data + 8192 && machine.memory.read(data + 4096, tail));
                check(tail == std::array<std::uint8_t, 8>{});
            }
#if defined(__linux__) && defined(__x86_64__)
            if (backend == Backend::native || backend == Backend::adaptive) {
                check(result.native_memory_retired == 3 && profile.native_invalidations == growth);
            }
#endif
            continue;
        }
        fault_is(result, Cause::load_access, data);
        check(result.retired == 8 && machine.cpu.pc == base);
        if (syscall == 226) {
            check(machine.cpu.reg(10) == 0 && machine.memory.allows(data + 4096, 4096, Access::write));
        }
        if (syscall == 216) check(machine.cpu.reg(10) == data + 8192);
#if defined(__linux__) && defined(__x86_64__)
        if (backend == Backend::native || backend == Backend::adaptive) {
            check(result.native_memory_retired == 2 && profile.native_invalidations == 1);
        }
#endif
    }
}

void dynamic_barriers() {
    auto machine = program({0x73});
    machine.process.emplace().dynamic = true;
    const auto call = [&](std::uint64_t command, std::uint64_t flags = 0) {
        machine.cpu.pc = base;
        machine.cpu.set_reg(17, 283);
        machine.cpu.set_reg(10, command);
        machine.cpu.set_reg(11, flags);
        const auto result = run_selected(machine, {.instruction_limit = 1});
        check(!result.fault && result.retired == 1 && machine.cpu.pc == base + 4);
        return machine.cpu.reg(10);
    };
    check(call(0) == 24 && call(8) == 0ULL - EPERM);
    check(call(16, 1) == 0ULL - EINVAL && call(2) == 0ULL - EINVAL);
    check(call(16) == 0 && call(8) == 0);
}

void adaptive_tiering() {
    constexpr auto data = base + 0x8000;
    const auto fixture = [&] {
        auto machine = program({imm(0x03, 3, 0, 3, 4), jump(0, 4),
                                imm(0x13, 0, 0, 4, 5), jump(0, 0U - 12)});
        check(machine.memory.map(data, 8, r | w) && machine.memory.map(data + 4096, 8, r | w));
        machine.cpu.set_reg(4, data);
        machine.cpu.set_reg(5, data + 4096);
        return machine;
    };
    auto reference = fixture();
    const auto expected = run(reference, {.instruction_limit = 64});
    auto machine = fixture();
    TranslationProfile profile;
    RunOptions options{.instruction_limit = 64, .backend = Backend::adaptive, .profile = &profile,
                       .adaptive = {.hot_threshold = 1}};
    auto actual = run(machine, options);
    check(actual.stop == expected.stop && actual.retired == expected.retired && machine.cpu == reference.cpu);
#if defined(__linux__) && defined(__x86_64__)
    check(profile.compiled_blocks == 2 && profile.guarded_demotions == 1 && actual.native_guard_misses == 3);
#endif
    for (const auto limits : {AdaptiveOptions{.hot_threshold = 128}, AdaptiveOptions{.hot_threshold = 1, .max_compile_attempts = 0},
                              AdaptiveOptions{.hot_threshold = 1, .max_executable_bytes = 1}}) {
        machine = fixture();
        options.adaptive = limits;
        actual = run(machine, options);
        check(actual.native_retired == 0 && actual.retired == expected.retired && machine.cpu == reference.cpu);
        check(profile.executable_bytes == 0 && profile.compile_attempts <= limits.max_compile_attempts);
    }
    machine = fixture();
    options.adaptive = {.hot_threshold = 1, .max_compile_attempts = 1};
    actual = run(machine, options);
    check(profile.compile_attempts == 1 && actual.retired == expected.retired && machine.cpu == reference.cpu);
}

void process_cache_mapping_change() {
    constexpr unsigned alternate = 1024;
    constexpr std::uint64_t data = base + 0x8000;
    constexpr unsigned iterations = 160;
    std::vector<std::uint8_t> text(alternate + 12);
    put(text, 0, 4, imm(0x03, 3, 0, 3, 4)); // LD x3,0(x4)
    put(text, 4, 4, imm(0x13, 0, 0xfff, 1, 1));
    put(text, 8, 4, jump(0, alternate - 8));
    put(text, alternate, 4, branch(1, 0U - alternate));
    put(text, alternate + 4, 4, 0x73); // Protect the heap prefix.
    put(text, alternate + 8, 4, jump(0, 0U - alternate - 8));

    Machine machine;
    machine.cpu.pc = base;
    check(machine.memory.map(base, text.size(), x, text) && machine.memory.map(data, 8192, r | w));
    auto& process = machine.process.emplace();
    process.heap_base = data;
    process.program_break = data + 8192;
    machine.cpu.set_reg(1, iterations);
    machine.cpu.set_reg(4, data);
    machine.cpu.set_reg(10, data);
    machine.cpu.set_reg(11, 4096);
    machine.cpu.set_reg(13, 0x32);
    machine.cpu.set_reg(14, ones);
    machine.cpu.set_reg(17, 222);

    // These blocks replace one another in the small cache until promotion.
    const auto result = run_selected(machine, {.instruction_limit = iterations * 4 + 3});
    fault_is(result, Cause::load_access, data);
    check(result.retired == iterations * 4 + 2 && machine.cpu.pc == base);
#if defined(__linux__) && defined(__x86_64__)
    if (backend == Backend::native) check(result.native_memory_retired == iterations);
#endif
}

void compressed_instructions() {
    Machine machine;
    machine.profile = GuestProfile::rv64imc;
    machine.cpu.pc = base;
    // C.NOP, ADDI x6,x0,7 at a halfword boundary, then C.EBREAK.
    constexpr std::array<std::uint8_t, 8> mixed{1, 0, 0x13, 0x03, 0x70, 0, 2, 0x90};
    check(machine.memory.map(base, mixed.size(), x, mixed));
    const auto result = run_selected(machine);
    fault_is(result, Cause::breakpoint, base + 6);
    check(result.retired == 2 && machine.cpu.pc == base + 6 && machine.cpu.reg(6) == 7);

    Machine split;
    split.profile = GuestProfile::rv64imc;
    split.cpu.pc = base + 2;
    check(split.memory.map(base + 2, 2, x, std::span(mixed).subspan(2, 2)));
    check(split.memory.map(base + 4, 2, r, std::span(mixed).subspan(4, 2)));
    fault_is(run_selected(split), Cause::instruction_access, base + 4);
    check(split.cpu.pc == base + 2 && split.cpu.reg(6) == 0);

    for (const auto reserved : std::array<std::uint16_t, 5>{0x0000, 0x8002, 0x2001, 0x6002, 0x6181}) {
        check(!rv64::decode_compressed(reserved));
    }

    auto bytes = elf_fixture();
    put(bytes, 48, 4, 1); // EF_RISCV_RVC
    put(bytes, 24, 8, base + 2);
    put(bytes, 128, 4, 0x00010001); // Entry ends in a complete C.NOP parcel.
    auto image = load_elf(bytes);
    auto* loaded = std::get_if<Machine>(&image);
    check(loaded && loaded->profile == GuestProfile::rv64imc && loaded->cpu.pc == base + 2);
    check(run_selected(*loaded, {.instruction_limit = 1}).retired == 1);
    put(bytes, 130, 2, 0x0013); // Beginning of a 32-bit instruction lacks file bytes.
    check(std::holds_alternative<LoadError>(load_elf(bytes)));
}

void aarch64_memory_boundaries() {
    constexpr std::uint64_t address = 0x30000;
    // ADD SP,SP,#8 keeps LDR naturally aligned but violates the SP policy.
    auto stack = program({0x910023ff, 0xf94003e0});
    stack.profile = GuestProfile::aarch64;
    check(stack.memory.map(address, 16, r));
    stack.cpu.set_reg(32, address);
    stack.cpu.set_reg(1, 47);
    const auto result = run_selected(stack, {.instruction_limit = 2});
    fault_is(result, Cause::load_misaligned, address + 8);
    check(result.retired == 1 && stack.cpu.pc == base + 4 && stack.cpu.reg(1) == 47);
#if defined(__linux__) && defined(__x86_64__)
    if (backend == Backend::native) {
        check(result.native_retired == 1 && result.native_memory_retired == 0 &&
              result.native_guard_misses == 1);
    }
#endif

    // STP X0,X1,[SP,#-16]! can store the first element before the second faults.
    auto pair = program({0xa9bf07e0});
    pair.profile = GuestProfile::aarch64;
    check(pair.memory.map(address, 8, r | w) && pair.memory.map(address + 8, 8, r));
    pair.cpu.set_reg(32, address + 16);
    pair.cpu.set_reg(1, 99);
    pair.cpu.set_reg(2, 42);
    const auto denied = run_selected(pair, {.instruction_limit = 1});
    fault_is(denied, Cause::store_access, address + 8);
    std::array<std::uint8_t, 8> bytes{};
    check(denied.retired == 0 && pair.cpu.pc == base && pair.cpu.reg(32) == address + 16 &&
          pair.memory.read(address, bytes) && little_endian(bytes) == 99);

    // A load fault must preserve both destinations and the original SP.
    auto load = program({0xa8c107e0}); // LDP X0,X1,[SP],#16
    load.profile = GuestProfile::aarch64;
    check(load.memory.map(address, 8, r) && load.memory.map(address + 8, 8, w));
    load.cpu.set_reg(32, address);
    load.cpu.set_reg(1, 99);
    load.cpu.set_reg(2, 42);
    const auto failed = run_selected(load, {.instruction_limit = 1});
    fault_is(failed, Cause::load_access, address + 8);
    check(failed.retired == 0 && load.cpu.pc == base && load.cpu.reg(32) == address &&
          load.cpu.reg(1) == 99 && load.cpu.reg(2) == 42);

    auto unaligned = program({0xf9400020}); // LDR X0,[X1]
    unaligned.profile = GuestProfile::aarch64;
    constexpr std::array<std::uint8_t, 9> data{0xff, 1, 2, 3, 4, 5, 6, 7, 8};
    check(unaligned.memory.map(address, data.size(), r, data));
    unaligned.cpu.set_reg(2, address + 1);
    fault_is(run_selected(unaligned, {.instruction_limit = 1}), Cause::load_misaligned, address + 1);
    check(unaligned.cpu.pc == base);
    unaligned.process.emplace();
    const auto aligned_policy = run_selected(unaligned, {.instruction_limit = 1});
    check(aligned_policy.retired == 1 && unaligned.cpu.reg(1) == 0x0807060504030201ULL);

    auto vector = program({0xacc107e0}); // LDP Q0,Q1,[SP],#32
    vector.profile = GuestProfile::aarch64;
    check(vector.memory.map(address, 16, r) && vector.memory.map(address + 16, 16, w));
    vector.cpu.set_reg(32, address);
    vector.cpu.vectors[0].fill(5);
    vector.cpu.vectors[1].fill(7);
    const auto before = vector.cpu;
    const auto vector_fault = run_selected(vector, {.instruction_limit = 1});
    fault_is(vector_fault, Cause::load_access, address + 16);
    check(vector_fault.retired == 0 && vector.cpu == before);
}

void shared_cache_profiles() {
    // Both fixtures begin at the same PC while using different frontend words.
    auto riscv = program({imm(0x13, 0, 7, 1, 0)});
    auto arm = program({0xd2800460}); // movz x0,#35; A64 x0 occupies slot 1.
    arm.profile = GuestProfile::aarch64;
    check(run_selected(riscv, {.instruction_limit = 1}).retired == 1);
    check(run_selected(arm, {.instruction_limit = 1}).retired == 1);
    check(riscv.cpu.reg(1) == 7 && arm.cpu.reg(1) == 35);
    arm.cpu.pc = base;
    arm.cpu.set_reg(1, 99);
    check(run_selected(arm, {.instruction_limit = 1}).retired == 1 && arm.cpu.reg(1) == 35);
}

void properties() {
    std::mt19937_64 random(0x0058454e41524348ULL);
    const auto valid = elf_fixture();
    for (unsigned i = 0; i < 50'000; ++i) {
        const auto word = static_cast<std::uint32_t>(random());
        const auto operation = rv64::decode(word);
        if ((word & 3U) != 3U || (word & 0x1fU) == 0x1fU) check(!operation);
        if (operation && (word & 0x7fU) == 0x13 && ((word >> 12) & 7) == 0) {
            const auto lhs = random();
            const auto encoded = static_cast<int>(word >> 20);
            const auto immediate = encoded >= 2048 ? encoded - 4096 : encoded;
            const auto result = lhs + static_cast<std::uint64_t>(immediate);
            const auto rd = (word >> 7) & 31U;
            const auto rs = (word >> 15) & 31U;
            auto machine = program({word});
            if (rs) machine.cpu.set_reg(static_cast<std::uint8_t>(rs), lhs);
            check(run_selected(machine, {.instruction_limit = 1}).retired == 1);
            const auto expected = rs ? result : static_cast<std::uint64_t>(immediate);
            check(machine.cpu.reg(static_cast<std::uint8_t>(rd)) == (rd ? expected : 0));
        }
    }
    for (unsigned i = 0; i < 5'000; ++i) {
        auto bytes = valid;
        // Bound mapped bytes during mutations while retaining arbitrary header/ELF behavior.
        const auto offset = static_cast<std::size_t>(random() % bytes.size());
        if (offset >= 104 && offset < 112) bytes[offset] = 0;
        else bytes[offset] = static_cast<std::uint8_t>(random());
        bytes.resize(static_cast<std::size_t>(random() % (valid.size() + 1)));
        auto image = load_elf(bytes);
        if (auto* loaded = std::get_if<Machine>(&image)) {
            std::array<std::uint8_t, 4> code{};
            check(loaded->cpu.pc % 4 == 0 && loaded->memory.fetch(loaded->cpu.pc, code));
        }
    }
}

}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "blocks") backend = Backend::blocks;
    else if (argc == 2 && std::string_view(argv[1]) == "native") backend = Backend::native;
    else if (argc == 2 && std::string_view(argv[1]) == "adaptive") backend = Backend::adaptive;
    else if (argc != 1) return 2;
    arithmetic();
    multiplication_division();
    memory();
    native_memory_guards();
    control_flow();
    faults_and_limits();
    executable_validation();
    process_startup();
    process_program_headers();
    static_tls_headers();
    process_syscalls(GuestProfile::rv64im, 0x73);
    process_syscalls(GuestProfile::aarch64, 0xd4000001);
    native_mapping_change();
    if (backend == Backend::adaptive) adaptive_tiering();
    process_cache_mapping_change();
    reservation_boundaries();
    mapped_region_edits();
    dynamic_code_replacement();
    dynamic_barriers();
    compressed_instructions();
    shared_cache_profiles();
    aarch64_memory_boundaries();
    properties();
    constexpr std::array names{"Interpreter: ", "Blocks: ", "Native: ", "Adaptive: "};
    std::cout << names[static_cast<std::size_t>(backend)] << checks << " assertions passed, including 50,000 decoder and 5,000 ELF mutation inputs\n";
}
