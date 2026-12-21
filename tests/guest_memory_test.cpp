#include "guest_memory.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string_view>

namespace {

using av_flipper::GuestMemory;
using av_flipper::GuestMemoryError;

void require(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

void check_accesses()
{
    constexpr std::uint32_t base = 0x80000000;
    std::array<std::byte, 10> storage{};
    auto mapped = GuestMemory::create(base, storage);
    require(mapped.has_value(), "Expected a valid mapping");
    auto& memory = *mapped;
    require(memory.write(base, 1, 0xFFFFA1).has_value(), "Expected a narrow store");
    require(memory.write(base + 1, 2, 0x100B2C3).has_value(), "Expected an unaligned halfword store");
    require(memory.write(base + 3, 4, 0x100D4E5F678ull).has_value(), "Expected an unaligned word store");
    require(storage == std::array{
        std::byte{0xA1}, std::byte{0xB2}, std::byte{0xC3}, std::byte{0xD4}, std::byte{0xE5},
        std::byte{0xF6}, std::byte{0x78}, std::byte{0}, std::byte{0}, std::byte{0}},
        "Writes must use the low bits in big-endian byte order");
    require(memory.read(base, 1) == 0xA1u, "Expected a zero-extended byte");
    require(memory.read(base + 1, 2) == 0xB2C3u, "Expected an unaligned, zero-extended halfword");
    require(memory.read(base + 3, 4) == 0xD4E5F678u, "Expected an unaligned, zero-extended word");

    require(memory.write(base + 1, 8, 0xFEDCBA9876543210ull).has_value(),
            "Expected an unaligned 64-bit store");
    require(storage == std::array{
        std::byte{0xA1}, std::byte{0xFE}, std::byte{0xDC}, std::byte{0xBA}, std::byte{0x98},
        std::byte{0x76}, std::byte{0x54}, std::byte{0x32}, std::byte{0x10}, std::byte{0}},
        "64-bit writes must use big-endian byte order");
    require(memory.read(base + 1, 8) == 0xFEDCBA9876543210ull, "Expected an unaligned 64-bit read");

    auto writable = memory.view(base + 4, 2);
    require(writable && writable->size() == 2 && writable->data() == storage.data() + 4,
            "The mutable view must reference the original storage");
    (*writable)[0] = std::byte{0xBB};
    const GuestMemory& read_only = memory;
    const auto readable = read_only.view(base + 4, 2);
    require(readable && readable->size() == 2 && readable->data() == writable->data(),
            "The const view must reference the same storage");
    require(read_only.read(base + 4, 2) == 0xBB76u, "Reads must reflect edits through the view");
}

void check_bounds()
{
    constexpr auto last_address = std::numeric_limits<std::uint32_t>::max();
    constexpr auto base = last_address - 3;
    constexpr auto max_size = std::numeric_limits<std::size_t>::max();
    std::array<std::byte, 5> storage{};
    const auto too_large = GuestMemory::create(base, storage);
    require(too_large == std::unexpected(GuestMemoryError::invalid_mapping), "Reject mapping overflow");

    auto mapped = GuestMemory::create(base, std::span{storage}.first<4>());
    require(mapped.has_value(), "Allow mappings ending at the 32-bit address-space boundary");
    auto& memory = *mapped;
    require(memory.write(base, 4, 0x55667788).has_value(), "Allow access to all mapped bytes");
    require(memory.read(last_address, 1) == 0x88u, "Allow access to the final address");
    require(memory.read(base - 1, 1) == std::unexpected(GuestMemoryError::out_of_range),
            "Reject access below the mapping");
    require(memory.write(last_address, 2, 0x1234) == std::unexpected(GuestMemoryError::out_of_range),
            "Reject writes wrapping beyond the 32-bit address space");
    const auto oversized = memory.view(base, max_size);
    require(!oversized && oversized.error() == GuestMemoryError::out_of_range,
            "Reject view length exceeding the backing storage");

    require(memory.read(base, 0) == std::unexpected(GuestMemoryError::invalid_width),
            "Reject a zero-width read");
    require(memory.write(base, 3, 0x123456) == std::unexpected(GuestMemoryError::invalid_width),
            "Reject an unsupported write width");
    require(memory.read(base, 4) == 0x55667788u && storage.back() == std::byte{0},
            "Rejected writes must never modify any byte");

    auto empty_mapping = GuestMemory::create(0, {});
    require(empty_mapping && empty_mapping->view(0, 0) && !empty_mapping->read(0, 1),
            "An empty mapping allows only a zero-byte view at its base");

    auto low_mapping = GuestMemory::create(1, storage);
    require(low_mapping && low_mapping->view(6, 0) && !low_mapping->view(6, 1)
                && !low_mapping->view(7, 0),
            "An empty slice is valid at the end of a mapping");
}

} // namespace

int main()
{
    check_accesses();
    check_bounds();
}
