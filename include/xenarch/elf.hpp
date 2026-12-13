#pragma once

#include "xenarch/machine.hpp"

#include <string>
#include <variant>

namespace xenarch {

struct LoadError { std::string message; };
using Image = std::variant<Machine, LoadError>;

inline constexpr std::size_t max_image_size = 16U * 1024U * 1024U;
inline constexpr std::uint64_t stack_top = 0x00007fff00000000ULL;
inline constexpr std::uint64_t stack_size = 64U * 1024U;

/// Load a supported freestanding static ELF image. On failure no machine is exposed.
Image load_elf(std::span<const std::uint8_t> file);

/// Load a static Linux process with the supplied arguments and guest inputs.
Image load_elf(std::span<const std::uint8_t> file, ProcessConfig process);

}
