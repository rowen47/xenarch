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
    std::uint32_t memory_mask{};

    // Execute the prefix until it completes or a memory guard requests fallback.
    std::size_t execute(Cpu& cpu) const;
    static NativeCode compile(std::span<const FetchResult> block, Machine& machine,
                              std::uint64_t pc);
};

}
