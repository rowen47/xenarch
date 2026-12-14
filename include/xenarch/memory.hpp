#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace xenarch {

namespace detail { struct NativeCode; }

enum class Access : unsigned { read = 1, write = 2, execute = 4 };

/// Disjoint, zero-filled regions. Multi-region accesses require permission over
/// the entire range. Failed reads and writes leave the destination untouched.
class Memory {
public:
    static constexpr std::size_t default_capacity = 64U * 1024U * 1024U;

    Memory() = default;
    explicit Memory(std::size_t capacity) : capacity_(capacity) {}

    bool map(std::uint64_t base, std::uint64_t size, unsigned permissions,
             std::span<const std::uint8_t> initial = {});
    /// Resize or remove an existing data region by its exact base address.
    bool resize_data(std::uint64_t base, std::uint64_t size);
    /// Move a data region to a disjoint base, preserving its contents and permissions.
    /// Growth zero-fills the tail. A rejected move leaves the original region intact.
    bool remap_data(std::uint64_t base, std::uint64_t destination, std::uint64_t size);
    /// Replace an existing data prefix with zeroed, inaccessible bytes.
    bool guard_data_prefix(std::uint64_t base, std::uint64_t size);
    /// Change permissions, remove, or replace a fully mapped range. Changes
    /// may split regions. Replacement bytes are copied and the tail is zeroed.
    bool protect(std::uint64_t base, std::uint64_t size, unsigned permissions);
    bool unmap(std::uint64_t base, std::uint64_t size);
    bool replace(std::uint64_t base, std::uint64_t size, unsigned permissions,
                 std::span<const std::uint8_t> initial);
    std::uint64_t mapping_generation() const { return mapping_generation_; }
    std::uint64_t executable_generation() const { return executable_generation_; }
    bool allows(std::uint64_t address, std::size_t size, Access access) const;
    bool read(std::uint64_t address, std::span<std::uint8_t> destination) const;
    bool write(std::uint64_t address, std::span<const std::uint8_t> source);
    bool fetch(std::uint64_t address, std::span<std::uint8_t> destination) const;
    /// Single-guest-thread reservation over one checked memory operand.
    void reserve(std::uint64_t address, unsigned width) { reservation_ = {address, width}; }
    bool has_reservation() const { return reservation_.width != 0; }
    void clear_reservation() { reservation_.width = 0; }
    bool matches_reservation(std::uint64_t address, unsigned width) const {
        return reservation_.width == width && reservation_.address == address;
    }

private:
    friend struct detail::NativeCode;
    struct Region {
        std::vector<std::uint8_t> bytes;
        unsigned permissions;
        std::size_t guard_prefix{};
        std::uint64_t version{};
    };
    std::map<std::uint64_t, Region> regions_;
    std::size_t capacity_{default_capacity};
    std::size_t used_{};
    std::uint64_t mapping_generation_{};
    std::uint64_t executable_generation_{};
    enum class Edit { protect, unmap, replace };
    bool edit(std::uint64_t base, std::uint64_t size, Edit kind, unsigned permissions,
              std::span<const std::uint8_t> initial = {});
    struct Reservation { std::uint64_t address; unsigned width; };
    Reservation reservation_{};
    bool copy_out(std::uint64_t address, std::span<std::uint8_t> destination,
                  Access access) const;
};

}
