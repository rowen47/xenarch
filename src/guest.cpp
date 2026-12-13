#include "xenarch/guest.hpp"
#include "xenarch/rv64.hpp"
#include "xenarch/aarch64.hpp"

namespace xenarch {

const GuestFrontend& frontend(GuestProfile profile) {
    static constexpr LinuxRegisters riscv{2, 17, 10, 11, 12, 13, 14, 15};
    static constexpr GuestFrontend im{GuestArchitecture::riscv64, 4, riscv, rv64::decode, nullptr};
    static constexpr GuestFrontend imc{GuestArchitecture::riscv64, 2, riscv, rv64::decode, rv64::decode_compressed};
    static constexpr LinuxRegisters arm_linux{32, 9, 1, 2, 3, 4, 5, 6};
    static constexpr GuestFrontend arm{GuestArchitecture::aarch64, 4, arm_linux, aarch64::decode, nullptr};
    switch (profile) {
    case GuestProfile::rv64imc: return imc;
    case GuestProfile::aarch64: return arm;
    default: return im;
    }
}

}
