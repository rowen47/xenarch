#pragma once

#include "xenarch/ir.hpp"

namespace xenarch::aarch64 {

/// A64 x0..x30 are slots 1..31. Encoding 31 selects SP or the zero slot.
constexpr ir::Reg reg(unsigned index, bool sp_allowed = false) {
    return {static_cast<std::uint8_t>(index == 31 && !sp_allowed ? 0 : index + 1)};
}
std::optional<ir::Operation> decode(std::uint32_t word);

}
