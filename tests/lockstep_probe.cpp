// A test-only adapter from Xenarch's public execution API to JSON Lines.
#include "xenarch/elf.hpp"

#include <charconv>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string_view>

namespace {

void hex_bytes(std::span<const std::uint8_t> bytes) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::cout << '"';
    for (const auto byte : bytes) std::cout << digits[byte >> 4] << digits[byte & 15];
    std::cout << '"';
}

void state(const xenarch::Machine& machine, std::uint64_t address, std::size_t size) {
    std::vector<std::uint8_t> bytes(size);
    if (!machine.memory.read(address, bytes)) throw std::runtime_error("bad observation region");
    std::cout << "\"pc\":" << machine.cpu.pc << ",\"registers\":[";
    const bool arm = machine.profile == xenarch::GuestProfile::aarch64;
    for (std::uint8_t index = 0; index < xenarch::Cpu::register_count; ++index) {
        if (index != 0) std::cout << ',';
        std::cout << machine.cpu.reg(static_cast<std::uint8_t>(index + arm));
    }
    std::cout << ']';
    if (arm) std::cout << ",\"nzcv\":" << unsigned{machine.cpu.nzcv};
    std::cout << ",\"memory\":";
    hex_bytes(bytes);
}

std::uint64_t number(std::string_view input) {
    std::uint64_t value{};
    const auto end = input.data() + input.size();
    const auto [ptr, error] = std::from_chars(input.data(), end, value);
    if (error != std::errc{} || ptr != end) throw std::runtime_error("invalid probe argument");
    return value;
}

void outcome(const xenarch::Machine& machine, std::uint64_t address, std::size_t size,
             const xenarch::RunResult& result) {
    std::cout << '{';
    state(machine, address, size);
    std::cout << ",\"retired\":" << result.retired
              << ",\"native_memory_retired\":" << result.native_memory_retired
              << ",\"native_retired\":" << result.native_retired << ",\"fault\":";
    if (result.fault) {
        std::cout << "{\"cause\":\"" << xenarch::name(result.fault->cause)
                  << "\",\"value\":" << result.fault->value << '}';
    } else {
        std::cout << "null";
    }
    std::cout << ",\"exit\":";
    if (result.stop == xenarch::Stop::exited) std::cout << unsigned{result.exit_status};
    else std::cout << "null";
    std::cout << ",\"output\":[";
    bool first = true;
    for (const auto& output : result.output) {
        if (!first) std::cout << ',';
        first = false;
        std::cout << '[' << output.descriptor << ',';
        hex_bytes(output.bytes);
        std::cout << ']';
    }
    std::cout << "]}\n";
}

int probe(int argc, char** argv) {
    if (argc != 6) throw std::runtime_error("usage: lockstep-probe ELF address size steps backend");
    const std::string_view mode(argv[5]);
    xenarch::Backend backend{};
    if (mode == "native" || mode == "native-blocks") backend = xenarch::Backend::native;
    else if (mode == "adaptive-blocks") backend = xenarch::Backend::adaptive;
    else if (mode != "interpreter") throw std::runtime_error("unknown probe backend");
    const auto address = number(argv[2]);
    const auto size = number(argv[3]);
    const auto steps = number(argv[4]);
    if (size > 1024 || steps > 4096) throw std::runtime_error("probe range too large");

    std::ifstream input(argv[1], std::ios::binary);
    if (!input) throw std::runtime_error("cannot open probe fixture");
    const std::vector<std::uint8_t> file{std::istreambuf_iterator<char>(input), {}};
    auto image = xenarch::load_elf(file);
    if (const auto* error = std::get_if<xenarch::LoadError>(&image)) {
        throw std::runtime_error(error->message);
    }
    auto& machine = std::get<xenarch::Machine>(image);
    std::cout << '{';
    state(machine, address, size);
    std::cout << "}\n";

    if (mode == "native-blocks" || mode == "adaptive-blocks") {
        const auto result = xenarch::run(machine, {
            .instruction_limit = steps, .backend = backend,
            .observe_native = [&](const xenarch::Machine& current, const xenarch::NativeBlockExit& exit) {
                std::cout << '{';
                state(current, address, size);
                std::cout << ",\"start_pc\":" << exit.start_pc << ",\"retired\":" << exit.retired
                          << ",\"native_retired\":" << exit.native_retired
                          << ",\"native_memory_retired\":" << exit.native_memory_retired
                          << ",\"guard_miss\":" << (exit.guard_miss ? "true" : "false") << "}\n";
            },
            .adaptive = {.hot_threshold = 2},
        });
        outcome(machine, address, size, result);
        return 0;
    }

    for (std::uint64_t i = 0; i < steps; ++i) {
        const auto result = xenarch::run(machine, {.instruction_limit = 1, .backend = backend});
        outcome(machine, address, size, result);
        if (result.stop != xenarch::Stop::instruction_limit) break;
    }
    return 0;
}

}

int main(int argc, char** argv) {
    try {
        return probe(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
