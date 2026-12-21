#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <span>

namespace av_flipper {

enum class GekkoL2CacheError {
    invalid_mapping,
    invalid_width,
    unaligned_sector,
    out_of_range,
    unsupported_control,
    invalid_transition,
};

enum class GekkoL2Maintenance { store, flush, invalidate };

// Serial, write-back unified L2 for canonical physical MEM1 offsets. The
// caller supplies instruction-side fills, privilege checks and bus ordering.
// Other bus masters, ECC errors, write-through/test modes and pipeline timing
// require a separate implementation.
class GekkoL2Cache {
public:
    static constexpr std::size_t mem1_size = 24 * 1024 * 1024;
    static constexpr std::size_t sector_size = 32;
    static constexpr std::size_t set_count = 2048;
    static constexpr std::uint32_t l2e = 0x80000000;
    static constexpr std::uint32_t l2i = 0x00200000;
    static constexpr std::uint32_t l2ip = 0x00000001;
    // IBM Gekko manual §9.1.4 specifies approximately 32K core cycles.
    static constexpr std::uint32_t invalidate_cycles = 32768;

    explicit GekkoL2Cache(std::span<std::uint8_t> mem1) noexcept : mem1_(mem1) {}
    GekkoL2Cache(const GekkoL2Cache&) = delete;
    GekkoL2Cache& operator=(const GekkoL2Cache&) = delete;

    bool shares_backing(std::span<std::uint8_t> mem1) const noexcept
    {
        return mem1_.data() == mem1.data() && mem1_.size() == mem1.size();
    }

    bool enabled() const noexcept { return (control_ & l2e) != 0; }

    std::uint32_t read_control() const noexcept
    {
        return control_ | (remaining_cycles_ != 0 ? l2ip : 0);
    }

    std::expected<void, GekkoL2CacheError> write_control(std::uint32_t value)
    {
        if (!valid_mapping()) {
            return std::unexpected(GekkoL2CacheError::invalid_mapping);
        }
        if ((value & ~(l2e | l2i | l2ip)) != 0) {
            return std::unexpected(GekkoL2CacheError::unsupported_control);
        }
        const auto requested = value & (l2e | l2i);
        if (requested == control_) {
            return {};
        }
        if (remaining_cycles_ != 0) {
            return std::unexpected(GekkoL2CacheError::invalid_transition);
        }
        if ((requested & l2i) != 0) {
            if (enabled() || (requested & l2e) != 0) {
                return std::unexpected(GekkoL2CacheError::invalid_transition);
            }
            initialized_ = false;
            remaining_cycles_ = invalidate_cycles;
        } else if (requested == l2e) {
            if (!initialized_ || (control_ & l2i) != 0) {
                return std::unexpected(GekkoL2CacheError::invalid_transition);
            }
        } else if (enabled()) {
            // Require the documented invalidation sequence before re-enabling.
            initialized_ = false;
        }
        control_ = requested;
        return {};
    }

    // This virtual clock is advanced by the caller, including while guest code polls L2IP.
    void advance_cycles(std::uint64_t elapsed) noexcept
    {
        if (remaining_cycles_ == 0) {
            return;
        }
        if (elapsed < remaining_cycles_) {
            remaining_cycles_ -= static_cast<std::uint32_t>(elapsed);
            return;
        }
        for (auto& set : sets_) {
            set = {};
        }
        remaining_cycles_ = 0;
        initialized_ = true;
    }

    std::expected<void, GekkoL2CacheError> fill_sector(
        std::uint32_t physical, std::span<std::uint8_t, sector_size> destination)
    {
        if (const auto checked = validate_sector(physical); !checked) {
            return checked;
        }
        auto source = backing_sector(physical);
        if (enabled()) {
            auto& set = set_at(physical);
            const auto way = allocate(set, physical);
            auto& sector = set.ways[way].sectors[sector_index(physical)];
            if (!sector.valid) {
                std::ranges::copy(source, sector.bytes.begin());
                sector.valid = true;
            }
            set.recent = way;
            source = sector.bytes;
        }
        std::memmove(destination.data(), source.data(), sector_size);
        return {};
    }

