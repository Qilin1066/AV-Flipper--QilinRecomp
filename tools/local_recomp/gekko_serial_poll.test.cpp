#include "gekko_serial_poll.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::GekkoSerialPoll;
using av_flipper::GuestBus;
using av_flipper::GuestBusError;

constexpr auto poll_register = GekkoSerialPoll::uncached_base;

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
    GekkoSerialPoll poll;
    GuestBus bus;
    require(bus.map_device(poll_register, GekkoSerialPoll::register_size, poll.device()).has_value(),
            "Map the Serial Interface polling word");
    require(bus.read(poll_register, 4) == 0u && bus.write(poll_register, 4, 0).has_value(),
            "The idle profile starts with no poll enabled and accepts clearing timing");

    for (const auto timing : {0x03FF0000u, 0x0000FF00u, 0x03FFFF00u, 0x00530A00u}) {
        require(bus.write(poll_register, 4, timing).has_value() && bus.read(poll_register, 4) == timing,
                "The two timing fields store and read back all documented bits");
    }

    for (const auto unsupported : {0x01u, 0x08u, 0x10u, 0x80u, 0x04000000u, 0x80000000u}) {
        require(bus.write(poll_register, 4, 0x00010200u | unsupported) ==
                    std::unexpected(GuestBusError::unsupported_access) &&
                    bus.read(poll_register, 4) == 0x00530A00u,
                "Reject poll enables, vblank copying and reserved bits before changing timing");
    }
    require(bus.write(poll_register, 4, 0).has_value() && bus.read(poll_register, 4) == 0u,
            "Clearing the register discards both previous timing fields");

    require(bus.read(poll_register, 2) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(poll_register + 1, 2, 0) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(poll_register + 1, 4) == std::unexpected(GuestBusError::crosses_mapping) &&
                bus.write(poll_register + 4, 4, 1) == std::unexpected(GuestBusError::unmapped) &&
                bus.read(poll_register + 8, 4) == std::unexpected(GuestBusError::unmapped),
            "Other access widths, transfer control and status remain inaccessible");
}
