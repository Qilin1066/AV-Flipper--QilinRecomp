#pragma once

#include "gekko_l2_cache.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

namespace av_flipper {

enum class GekkoDataCacheError {
    invalid_mapping,
    invalid_width,
    out_of_range,
    cache_disabled,
    uncached_address,
    dirty_lines,
    lower_cache,
};

// Serial L1 data cache over one line-aligned MEM1 backing span and optional L2.
// The caller owns address translation, privilege checks, and other bus masters.
// This models ordered CPU memory effects without deferred transactions.
class GekkoDataCache {
public:
    static constexpr std::uint32_t cached_base = 0x80000000;
    static constexpr std::uint32_t uncached_base = 0xC0000000;
    static constexpr std::size_t mem1_size = 24 * 1024 * 1024;
    static constexpr std::size_t line_size = 32;

    explicit GekkoDataCache(std::span<std::uint8_t> mem1, GekkoL2Cache* l2 = nullptr) noexcept
        : mem1_(mem1), l2_(l2) {}
    GekkoDataCache(const GekkoDataCache&) = delete;
    GekkoDataCache& operator=(const GekkoDataCache&) = delete;

    bool enabled() const noexcept { return enabled_; }

    std::expected<void, GekkoDataCacheError> set_enabled(bool enabled)
    {
        if (!valid_mapping()) {
            return std::unexpected(GekkoDataCacheError::invalid_mapping);
        }
        if (!enabled && enabled_) {
            for (const auto& set : sets_) {
                if (std::ranges::any_of(set.ways, &Line::dirty)) {
                    return std::unexpected(GekkoDataCacheError::dirty_lines);
                }
            }
        }
        enabled_ = enabled;
        return {};
    }

    std::expected<std::uint64_t, GekkoDataCacheError> read(std::uint32_t address, std::size_t width)
    {
        const auto range = access(address, width);
        if (!range) {
            return std::unexpected(range.error());
        }
        if (l2_ && (!enabled_ || !range->cached)) {
            if (auto value = l2_->read(physical(range->offset), width, range->cached)) {
                return *value;
            }
            return std::unexpected(GekkoDataCacheError::lower_cache);
        }

        std::uint64_t value = 0;
        std::size_t offset = range->offset;
        while (width != 0) {
            const auto data = bytes_at(offset, width, range->cached, false);
            if (!data) {
                return std::unexpected(data.error());
            }
            for (const auto byte : *data) {
                value = (value << 8) | byte;
            }
            offset += data->size();
            width -= data->size();
        }
        return value;
    }

    std::expected<void, GekkoDataCacheError> write(
        std::uint32_t address, std::size_t width, std::uint64_t value)
    {
        const auto range = access(address, width);
        if (!range) {
            return std::unexpected(range.error());
        }
        if (l2_ && (!enabled_ || !range->cached)) {
            if (!l2_->write(physical(range->offset), width, value, range->cached)) {
                return std::unexpected(GekkoDataCacheError::lower_cache);
            }
            return {};
        }

        std::size_t offset = range->offset;
        while (width != 0) {
            const auto data = bytes_at(offset, width, range->cached, true);
            if (!data) {
                return std::unexpected(data.error());
            }
            for (auto& byte : *data) {
                --width;
                byte = static_cast<std::uint8_t>(value >> (width * 8));
            }
            offset += data->size();
        }
        return {};
    }

    std::expected<void, GekkoDataCacheError> zero_block(std::uint32_t address)
    {
        const auto range = map(address, 1);
        if (!range) {
            return std::unexpected(range.error());
        }
        if (!range->cached) {
            return std::unexpected(GekkoDataCacheError::uncached_address);
        }
        if (!enabled_) {
            return std::unexpected(GekkoDataCacheError::cache_disabled);
        }
        auto* line = activate_line(block_offset(range->offset), Fill::zero);
        if (!line) {
            return std::unexpected(GekkoDataCacheError::lower_cache);
        }
        line->bytes.fill(0);
        line->dirty = true;
        return {};
    }

    std::expected<void, GekkoDataCacheError> touch_block(std::uint32_t address)
    {
        const auto range = map(address, 1);
        if (!range) {
            return std::unexpected(range.error());
        }
        if (enabled_ && range->cached) {
            if (!activate_line(block_offset(range->offset), Fill::backing)) {
                return std::unexpected(GekkoDataCacheError::lower_cache);
            }
        }
        return {};
    }

    std::expected<void, GekkoDataCacheError> store_block(std::uint32_t address)
    {
        return maintain_block(address, Maintenance::store);
    }

    std::expected<void, GekkoDataCacheError> flush_block(std::uint32_t address)
    {
        return maintain_block(address, Maintenance::flush);
    }

    std::expected<void, GekkoDataCacheError> invalidate_block(std::uint32_t address)
    {
        return maintain_block(address, Maintenance::invalidate);
    }

    // HID0[DCFI]. Discard modified data as well as clean lines.
    std::expected<void, GekkoDataCacheError> invalidate_all()
    {
        if (!valid_mapping()) {
            return std::unexpected(GekkoDataCacheError::invalid_mapping);
        }
        if (!enabled_) {
            return std::unexpected(GekkoDataCacheError::cache_disabled);
        }
        sets_ = {};
        return {};
    }

private:
    static constexpr std::size_t set_count = 128;
    static constexpr std::size_t way_count = 8;
    enum class Fill { backing, zero };
    using Maintenance = GekkoL2Maintenance;

    struct Address {
        std::size_t offset;
        bool cached;
    };