    // Normal L1 replacement and explicit block pushes are distinct bus operations.
    std::expected<void, GekkoL2CacheError> castout_sector(
        std::uint32_t physical, std::span<const std::uint8_t, sector_size> source)
    {
        if (const auto checked = validate_sector(physical); !checked) {
            return checked;
        }
        if (enabled()) {
            auto& set = set_at(physical);
            const auto way = allocate(set, physical);
            auto& sector = set.ways[way].sectors[sector_index(physical)];
            std::memmove(sector.bytes.data(), source.data(), sector_size);
            sector.valid = sector.dirty = true;
        } else {
            std::memmove(backing_sector(physical).data(), source.data(), sector_size);
        }
        return {};
    }

    std::expected<void, GekkoL2CacheError> push_sector(
        std::uint32_t physical, std::span<const std::uint8_t, sector_size> source)
    {
        if (const auto checked = validate_sector(physical); !checked) {
            return checked;
        }
        std::memmove(backing_sector(physical).data(), source.data(), sector_size);
        if (enabled()) {
            if (auto* sector = find_sector(physical); sector != nullptr) {
                sector->valid = sector->dirty = false;
            }
        }
        return {};
    }

    std::expected<void, GekkoL2CacheError> maintain_sector(
        std::uint32_t physical, GekkoL2Maintenance operation)
    {
        if (const auto checked = validate_sector(physical); !checked) {
            return checked;
        }
        if (!enabled()) {
            return {};
        }
        if (auto* sector = find_sector(physical); sector != nullptr) {
            if (operation != GekkoL2Maintenance::invalidate) {
                write_back(physical, *sector);
            }
            if (operation != GekkoL2Maintenance::store) {
                sector->valid = sector->dirty = false;
            }
        }
        return {};
    }

    // Cacheable single-beat misses reach backing memory without allocating a sector.
    std::expected<std::uint64_t, GekkoL2CacheError> read(
        std::uint32_t physical, std::size_t width, bool cacheable)
    {
        if (const auto checked = validate_access(physical, width); !checked) {
            return std::unexpected(checked.error());
        }
        std::uint64_t value = 0;
        while (width != 0) {
            const auto data = bytes_at(physical, width, cacheable, Access::read);
            for (const auto byte : data) {
                value = (value << 8) | byte;
            }
            physical += static_cast<std::uint32_t>(data.size());
            width -= data.size();
        }
        return value;
    }

    std::expected<void, GekkoL2CacheError> write(
        std::uint32_t physical, std::size_t width, std::uint64_t value, bool cacheable)
    {
        if (const auto checked = validate_access(physical, width); !checked) {
            return checked;
        }
        while (width != 0) {
            const auto data = bytes_at(physical, width, cacheable, Access::write);
            for (auto& byte : data) {
                --width;
                byte = static_cast<std::uint8_t>(value >> (width * 8));
            }
            physical += static_cast<std::uint32_t>(data.size());
        }
        return {};
    }

private:
    static constexpr std::uint32_t tag_size = 2 * sector_size;
    enum class Access { read, write };

    struct Sector {
        std::array<std::uint8_t, sector_size> bytes{};
        bool valid = false;
        bool dirty = false;
    };

    struct Way {
        std::array<Sector, 2> sectors{};
        std::uint32_t tag = 0;

        bool valid() const noexcept { return sectors[0].valid || sectors[1].valid; }
    };

    struct Set {
        std::array<Way, 2> ways{};
        std::size_t recent = 0;

        std::size_t find(std::uint32_t tag) const noexcept
        {
            for (std::size_t way = 0; way < ways.size(); ++way) {
                if (ways[way].valid() && ways[way].tag == tag) {
                    return way;
                }
            }
            return ways.size();
        }

