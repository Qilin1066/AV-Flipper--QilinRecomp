#include "gekko_serial_ram.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::GekkoSerialRam;
using av_flipper::GuestBus;
using av_flipper::GuestBusError;

constexpr auto base = GekkoSerialRam::uncached_base;
constexpr auto size = GekkoSerialRam::register_size;
constexpr auto end = base + static_cast<std::uint32_t>(size);
constexpr std::uint32_t word = 4;

static_assert(base == 0xCC006480 && size == 0x80 && end == 0xCC006500);

void require(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

std::uint32_t test_value(std::uint32_t offset)
{
    return 0xA17E2603u ^ (offset * 0x10101u);
}

void check_words(const GuestBus& bus)
{
    for (std::uint32_t offset = 0; offset < size; offset += word) {
        require(bus.read(base + offset, word) == test_value(offset),
                "Read each of the 32 SI command words back unchanged");
    }
}

} // namespace

int main()
{
    GekkoSerialRam serial_ram;
    GuestBus bus;
    require(bus.map_device(base, size, serial_ram.device()).has_value(),
            "Map the complete SI command RAM window");

    for (std::uint32_t offset = 0; offset < size; offset += word) {
        require(bus.write(base + offset, word, test_value(offset)).has_value(),
                "Write an aligned 32-bit value to each SI command word");
    }
    check_words(bus);

    constexpr auto unsupported = std::unexpected(GuestBusError::unsupported_access);
    for (const auto width : std::array{1u, 2u, 8u}) {
        require(bus.read(base + 8u, width) == unsupported &&
                    bus.write(base + 8u, width, 0) == unsupported,
                "Reject byte, halfword and doubleword SI command accesses");
    }
    for (const auto offset : std::array{1u, 2u, 3u}) {
        require(bus.read(base + offset, word) == unsupported &&
                    bus.write(base + offset, word, 0) == unsupported,
                "Reject misaligned SI command words");
    }

    constexpr auto unmapped = std::unexpected(GuestBusError::unmapped);
    require(bus.read(base - word, word) == unmapped && bus.write(base - word, word, 0) == unmapped &&
                bus.read(end, word) == unmapped && bus.write(end, word, 0) == unmapped,
            "Leave adjacent SI addresses unmapped");
    constexpr auto crosses_mapping = std::unexpected(GuestBusError::crosses_mapping);
    require(bus.read(end - 2u, word) == crosses_mapping &&
                bus.write(end - 2u, word, 0) == crosses_mapping,
            "Reject words spanning the end of SI command RAM");
    check_words(bus);
}
