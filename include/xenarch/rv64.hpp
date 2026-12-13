#pragma once

#include "xenarch/ir.hpp"

#include <optional>

namespace xenarch::rv64 {

/// Lower one aligned RV64IM instruction word. Empty means outside this profile.
std::optional<ir::Operation> decode(std::uint32_t word);

/// Lower one 16-bit RV64C integer instruction. Floating-point and Zc* additions
/// are outside this profile.
std::optional<ir::Operation> decode_compressed(std::uint16_t parcel);

}
