#include "gekko_video_clock.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::GekkoVideoClock;
using av_flipper::GekkoVideoClockRate;
using av_flipper::GuestBus;
using av_flipper::GuestBusError;

constexpr auto clock_register = GekkoVideoClock::uncached_base;

void require(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

} // namespace

int main()
{
    GekkoVideoClock nominal(GekkoVideoClockRate::mhz_27);
    GekkoVideoClock doubled(GekkoVideoClockRate::mhz_54);
    GuestBus nominal_bus;
    GuestBus doubled_bus;

    require(nominal_bus.map_device(clock_register, GekkoVideoClock::register_size, nominal.device()).has_value() &&
                doubled_bus.map_device(clock_register, GekkoVideoClock::register_size, doubled.device()).has_value(),
            "Map the exact clock selection halfword for each rate");
    require(nominal_bus.read(clock_register, 2) == 0u && doubled_bus.read(clock_register, 2) == 1u,
            "VICLK bit zero distinguishes the 27 MHz and 54 MHz clock profiles");
    require(nominal_bus.write(clock_register, 2, 1) == std::unexpected(GuestBusError::unsupported_access) &&
                doubled_bus.write(clock_register, 2, 1) == std::unexpected(GuestBusError::unsupported_access) &&
                nominal_bus.read(clock_register, 2) == 0u && doubled_bus.read(clock_register, 2) == 1u,
            "All writes are unsupported in a fixed clock profile");
    require(nominal_bus.read(clock_register, 1) == std::unexpected(GuestBusError::unsupported_access) &&
                nominal_bus.read(clock_register + 1, 1) == std::unexpected(GuestBusError::unsupported_access) &&
                nominal_bus.read(clock_register + 1, 2) == std::unexpected(GuestBusError::crosses_mapping) &&
                nominal_bus.read(clock_register, 4) == std::unexpected(GuestBusError::crosses_mapping),
            "Reject partial, misaligned and paired register accesses");
    require(nominal_bus.read(clock_register + 2, 2) == std::unexpected(GuestBusError::unmapped) &&
                nominal_bus.read(clock_register - 0x40, 2) == std::unexpected(GuestBusError::unmapped) &&
                nominal_bus.read(clock_register - 0x3C, 2) == std::unexpected(GuestBusError::unmapped),
            "Cable, beam and interrupt registers are outside the mapping");
}
