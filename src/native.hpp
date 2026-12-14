#pragma once

#include "execution.hpp"

#include <bit>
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
    unsigned memory_instructions{};
    std::size_t mapped_bytes{};
    struct Dependency { std::uint64_t base, version; };
    std::vector<Dependency> dependencies;

    bool valid_for(const Memory& memory) const {
        for (const auto& dependency : dependencies) {
            const auto region = memory.regions_.find(dependency.base);
            if (region == memory.regions_.end() || region->second.version != dependency.version) return false;
        }
        return true;
    }

    // Execute the prefix until it completes or a memory guard requests fallback.
    std::size_t execute(Cpu& cpu) const {
#if defined(__linux__) && defined(__x86_64__)
        struct Exit { std::uint64_t pc, retired; }; // SysV returns these in RAX, RDX.
        using Entry = Exit (*)(std::uint64_t*, std::uint8_t*);
        const auto entry = std::bit_cast<Entry>(mapping.get());
        const auto exit = entry(cpu.registers_.data(), &cpu.nzcv);
        cpu.pc = exit.pc;
        return static_cast<std::size_t>(exit.retired);
#else
        (void)cpu;
        return 0;
#endif
    }
    static NativeCode compile(std::span<const FetchResult> block, Machine& machine,
                              std::uint64_t pc, TranslationProfile* profile,
                              std::size_t executable_limit);
};

}
