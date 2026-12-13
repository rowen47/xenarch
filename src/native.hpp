#pragma once

#include "execution.hpp"

#include <memory>

namespace xenarch::detail {

struct NativeCode {
    struct Release {
        std::size_t length{};
        void operator()(void* mapping) const noexcept;
    };
    std::unique_ptr<void, Release> mapping{nullptr, Release{0}};
    std::size_t instructions{};

    /// Execute a verified nonfaulting prefix and materialize its successor PC.
    void execute(Cpu& cpu) const;
};

NativeCode compile_native(std::span<const FetchResult> block, std::uint64_t pc);

}
