#include "gekko_l2_cache.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>

namespace {

using av_flipper::GekkoL2Cache;
using av_flipper::GekkoL2CacheError;
using av_flipper::GekkoL2Maintenance;

using Bytes = std::array<std::uint8_t, GekkoL2Cache::sector_size>;
constexpr auto l2e = GekkoL2Cache::l2e;
constexpr auto l2i = GekkoL2Cache::l2i;
constexpr auto l2ip = GekkoL2Cache::l2ip;
constexpr auto cycles = GekkoL2Cache::invalidate_cycles;

void require(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

void initialize(GekkoL2Cache& cache)
{
    require(cache.write_control(l2i).has_value(), "Start L2 global invalidate while disabled");
    cache.advance_cycles(cycles);
    require(cache.write_control(0).has_value() && cache.write_control(l2e).has_value(),
            "Clear L2I before enabling");
}

void check_control()
{
    std::array<std::uint8_t, 96> ram{};
    GekkoL2Cache cache(ram);
    require(cache.shares_backing(ram) && !cache.shares_backing(std::span{ram}.first<64>()),
            "Compare both base and length of the borrowed range");
    require(cache.read_control() == 0 && !cache.enabled(), "L2CR resets disabled and idle");
    require(cache.write_control(l2e) == std::unexpected(GekkoL2CacheError::invalid_transition),
            "Require completed global invalidate before enabling");
    require(cache.write_control(0x00080000) == std::unexpected(GekkoL2CacheError::unsupported_control),
            "Reject unsupported write-through mode");
    require(cache.write_control(l2i).has_value() && cache.read_control() == (l2i | l2ip),
            "L2I asserts read-only busy until scheduled completion");
    require(cache.write_control(0) == std::unexpected(GekkoL2CacheError::invalid_transition),
            "Reject clearing L2I during busy");
    cache.advance_cycles(cycles - 1);
    require(cache.write_control(l2i | l2ip).has_value() && cache.read_control() == (l2i | l2ip),
            "Read-modify-write preserves the request and does not restart the timer");
    cache.advance_cycles(1);
    require(cache.read_control() == l2i && !cache.enabled(), "Busy clears at the edge, L2I stays latched");
    require(cache.write_control(l2e) == std::unexpected(GekkoL2CacheError::invalid_transition),
            "Clearing L2I and enabling must be separate for the supported sequence");
    require(cache.write_control(l2ip).has_value() && cache.read_control() == 0,
            "L2IP writes are ignored");
    require(cache.write_control(l2e).has_value(), "Enable after initialization");
    require(cache.write_control(l2i) == std::unexpected(GekkoL2CacheError::invalid_transition),
            "Reject invalidate requests against an enabled cache");
    Bytes sector{};
    sector.fill(0x60);
    require(cache.castout_sector(64, sector).has_value() && cache.write_control(0).has_value() &&
                cache.read(64, 1, true) == 0u,
            "Disabling switches reads to backing without implicitly writing back");
    require(cache.write_control(l2i).has_value(), "Begin a new invalidate after disabling");
    cache.advance_cycles(std::numeric_limits<std::uint64_t>::max());
    require(cache.read_control() == l2i && cache.write_control(0).has_value() &&
                cache.write_control(l2e).has_value() && cache.read(64, 1, true) == 0u,
            "Invalidate discards sectors and large elapsed advances cannot overflow");
}

void check_sector_paths()
{
    std::array<std::uint8_t, 96> ram{};
    ram.fill(0x21);
    GekkoL2Cache cache(ram);
    Bytes sector{}, fresh{};
    fresh.fill(0x8C);
    require(cache.castout_sector(0, fresh).has_value() && ram[0] == 0x8C &&
                cache.fill_sector(0, sector).has_value() && sector == fresh,
            "Fill and castout use backing when L2 is disabled");
    initialize(cache);

    require(cache.fill_sector(0, sector).has_value() && sector == fresh,
            "A cacheable sector miss populates L2 clean");
    fresh.fill(0x9E);
    require(cache.castout_sector(32, fresh).has_value() && ram[32] == 0x21,
            "A dirty L1 castout stays in L2 and leaves backing unchanged");
    require(cache.write(0, 1, 0x78, false).has_value() &&
                cache.read(0, 1, true) == 0x8Cu && cache.read(0, 1, false) == 0x78u &&
                cache.read(32, 1, true) == 0x9Eu,
            "Sibling sectors share a tag and bypass neither updates nor invalidates them");
    fresh.fill(0xAA);
    require(cache.push_sector(32, fresh).has_value() && ram[32] == 0xAA &&
                cache.write(32, 1, 0x3F, false).has_value() && cache.read(32, 1, true) == 0x3Fu &&
                cache.read(0, 1, true) == 0x8Cu,
            "Explicit L1 push writes to backing and invalidates only its L2 sector");
    require(cache.castout_sector(32, fresh).has_value() &&
                cache.maintain_sector(32, GekkoL2Maintenance::store).has_value() && ram[32] == 0xAA,
            "dcbst without an L1 push writes back a dirty L2 sector");
    require(cache.write(32, 1, 0xCC, false).has_value() && cache.read(32, 1, true) == 0xAAu &&
                cache.maintain_sector(32, GekkoL2Maintenance::flush).has_value() &&
                cache.read(32, 1, true) == 0xCCu,
            "L2 store keeps the clean line while flush invalidates without writing stale clean data");
    require(cache.castout_sector(32, fresh).has_value() &&
                cache.maintain_sector(32, GekkoL2Maintenance::flush).has_value() && ram[32] == 0xAA &&
                cache.write(32, 1, 0xCC, false).has_value() && cache.read(32, 1, true) == 0xCCu,
            "A dirty L2 flush writes back before invalidation");
    require(cache.castout_sector(32, fresh).has_value() &&
                cache.maintain_sector(32, GekkoL2Maintenance::invalidate).has_value() && ram[32] == 0xCC,
            "dcbi discards a dirty L2 sector");
}

void check_single_beats_and_bounds()
{
    std::array<std::uint8_t, 96> ram{};
    ram.fill(0x88);
    GekkoL2Cache cache(ram);
    initialize(cache);
    require(cache.write(64, 1, 0x11, true).has_value() && ram[64] == 0x11 &&
                cache.read(64, 1, true) == 0x11u && cache.write(64, 1, 0x22, false).has_value() &&
                cache.read(64, 1, true) == 0x22u,
            "Cacheable single-beat read and write misses do not allocate");
    Bytes fetched{};
    require(cache.fill_sector(0, fetched).has_value() &&
                cache.write(30, 8, 0x0123456789ABCDEFu, true).has_value() &&
                cache.read(30, 8, true) == 0x0123456789ABCDEFu &&
                cache.read(30, 8, false) == 0x8888456789ABCDEFu,
            "Cross-sector stores update a cache hit and bypass a miss");
    require(cache.fill_sector(64, fetched).has_value() &&
                cache.write(94, 4, 0, true) == std::unexpected(GekkoL2CacheError::out_of_range) &&
                cache.read(94, 2, true) == 0x8888u && cache.read(94, 2, false) == 0x8888u,
            "Reject partly out-of-range stores before touching hit bytes or backing");
    require(cache.fill_sector(1, fetched) == std::unexpected(GekkoL2CacheError::unaligned_sector) &&
                cache.castout_sector(96, fetched) == std::unexpected(GekkoL2CacheError::out_of_range) &&
                cache.read(0, 3, true) == std::unexpected(GekkoL2CacheError::invalid_width),
            "Reject unsupported widths, unaligned sector operations and range overflow");
    GekkoL2Cache partial(std::span{ram}.first<95>());
    require(partial.write_control(l2i) == std::unexpected(GekkoL2CacheError::invalid_mapping),
            "Reject a partial final sector");
}

void check_tag_replacement()
{
    constexpr auto stride = 64u * GekkoL2Cache::set_count;
    std::vector<std::uint8_t> ram(stride * 4);
    GekkoL2Cache cache(ram);
    initialize(cache);
    Bytes first{}, second{}, fetched{};
    first.fill(0x19);
    second.fill(0x29);
    require(cache.castout_sector(0, first).has_value() && cache.castout_sector(32, second).has_value() &&
                cache.castout_sector(stride, first).has_value() && ram[0] == 0 && ram[32] == 0 && ram[stride] == 0,
            "Two dirty sectors share one tag and occupy one of two ways");
    require(cache.read(32, 1, true) == 0x29u && cache.fill_sector(2 * stride, fetched).has_value() &&
                ram[stride] == 0x19 && ram[0] == 0 && ram[32] == 0,
            "A hit on either sector touches the tag and protects its sibling from LRU replacement");
    require(cache.fill_sector(3 * stride, fetched).has_value() && ram[0] == 0x19 && ram[32] == 0x29,
            "Evicting a tag writes back both dirty sectors");
}

} // namespace

int main()
{
    check_control();
    check_sector_paths();
    check_single_beats_and_bounds();
    check_tag_replacement();
}
