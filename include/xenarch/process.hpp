#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace xenarch {

struct GuestFile {
    std::string name;
    std::vector<std::uint8_t> bytes;
};

inline constexpr std::size_t max_guest_files = 16;
inline constexpr std::size_t max_guest_file_bytes = 1024U * 1024U;
inline constexpr std::uint64_t guest_page_size = 4096;
inline constexpr std::uint64_t anonymous_mapping_base = 0x0000400000000000ULL;

/// An explicit process configuration. File names identify immutable guest
/// inputs, and the caller supplies all argument and environment strings.
struct ProcessConfig {
    std::vector<std::string> arguments;
    std::vector<std::string> environment;
    std::vector<GuestFile> files;
};

struct LinuxProcess {
    struct Descriptor {
        std::size_t file;
        std::uint64_t offset{};
        bool close_on_exec{};
    };
    std::vector<GuestFile> files;
    std::array<std::optional<Descriptor>, max_guest_files> descriptors{};
    std::array<bool, 3> standard_open{true, true, true};
    std::uint64_t heap_base{};
    std::uint64_t program_break{};
    std::uint64_t next_mapping{anonymous_mapping_base};
    std::map<std::uint64_t, std::uint64_t> mappings;
    bool dynamic{};
    bool private_barrier_registered{};
    std::uint64_t blocked_signals{};
    std::array<std::uint8_t, 32> interrupt_action{};
};

}
