#include "gekko_data_cache.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string_view>

namespace {

using av_flipper::GekkoDataCache;
using av_flipper::GekkoDataCacheError;

constexpr auto cached = GekkoDataCache::cached_base;
constexpr auto uncached = GekkoDataCache::uncached_base;

void require(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

void check_alias_visibility()
{
    std::array<std::uint8_t, 128> ram{};
    GekkoDataCache cache(ram);
    require(cache.write(cached + 1, 4, 0x11223344).has_value(), "Store to backing while DCE is off");
    require(cache.read(uncached + 1, 4) == 0x11223344u, "Both aliases read backing while DCE is off");
    require(cache.set_enabled(true).has_value(), "Enable the cache");
    require(cache.write(cached + 1, 2, 0xAABB).has_value(), "Write allocate a dirty line");
    require(cache.read(cached + 1, 4) == 0xAABB3344u, "Allocation preserves other initial bytes");
    require(cache.read(uncached + 1, 4) == 0x11223344u, "Dirty CPU stores stay in the cache");
    require(cache.set_enabled(false) == std::unexpected(GekkoDataCacheError::dirty_lines)
                && cache.enabled(),
            "Reject disabling with dirty lines");
    require(cache.store_block(uncached + 5).has_value(), "dcbst writes back through either alias");
    require(cache.read(uncached + 1, 4) == 0xAABB3344u, "Writeback is visible in backing RAM");
    require(cache.write(uncached + 1, 4, 0x55667788).has_value(), "Store through uncached alias");
    require(cache.read(cached + 1, 4) == 0xAABB3344u, "dcbst keeps the old clean line");
    require(cache.flush_block(cached + 3).has_value(), "dcbf invalidates a clean line");
    require(cache.read(cached + 1, 4) == 0x55667788u, "Refill observes backing after flush");
    require(cache.write(cached + 1, 1, 0xDE).has_value() &&
                cache.invalidate_block(uncached + 2).has_value(),
            "dcbi discards a dirty line");
    require(cache.read(cached + 1, 4) == 0x55667788u, "Invalidation never writes dirty data back");
    require(cache.write(cached + 1, 1, 0x12).has_value() && cache.flush_block(cached + 7).has_value(),
            "dcbf writes back a dirty line and invalidates it");
    require(ram[1] == 0x12, "Dirty flush must update backing");
    require(cache.write(uncached + 1, 1, 0x34).has_value() && cache.read(cached + 1, 1) == 0x34u,
            "A dirty flush must also invalidate the line");
}

void check_block_operations_and_bounds()
{
    std::array<std::uint8_t, 96> ram{};
    ram.fill(0xA5);
    GekkoDataCache cache(ram);
    require(cache.zero_block(cached) == std::unexpected(GekkoDataCacheError::cache_disabled),
            "Reject dcbz while DCE is off");
    require(cache.invalidate_all() == std::unexpected(GekkoDataCacheError::cache_disabled),
            "Flash invalidation requires DCE");
    require(cache.touch_block(cached).has_value() &&
                cache.write(uncached, 1, 0xAF).has_value() && cache.set_enabled(true).has_value() &&
                cache.read(cached, 1) == 0xAFu,
            "Touching a block while DCE is off leaves it invalid");
    require(cache.zero_block(uncached + 40) == std::unexpected(GekkoDataCacheError::uncached_address),
            "Reject dcbz against cache-inhibited memory");
    require(cache.zero_block(cached + 40).has_value(), "dcbz accepts any address within the block");
    require(cache.read(cached + 31, 8) == 0xA500000000000000ull &&
                cache.read(cached + 63, 2) == 0x00A5u &&
                cache.read(uncached + 32, 8) == 0xA5A5A5A5A5A5A5A5ull,
            "dcbz zeroes one whole cache block while leaving backing unchanged");
    require(cache.invalidate_all().has_value() && cache.read(cached + 40, 1) == 0xA5u,
            "Flash invalidation discards dirty blocks");
    require(cache.write(cached + 30, 8, 0x0123456789ABCDEF).has_value() &&
                cache.read(cached + 30, 8) == 0x0123456789ABCDEFu,
            "An unaligned 64-bit guest access can span two lines");
    require(cache.flush_block(cached + 30).has_value() && cache.flush_block(cached + 32).has_value() &&
                cache.read(uncached + 30, 8) == 0x0123456789ABCDEFu,
            "Flush exposes cross-line data in big-endian order");
    require(cache.write(cached + 92, 8, 0) == std::unexpected(GekkoDataCacheError::out_of_range) &&
                cache.read(cached + 92, 4) == 0xA5A5A5A5u,
            "A store crossing the backing boundary cannot modify its in-range bytes");
    require(cache.write(uncached + 92, 8, 0) == std::unexpected(GekkoDataCacheError::out_of_range) &&
                cache.read(uncached + 92, 4) == 0xA5A5A5A5u,
            "Validate uncached writes before touching the backing bytes");
    require(cache.read(0, 4) == std::unexpected(GekkoDataCacheError::out_of_range) &&
                cache.write(cached, 3, 0) == std::unexpected(GekkoDataCacheError::invalid_width),
            "Reject invalid addresses and widths");
    require(cache.set_enabled(false).has_value() &&
                cache.write(uncached + 40, 1, 0x11).has_value() &&
                cache.invalidate_block(cached + 40).has_value() &&
                cache.set_enabled(true).has_value() && cache.read(cached + 40, 1) == 0x11u,
            "Cache maintenance still reaches tags while DCE is off");
    GekkoDataCache partial(std::span{ram}.first<31>());
    require(partial.set_enabled(true) == std::unexpected(GekkoDataCacheError::invalid_mapping),
            "Reject backing storage with a partial cache line");
}

void check_replacement()
{
    constexpr auto stride = 128u * 32u;
    std::array<std::uint8_t, stride * 10> ram{};
    GekkoDataCache cache(ram);
    require(cache.set_enabled(true).has_value(), "Enable the cache for a full set");
    for (std::uint32_t block = 0; block < 8; ++block) {
        require(cache.write(cached + block * stride, 1, block + 1).has_value(), "Fill one set");
    }
    require(cache.touch_block(cached).has_value(), "Touching way 0 drives selection to the other half");
    require(cache.write(cached + 8 * stride, 1, 9).has_value(), "Replace one of eight valid lines");
    require(ram[4 * stride] == 5 && ram[stride] == 0 && ram[0] == 0,
            "Tree PLRU selects way 4 rather than the true-LRU way 1");
    require(cache.invalidate_block(cached + 2 * stride).has_value(), "Create one invalid way");
    require(cache.write(cached + 9 * stride, 1, 10).has_value() &&
                std::ranges::count_if(ram, [](auto byte) { return byte != 0; }) == 1,
            "An invalid way is selected before PLRU without an additional dirty writeback");
}

void check_l2_hierarchy()
{
    constexpr auto stride = 128u * 32u;
    constexpr auto victim = 4 * stride;
    constexpr auto l2_enable = 0x80000000u;
    constexpr auto l2_invalidate = 0x00200000u;
    std::array<std::uint8_t, stride * 10> ram{};
    auto l2 = std::make_unique<av_flipper::GekkoL2Cache>(ram);
    require(l2->write_control(l2_invalidate).has_value(), "Request invalidation");
    l2->advance_cycles(32'768);
    require(l2->write_control(0).has_value() && l2->write_control(l2_enable).has_value(),
            "Complete invalidation before L2 enable");

    GekkoDataCache cache(ram, l2.get());
    require(cache.set_enabled(true).has_value(), "Enable L1 over the same backing memory as L2");
    for (std::uint32_t block = 0; block < 8; ++block) {
        require(cache.write(cached + block * stride, 1, block + 1).has_value(), "Dirty one L1 set");
    }
    require(cache.touch_block(cached).has_value() && cache.write(cached + 8 * stride, 1, 9).has_value(),
            "Force L1 way 4 to cast out through L2");
    require(l2->read(victim, 1, true) == 5u && cache.read(uncached + victim, 1) == 0u,
            "A dirty L1 castout changes L2 before it changes MEM1");
    {
        GekkoDataCache uncached_l1(ram, l2.get());
        require(uncached_l1.read(cached + victim, 1) == 5u,
                "Cacheable single-beat reads hit L2 even with L1 disabled");
    }
    require(cache.store_block(cached + victim).has_value() && cache.read(uncached + victim, 1) == 5u,
            "A store operation with no L1 line writes back dirty L2 data");
    require(cache.read(cached + victim, 1) == 5u &&
                cache.write(uncached + victim, 1, 0x33).has_value() &&
                cache.read(cached + victim, 1) == 5u,
            "Uncached writes reach backing while the clean cached copy remains valid");
    require(cache.flush_block(cached + victim).has_value() && cache.read(cached + victim, 1) == 0x33u,
            "A clean flush invalidates both cache levels before refill");
    GekkoDataCache wrong_backing(std::span{ram}.subspan<32>(), l2.get());
    require(wrong_backing.set_enabled(true) == std::unexpected(GekkoDataCacheError::invalid_mapping),
            "Reject different backing spans for L1 and L2");
}

} // namespace

int main()
{
    check_alias_visibility();
    check_block_operations_and_bounds();
    check_replacement();
    check_l2_hierarchy();
}
