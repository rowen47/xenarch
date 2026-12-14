#include "xenarch/elf.hpp"

#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>
#include <utility>

namespace {

bool number(std::string_view text, std::uint64_t& value) {
    const auto end = text.data() + text.size();
    const auto [ptr, error] = std::from_chars(text.data(), end, value);
    return error == std::errc{} && ptr == end;
}

void usage(std::ostream& output) {
    output << "Usage: xenarch [--backend interpreter|blocks|native|adaptive] [--trace] [--stats] [--profile]\n"
              "               [--hot-threshold N]\n"
              "               [--max-instructions N] [--max-output N]\n"
              "               [--linux [--env NAME=VALUE] [--file GUEST HOST]] ELF [ARG ...]\n";
}

std::optional<std::vector<std::uint8_t>> read_file(const char* path, std::size_t limit) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return {};
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > limit) return {};
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    std::ifstream input(path, std::ios::binary);
    if (!input || (size != 0 && !input.read(reinterpret_cast<char*>(bytes.data()),
                                             static_cast<std::streamsize>(size)))) return {};
    return bytes;
}

int main_run(int argc, char** argv) {
    xenarch::RunOptions options;
    xenarch::TranslationProfile profile;
    const char* image_path = nullptr;
    bool stats = false;
    bool positional = false;
    bool linux_process = false;
    xenarch::ProcessConfig process;
    std::vector<std::pair<const char*, const char*>> inputs;
    for (int index = 1; index < argc; ++index) {
        const std::string_view arg(argv[index]);
        if (image_path && linux_process) {
            process.arguments.emplace_back(arg);
            continue;
        }
        if (!positional && arg == "--help") {
            usage(std::cout);
            return 0;
        }
        if (!positional && arg == "--") {
            positional = true;
        } else if (!positional && arg == "--linux") {
            linux_process = true;
        } else if (!positional && arg == "--env") {
            if (++index == argc) {
                usage(std::cerr);
                return 125;
            }
            process.environment.emplace_back(argv[index]);
        } else if (!positional && arg == "--file") {
            if (argc - index < 3 || inputs.size() == xenarch::max_guest_files) {
                usage(std::cerr);
                return 125;
            }
            inputs.emplace_back(argv[index + 1], argv[index + 2]);
            index += 2;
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
            else if (backend == "adaptive") options.backend = xenarch::Backend::adaptive;
            else {
                usage(std::cerr);
                return 125;
            }
        } else if (!positional && arg == "--stats") {
            stats = true;
        } else if (!positional && arg == "--profile") {
            options.profile = &profile;
            stats = true;
        } else if (!positional && (arg == "--max-instructions" || arg == "--max-output" || arg == "--hot-threshold")) {
            std::uint64_t value{};
            if (++index == argc || !number(argv[index], value) ||
                (arg == "--max-output" && value > xenarch::default_output_limit) ||
                (arg == "--hot-threshold" && (value == 0 || value > 0xffffffffU))) {
                usage(std::cerr);
                return 125;
            }
            if (arg == "--max-instructions") options.instruction_limit = value;
            else if (arg == "--max-output") options.output_limit = static_cast<std::size_t>(value);
            else options.adaptive.hot_threshold = static_cast<std::uint32_t>(value);
        } else if (!image_path && (positional || !arg.starts_with('-'))) {
            image_path = argv[index];
            if (linux_process) process.arguments.push_back(std::filesystem::path(image_path).filename().string());
        } else {
            usage(std::cerr);
            return 125;
        }
    }
    if (!image_path || (!linux_process && (!process.environment.empty() || !inputs.empty())) ||
        (linux_process && process.arguments.empty())) {
        usage(std::cerr);
        return 125;
    }

    const auto file = read_file(image_path, xenarch::max_image_size);
    if (!file) {
        std::cerr << "xenarch: cannot read regular ELF input within size cap\n";
        return 125;
    }

    std::size_t input_remaining = xenarch::max_guest_file_bytes;
    for (const auto& [name, path] : inputs) {
        auto bytes = read_file(path, input_remaining);
        if (!bytes) {
            std::cerr << "xenarch: cannot read regular guest input within size cap\n";
            return 125;
        }
        input_remaining -= bytes->size();
        process.files.push_back({name, std::move(*bytes)});
    }

    auto image = linux_process ? xenarch::load_elf(*file, std::move(process)) : xenarch::load_elf(*file);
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
        if (options.backend == xenarch::Backend::native || options.backend == xenarch::Backend::adaptive) {
            std::cerr << "native-retired=" << result.native_retired << '\n'
                      << "native-memory-retired=" << result.native_memory_retired << '\n'
                      << "native-guard-misses=" << result.native_guard_misses << '\n';
        }
    }
    if (options.profile) {
        std::cerr << "cache-hits=" << profile.cache_hits << '\n'
                  << "cache-misses=" << profile.cache_misses << '\n'
                  << "cache-replacements=" << profile.cache_replacements << '\n'
                  << "mapping-changes=" << profile.mapping_changes << '\n'
                  << "native-invalidations=" << profile.native_invalidations << '\n'
                  << "native-entries=" << profile.native_entries << '\n'
                  << "portable-entries=" << profile.portable_entries << '\n'
                  << "compile-attempts=" << profile.compile_attempts << '\n'
                  << "compiled-blocks=" << profile.compiled_blocks << '\n'
                  << "compile-ns=" << profile.compile_ns << '\n'
                  << "allocation-ns=" << profile.allocation_ns << '\n'
                  << "code-bytes=" << profile.code_bytes << '\n'
                  << "executable-bytes=" << profile.executable_bytes << '\n'
                  << "emitted-register-loads=" << profile.register_loads << '\n'
                  << "emitted-register-stores=" << profile.register_stores << '\n'
                  << "native-samples=" << profile.native_samples << '\n'
                  << "native-sample-ns=" << profile.native_sample_ns << '\n'
                  << "guarded-demotions=" << profile.guarded_demotions << '\n';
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
