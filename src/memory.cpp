#include "xenarch/memory.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <utility>

namespace xenarch {

bool Memory::map(std::uint64_t base, std::uint64_t size, unsigned permissions,
                 std::span<const std::uint8_t> initial) {
    if (size == 0 || size > capacity_ - used_ || initial.size() > size ||
        size > std::numeric_limits<std::uint64_t>::max() - base ||
        permissions > 7 || (permissions & 6U) == 6U) {
        return false;
    }
    const auto next = regions_.lower_bound(base);
    if (next != regions_.end() && size > next->first - base) {
        return false;
    }
    if (next != regions_.begin()) {
        const auto prior = std::prev(next);
        if (base - prior->first < prior->second.bytes.size()) {
            return false;
        }
    }
    Region region{std::vector<std::uint8_t>(static_cast<std::size_t>(size)), permissions, 0, mapping_generation_ + 1};
    std::ranges::copy(initial, region.bytes.begin());
    regions_.emplace_hint(next, base, std::move(region));
    used_ += static_cast<std::size_t>(size);
    ++mapping_generation_;
    if ((permissions & static_cast<unsigned>(Access::execute)) != 0) ++executable_generation_;
    clear_reservation();
    return true;
}

bool Memory::resize_data(std::uint64_t base, std::uint64_t size) {
    return remap_data(base, base, size);
}

bool Memory::remap_data(std::uint64_t base, std::uint64_t destination, std::uint64_t size) {
    const auto region = regions_.find(base);
    if (region == regions_.end() || (size == 0 && base != destination) ||
        (region->second.permissions & static_cast<unsigned>(Access::execute)) != 0) {
        return false;
    }
    const auto prior_size = region->second.bytes.size();
    if (base == destination && size == prior_size) return true;
    if (size > capacity_ - (used_ - prior_size) ||
        size > std::numeric_limits<std::uint64_t>::max() - destination) {
        return false;
    }
    const auto next = base == destination ? std::next(region) : regions_.lower_bound(destination);
    if (next != regions_.end() && size > next->first - destination) return false;
    if (destination != base && next != regions_.begin()) {
        const auto prior = std::prev(next);
        if (destination - prior->first < prior->second.bytes.size()) return false;
    }

    if (size == 0) {
        regions_.erase(region);
    } else {
        region->second.bytes.resize(static_cast<std::size_t>(size));
        region->second.guard_prefix = std::min<std::size_t>(region->second.guard_prefix, size);
        region->second.version = mapping_generation_ + 1;
        if (base != destination) {
            auto moved = regions_.extract(region);
            moved.key() = destination;
            regions_.insert(std::move(moved));
        }
    }
    used_ = used_ - prior_size + static_cast<std::size_t>(size);
    ++mapping_generation_;
    clear_reservation();
    return true;
}

bool Memory::guard_data_prefix(std::uint64_t base, std::uint64_t size) {
    const auto region = regions_.find(base);
    if (region == regions_.end() || size == 0 || size > region->second.bytes.size() ||
        (region->second.permissions & static_cast<unsigned>(Access::execute)) != 0) return false;
    auto& data = region->second;
    const auto prefix = static_cast<std::size_t>(size);
    if (prefix < data.guard_prefix) return false;
    if (prefix == data.guard_prefix) return true;
    std::ranges::fill(std::span(data.bytes).first(prefix), std::uint8_t{});
    data.guard_prefix = prefix;
    data.version = mapping_generation_ + 1;
    ++mapping_generation_;
    clear_reservation();
    return true;
}

bool Memory::protect(std::uint64_t base, std::uint64_t size, unsigned permissions) {
    return edit(base, size, Edit::protect, permissions);
}

bool Memory::unmap(std::uint64_t base, std::uint64_t size) {
    return edit(base, size, Edit::unmap, 0);
}

bool Memory::replace(std::uint64_t base, std::uint64_t size, unsigned permissions,
                     std::span<const std::uint8_t> initial) {
    return edit(base, size, Edit::replace, permissions, initial);
}

bool Memory::edit(std::uint64_t base, std::uint64_t size, Edit kind, unsigned permissions,
                  std::span<const std::uint8_t> initial) {
    if (size == 0 || size > std::numeric_limits<std::uint64_t>::max() - base ||
        permissions > 7 || (permissions & 6U) == 6U || initial.size() > size) return false;
    const auto end = base + size;
    auto first = regions_.upper_bound(base);
    if (first == regions_.begin()) return false;
    --first;
    if (base - first->first >= first->second.bytes.size()) return false;
    auto last = first;
    auto cursor = base;
    constexpr auto execute = static_cast<unsigned>(Access::execute);
    bool executable = (permissions & execute) != 0;
    while (cursor < end) {
        if (last == regions_.end() || last->first > cursor) return false;
        executable |= (last->second.permissions & execute) != 0;
        cursor = last->first + last->second.bytes.size();
        ++last;
    }

    // Allocate all replacement nodes before changing the live address space.
    std::map<std::uint64_t, Region> prepared;
    const auto version = mapping_generation_ + 1;
    for (auto region = first; region != last; ++region) {
        const auto start = region->first;
        const auto stop = start + region->second.bytes.size();
        const auto slice = [&](std::uint64_t from, std::uint64_t to, unsigned access) {
            if (from == to) return;
            const auto offset = static_cast<std::size_t>(from - start);
            const auto count = static_cast<std::size_t>(to - from);
            const auto bytes = std::span(region->second.bytes).subspan(offset, count);
            const auto guard = region->second.guard_prefix;
            const auto prefix = guard > offset ? std::min(count, guard - offset) : 0;
            prepared.emplace(from, Region{{bytes.begin(), bytes.end()}, access, prefix, version});
        };
        const auto left = std::max(start, base);
        const auto right = std::min(stop, end);
        slice(start, left, region->second.permissions);
        if (kind == Edit::protect) slice(left, right, permissions);
        slice(right, stop, region->second.permissions);
    }
    if (kind == Edit::replace) {
        Region replacement{std::vector<std::uint8_t>(static_cast<std::size_t>(size)), permissions, 0, version};
        std::ranges::copy(initial, replacement.bytes.begin());
        prepared.emplace(base, std::move(replacement));
    }
    regions_.erase(first, last);
    regions_.merge(prepared);
    if (kind == Edit::unmap) used_ -= static_cast<std::size_t>(size);
    ++mapping_generation_;
    if (executable) ++executable_generation_;
    clear_reservation();
    return true;
}

bool Memory::allows(std::uint64_t address, std::size_t size, Access access) const {
    if (size > std::numeric_limits<std::uint64_t>::max() - address) {
        return false;
    }
    while (size != 0) {
        auto region = regions_.upper_bound(address);
        if (region == regions_.begin()) {
            return false;
        }
        --region;
        const auto offset = address - region->first;
        if (offset >= region->second.bytes.size() || offset < region->second.guard_prefix ||
            (region->second.permissions & static_cast<unsigned>(access)) == 0) {
            return false;
        }
        const auto chunk = std::min(size, region->second.bytes.size() - offset);
        size -= chunk;
        address += chunk;
    }
    return true;
}

bool Memory::copy_out(std::uint64_t address, std::span<std::uint8_t> destination,
                      Access access) const {
    if (!allows(address, destination.size(), access)) {
        return false;
    }
    while (!destination.empty()) {
        const auto region = std::prev(regions_.upper_bound(address));
        const std::span<const std::uint8_t> bytes(region->second.bytes);
        const auto remaining = bytes.subspan(address - region->first);
        const auto chunk = std::min(destination.size(), remaining.size());
        std::ranges::copy(remaining.first(chunk), destination.begin());
        destination = destination.subspan(chunk);
        address += chunk;
    }
    return true;
}

bool Memory::read(std::uint64_t address, std::span<std::uint8_t> destination) const {
    return copy_out(address, destination, Access::read);
}

bool Memory::fetch(std::uint64_t address, std::span<std::uint8_t> destination) const {
    return copy_out(address, destination, Access::execute);
}

bool Memory::write(std::uint64_t address, std::span<const std::uint8_t> source) {
    if (!allows(address, source.size(), Access::write)) {
        return false;
    }
    if (has_reservation() && !source.empty() && address < reservation_.address + reservation_.width &&
        reservation_.address < address + source.size()) clear_reservation();
    while (!source.empty()) {
        auto region = std::prev(regions_.upper_bound(address));
        const std::span<std::uint8_t> bytes(region->second.bytes);
        const auto remaining = bytes.subspan(address - region->first);
        const auto chunk = std::min(source.size(), remaining.size());
        std::ranges::copy(source.first(chunk), remaining.begin());
        source = source.subspan(chunk);
        address += chunk;
    }
    return true;
}

}