        std::size_t victim() const noexcept
        {
            for (std::size_t way = 0; way < ways.size(); ++way) {
                if (!ways[way].valid()) {
                    return way;
                }
            }
            return 1 - recent;
        }
    };

    bool valid_mapping() const noexcept
    {
        return !mem1_.empty() && mem1_.size() <= mem1_size && mem1_.size() % sector_size == 0;
    }

    std::expected<void, GekkoL2CacheError> validate_range(
        std::uint32_t physical, std::size_t size) const
    {
        if (!valid_mapping()) {
            return std::unexpected(GekkoL2CacheError::invalid_mapping);
        }
        if (physical >= mem1_.size() || size > mem1_.size() - physical) {
            return std::unexpected(GekkoL2CacheError::out_of_range);
        }
        return {};
    }

    std::expected<void, GekkoL2CacheError> validate_sector(std::uint32_t physical) const
    {
        if (physical % sector_size != 0) {
            return std::unexpected(GekkoL2CacheError::unaligned_sector);
        }
        return validate_range(physical, sector_size);
    }

    std::expected<void, GekkoL2CacheError> validate_access(
        std::uint32_t physical, std::size_t width) const
    {
        if (width != 1 && width != 2 && width != 4 && width != 8) {
            return std::unexpected(GekkoL2CacheError::invalid_width);
        }
        return validate_range(physical, width);
    }

    static std::uint32_t tag_address(std::uint32_t physical) { return physical & ~(tag_size - 1); }
    static std::size_t sector_index(std::uint32_t physical) { return physical / sector_size % 2; }

    Set& set_at(std::uint32_t physical) { return sets_[physical / tag_size % set_count]; }

    std::span<std::uint8_t> backing_sector(std::uint32_t physical)
    {
        return mem1_.subspan(physical, sector_size);
    }

    void write_back(std::uint32_t physical, Sector& sector)
    {
        if (sector.dirty) {
            std::ranges::copy(sector.bytes, backing_sector(physical).begin());
            sector.dirty = false;
        }
    }

    std::size_t allocate(Set& set, std::uint32_t physical)
    {
        const auto tag = tag_address(physical);
        if (const auto way = set.find(tag); way != set.ways.size()) {
            return way;
        }
        const auto index = set.victim();
        auto& way = set.ways[index];
        for (std::uint32_t sector = 0; sector < way.sectors.size(); ++sector) {
            write_back(way.tag + sector * static_cast<std::uint32_t>(sector_size), way.sectors[sector]);
        }
        way = {};
        way.tag = tag;
        set.recent = index;
        return index;
    }

    Sector* find_sector(std::uint32_t physical)
    {
        auto& set = set_at(physical);
        const auto index = set.find(tag_address(physical));
        if (index == set.ways.size()) {
            return nullptr;
        }
        auto& sector = set.ways[index].sectors[sector_index(physical)];
        return sector.valid ? &sector : nullptr;
    }

    std::span<std::uint8_t> bytes_at(std::uint32_t physical, std::size_t width, bool cacheable, Access access)
    {
        if (!enabled() || !cacheable) {
            return mem1_.subspan(physical, width);
        }
        const auto within = physical % sector_size;
        const auto length = std::min(width, sector_size - within);
        auto& set = set_at(physical);
        const auto index = set.find(tag_address(physical));
        if (index != set.ways.size()) {
            auto& sector = set.ways[index].sectors[sector_index(physical)];
            if (sector.valid) {
                if (access == Access::read) {
                    set.recent = index;
                } else {
                    sector.dirty = true;
                }
                return std::span{sector.bytes}.subspan(within, length);
            }
        }
        return mem1_.subspan(physical, length);
    }

    std::span<std::uint8_t> mem1_;
    std::array<Set, set_count> sets_{};
    std::uint32_t control_ = 0;
    std::uint32_t remaining_cycles_ = 0;
    bool initialized_ = false;
};

} // namespace av_flipper
