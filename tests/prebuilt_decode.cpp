#include "xenarch/rv64.hpp"

#include <cstdint>
#include <iostream>

int main() {
    std::uint32_t bits{};
    while (std::cin >> std::hex >> bits) {
        const bool supported = (bits & 3U) == 3U
            ? xenarch::rv64::decode(bits).has_value()
            : xenarch::rv64::decode_compressed(static_cast<std::uint16_t>(bits)).has_value();
        std::cout << supported << '\n';
    }
}
