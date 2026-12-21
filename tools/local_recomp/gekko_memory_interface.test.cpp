#include "gekko_memory_interface.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::GekkoMemoryInterface;
using av_flipper::GuestBus;
using av_flipper::GuestBusError;

constexpr auto mask = GekkoMemoryInterface::uncached_base;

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
    GekkoMemoryInterface mi;
    GuestBus bus;
    require(bus.map_device(mask, GekkoMemoryInterface::register_size, mi.device()).has_value(),
            "Map only the MI mask register");
    require(bus.read(mask, 2) == 0u && bus.write(mask, 2, 0).has_value(),
            "The quiet profile starts masked and accepts a halfword mask clear");

    for (const auto value : {0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x1Fu}) {
        require(bus.write(mask, 2, value).has_value() && bus.read(mask, 2) == value,
                "Each interrupt mask bit can be set and read independently");
    }

    require(bus.write(mask, 2, 0x0021) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(mask, 2, 0x8000) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(mask, 2) == 0x1Fu,
            "Reserved mask bits are rejected without mutating the register");
    require(bus.write(mask, 2, 0).has_value() && bus.read(mask, 2) == 0u,
            "A halfword write replaces the mask");

    require(bus.read(mask, 1) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(mask + 1, 1, 0) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(mask + 1, 2, 0) == std::unexpected(GuestBusError::crosses_mapping) &&
                bus.read(mask, 4) == std::unexpected(GuestBusError::crosses_mapping),
            "Reject unsupported widths, misalignment, and combined mask and cause accesses");
    require(bus.read(mask + 2, 2) == std::unexpected(GuestBusError::unmapped) &&
                bus.write(mask - 0xCu, 2, 0) == std::unexpected(GuestBusError::unmapped),
            "Cause and protection mode remain outside the device mapping");
}
