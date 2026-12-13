#pragma once

#include "xenarch/ir.hpp"

namespace xenarch::detail {

// Scalar IEEE binary32/binary64 arithmetic for the default guest FP control
// profile. Inputs and results are bit patterns and status flags accumulate.
std::uint64_t binary_float(std::uint64_t left, std::uint64_t right, const ir::FpBinary& op, std::uint32_t& fpsr);
std::uint64_t unary_float(std::uint64_t value, const ir::FpUnary& op, std::uint32_t& fpsr);
std::uint64_t integer_to_float(std::uint64_t value, const ir::FpFromInteger& op, std::uint32_t& fpsr);
std::uint64_t float_to_integer(std::uint64_t value, const ir::FpToInteger& op, std::uint32_t& fpsr);
std::uint64_t fused_float(std::uint64_t left, std::uint64_t right, std::uint64_t addend,
                          const ir::FpFused& op, std::uint32_t& fpsr);

}