    struct Line {
        std::array<std::uint8_t, line_size> bytes{};
        std::size_t offset = 0;
        bool valid = false;
        bool dirty = false;
    };

    struct Set {
        std::array<Line, way_count> ways{};
        std::array<bool, way_count - 1> plru{};

        std::size_t find(std::size_t offset) const
        {
            for (std::size_t way = 0; way < ways.size(); ++way) {
                if (ways[way].valid && ways[way].offset == offset) {
                    return way;
                }
            }
            return ways.size();
        }

        std::size_t victim() const
        {
            // Normal Gekko allocation prefers the lowest invalid way before PLRU.
            for (std::size_t way = 0; way < ways.size(); ++way) {
                if (!ways[way].valid) {
                    return way;
                }
            }
            std::size_t node = 0;
            while (node < plru.size()) {
                node = node * 2 + 1 + static_cast<std::size_t>(plru[node]);
            }
            return node - plru.size();
        }

        void accessed(std::size_t way)
        {
            // The tree selects the other branch at each node above a used way.
            std::size_t node = plru.size() + way;
            while (node != 0) {
                const auto parent = (node - 1) / 2;
                plru[parent] = node == parent * 2 + 1;
                node = parent;
            }
        }
    };

    bool valid_mapping() const noexcept
    {
        return !mem1_.empty() && mem1_.size() <= mem1_size && mem1_.size() % line_size == 0 &&
               (!l2_ || l2_->shares_backing(mem1_));
    }

    std::expected<Address, GekkoDataCacheError> map(std::uint32_t address, std::size_t width) const
    {
        if (!valid_mapping()) {
            return std::unexpected(GekkoDataCacheError::invalid_mapping);
        }
        const bool uncached = address - uncached_base < mem1_size;
        const std::size_t offset = address - (uncached ? uncached_base : cached_base);
        if (offset >= mem1_.size() || width > mem1_.size() - offset) {
            return std::unexpected(GekkoDataCacheError::out_of_range);
        }
        return Address{offset, !uncached};
    }

    std::expected<Address, GekkoDataCacheError> access(std::uint32_t address, std::size_t width) const
    {
        if (width != 1 && width != 2 && width != 4 && width != 8) {
            return std::unexpected(GekkoDataCacheError::invalid_width);
        }
        return map(address, width);
    }

    static std::size_t block_offset(std::size_t offset) { return offset & ~(line_size - 1); }

    static std::uint32_t physical(std::size_t offset) { return static_cast<std::uint32_t>(offset); }

    Set& set_at(std::size_t offset) { return sets_[offset / line_size % set_count]; }

    bool write_back(Line& line, bool explicit_push)
    {
        if (!line.dirty) {
            return true;
        }
        if (l2_) {
            const auto result = explicit_push ? l2_->push_sector(physical(line.offset), line.bytes)
                                              : l2_->castout_sector(physical(line.offset), line.bytes);
            if (!result) {
                return false;
            }
        } else {
            std::ranges::copy(line.bytes, mem1_.subspan(line.offset, line_size).begin());
        }
        line.dirty = false;
        return true;
    }

    Line* activate_line(std::size_t offset, Fill fill)
    {
        auto& set = set_at(offset);
        auto way = set.find(offset);
        if (way == way_count) {
            way = set.victim();
            auto& line = set.ways[way];
            std::array<std::uint8_t, line_size> incoming{};
            if (fill == Fill::backing) {
                // The new fill precedes the victim castout on Gekko.
                if (l2_) {
                    if (!l2_->fill_sector(physical(offset), incoming)) {
                        return nullptr;
                    }
                } else {
                    std::ranges::copy(mem1_.subspan(offset, line_size), incoming.begin());
                }
            }
            if (!write_back(line, false)) {
                return nullptr;
            }
            line.offset = offset;
            line.valid = true;
            line.bytes = incoming;
        }
        set.accessed(way);
        return &set.ways[way];
    }

    std::expected<std::span<std::uint8_t>, GekkoDataCacheError> bytes_at(
        std::size_t offset, std::size_t width, bool cached, bool writing)
    {
        if (!enabled_ || !cached) {
            return mem1_.subspan(offset, width);
        }
        auto* line = activate_line(block_offset(offset), Fill::backing);
        if (!line) {
            return std::unexpected(GekkoDataCacheError::lower_cache);
        }
        if (writing) {
            line->dirty = true;
        }
        const auto within_line = offset % line_size;
        return std::span{line->bytes}.subspan(within_line, std::min(width, line_size - within_line));
    }

    std::expected<void, GekkoDataCacheError> maintain_block(std::uint32_t address, Maintenance operation)
    {
        const auto range = map(address, 1);
        if (!range) {
            return std::unexpected(range.error());
        }
        const auto offset = block_offset(range->offset);
        auto& set = set_at(offset);
        const auto way = set.find(offset);
        const bool push_dirty = way != way_count && set.ways[way].dirty && operation != Maintenance::invalidate;
        if (push_dirty) {
            if (!write_back(set.ways[way], true)) {
                return std::unexpected(GekkoDataCacheError::lower_cache);
            }
        } else if (l2_ && !l2_->maintain_sector(physical(offset), operation)) {
            return std::unexpected(GekkoDataCacheError::lower_cache);
        }
        if (way != way_count) {
            auto& line = set.ways[way];
            if (operation != Maintenance::store) {
                line.valid = false;
                line.dirty = false;
            }
        }
        return {};
    }

    std::span<std::uint8_t> mem1_;
    GekkoL2Cache* l2_;
    std::array<Set, set_count> sets_{};
    bool enabled_ = false;
};

} // namespace av_flipper
