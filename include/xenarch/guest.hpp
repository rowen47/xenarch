#pragma once

#include "xenarch/ir.hpp"

namespace xenarch {

enum class GuestArchitecture { riscv64, aarch64 };
enum class GuestProfile { rv64im, rv64imc, aarch64 };

struct LinuxRegisters {
    std::uint8_t stack_pointer, syscall_number, result, arg1, arg2, arg3, arg4, arg5;
};

/// Frontend and ABI metadata for an immutable execution profile.
struct GuestFrontend {
    GuestArchitecture architecture;
    std::uint8_t instruction_alignment;
    LinuxRegisters linux_registers;
    std::optional<ir::Operation> (*decode_word)(std::uint32_t);
    std::optional<ir::Operation> (*decode_parcel)(std::uint16_t);
};

const GuestFrontend& frontend(GuestProfile profile);

}
