#include "xenarch/elf.hpp"

#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>

namespace {

bool number(std::string_view text, std::uint64_t& value) {
    const auto end = text.data() + text.size();
    const auto [ptr, error] = std::from_chars(text.data(), end, value);
    return error == std::errc{} && ptr == end;
}

void usage(std::ostream& output) {
    output << "Usage: xenarch [--backend interpreter|blocks|native] [--trace] [--stats] [--max-instructions N] "
              "[--max-output N] ELF\n";
}

int main_run(int argc, char** argv) {
    xenarch::RunOptions options;
    const char* image_path = nullptr;
    bool stats = false;
    bool positional = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view arg(argv[index]);
        if (!positional && arg == "--help") {
            usage(std::cout);
            return 0;
        }
        if (!positional && arg == "--") {
            positional = true;
        } else if (!positional && arg == "--trace") {
            options.trace = &std::cerr;
        } else if (!positional && arg == "--backend") {
            if (++index == argc) {
                usage(std::cerr);
                return 125;
            }
            const std::string_view backend(argv[index]);
            if (backend == "blocks") options.backend = xenarch::Backend::blocks;
            else if (backend == "interpreter") options.backend = xenarch::Backend::interpreter;
            else if (backend == "native") options.backend = xenarch::Backend::native;
            else {
                usage(std::cerr);
                return 125;
            }
        } else if (!positional && arg == "--stats") {
            stats = true;
        } else if (!positional && (arg == "--max-instructions" || arg == "--max-output")) {
            std::uint64_t value{};
            if (++index == argc || !number(argv[index], value) ||
                (arg == "--max-output" && value > xenarch::default_output_limit)) {
                usage(std::cerr);
                return 125;
            }
            if (arg == "--max-instructions") options.instruction_limit = value;
            else options.output_limit = static_cast<std::size_t>(value);
        } else if (!image_path && (positional || !arg.starts_with('-'))) {
            image_path = argv[index];
        } else {
            usage(std::cerr);
            return 125;
        }
    }
    if (!image_path) {
        usage(std::cerr);
        return 125;
    }

    std::error_code error;
    if (!std::filesystem::is_regular_file(image_path, error)) {
        std::cerr << "xenarch: expected a regular ELF input file\n";
        return 125;
    }
    const auto size = std::filesystem::file_size(image_path, error);
    if (error || size > xenarch::max_image_size) {
        std::cerr << "xenarch: cannot read file size or input exceeds image cap\n";
        return 125;
    }
    std::vector<std::uint8_t> file(static_cast<std::size_t>(size));
    std::ifstream input(image_path, std::ios::binary);
    if (!input || (size != 0 && !input.read(reinterpret_cast<char*>(file.data()),
                                             static_cast<std::streamsize>(size)))) {
        std::cerr << "xenarch: cannot read ELF input\n";
        return 125;
    }

    auto image = xenarch::load_elf(file);
    if (const auto* load_error = std::get_if<xenarch::LoadError>(&image)) {
        std::cerr << "xenarch: " << load_error->message << '\n';
        return 125;
    }
    auto& machine = std::get<xenarch::Machine>(image);
    const auto result = xenarch::run(machine, options);
    for (const auto& output : result.output) {
        auto& stream = output.descriptor == 1 ? std::cout : std::cerr;
        stream.write(reinterpret_cast<const char*>(output.bytes.data()),
                     static_cast<std::streamsize>(output.bytes.size()));
        stream.flush();
        if (!stream) {
            std::cerr << "xenarch: host output failed\n";
            return 125;
        }
    }
    if (stats) {
        std::cerr << "retired=" << result.retired << '\n';
        if (options.backend == xenarch::Backend::native) {
            std::cerr << "native-retired=" << result.native_retired << '\n'
                      << "native-memory-retired=" << result.native_memory_retired << '\n'
                      << "native-guard-misses=" << result.native_guard_misses << '\n';
        }
    }
    switch (result.stop) {
    case xenarch::Stop::exited: return result.exit_status;
    case xenarch::Stop::fault:
        std::cerr << "xenarch: " << xenarch::name(result.fault->cause)
                  << " pc=0x" << std::hex << machine.cpu.pc
                  << " value=0x" << result.fault->value << '\n';
        return 125;
    case xenarch::Stop::instruction_limit:
        std::cerr << "xenarch: instruction limit reached at pc=0x" << std::hex
                  << machine.cpu.pc << '\n';
        return 124;
    }
    return 125;
}

}

int main(int argc, char** argv) {
    try {
        return main_run(argc, argv);
    } catch (const std::exception& exception) {
        std::cerr << "xenarch: host error: " << exception.what() << '\n';
        return 125;
    }
}
