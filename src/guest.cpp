#include "xenarch/guest.hpp"
#include "xenarch/rv64.hpp"

namespace xenarch {

const GuestFrontend& frontend(GuestProfile profile) {
    static constexpr LinuxRegisters riscv{2, 17, 10, 11, 12};
    static constexpr GuestFrontend im{GuestArchitecture::riscv64, 4, riscv, rv64::decode, nullptr};
    static constexpr GuestFrontend imc{GuestArchitecture::riscv64, 2, riscv, rv64::decode, rv64::decode_compressed};
    return profile == GuestProfile::rv64imc ? imc : im;
}

}
