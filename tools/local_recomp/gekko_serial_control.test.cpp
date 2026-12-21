#include "gekko_serial_control.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::GekkoSerialControl;
using av_flipper::GuestBus;
using av_flipper::GuestBusError;

constexpr auto control = GekkoSerialControl::uncached_base;
constexpr auto complete = GekkoSerialControl::transfer_complete;
constexpr auto status = GekkoSerialControl::status_base;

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
    GekkoSerialControl serial;
    GuestBus bus;
    require(bus.map_device(control, GekkoSerialControl::register_size, serial.device()).has_value(),
            "Map the SI communication control word");
    require(bus.read(control, 4) == 0u && bus.write(control, 4, complete).has_value() &&
                bus.read(control, 4) == 0u,
            "The command engine starts idle and acknowledging an empty latch is safe");

    serial.latch_transfer_complete();
    require(bus.read(control, 4) == complete && bus.read(control, 4) == complete,
            "The supplied TC status is observable without clearing on reads");
    for (const auto value : {0u, 1u, complete | 1u, complete | 2u, complete | 0x00010100u,
                             complete | 0x08000000u, complete | 0x10000000u,
                             complete | 0x20000000u, complete | 0x40000000u}) {
        require(bus.write(control, 4, value) == std::unexpected(GuestBusError::unsupported_access) &&
                    bus.read(control, 4) == complete,
                "Reject other command words before clearing TC");
    }
    require(bus.write(control, 4, complete).has_value() && bus.read(control, 4) == 0u,
            "Writing only TC acknowledges that latch and leaves the command engine idle");

    require(bus.read(control, 2) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(control + 1, 2, 0) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(control + 1, 4) == std::unexpected(GuestBusError::crosses_mapping) &&
                bus.read(control - 4, 4) == std::unexpected(GuestBusError::unmapped) &&
                bus.read(status, 4) == std::unexpected(GuestBusError::unmapped),
            "Reject other widths and map status separately");

    require(bus.map_device(status, GekkoSerialControl::register_size, serial.status_device()).has_value(),
            "Map the SI status word separately");
    require(bus.read(status, 4) == 0u && bus.write(status, 4, 0).has_value(),
            "The quiet SI starts without errors and accepts a zero acknowledgment");
    require(serial.latch_errors(0x0F0F0F0F).has_value() && bus.read(status, 4) == 0x0F0F0F0Fu &&
                bus.read(status, 4) == 0x0F0F0F0Fu && bus.read(control, 4) == 0u,
            "External errors latch independently of transfer completion and survive reads");

    for (const auto unsupported : {0x00000010u, 0x00002000u, 0x00400000u, 0x80000000u}) {
        require(bus.write(status, 4, unsupported | 0x0000000F) ==
                    std::unexpected(GuestBusError::unsupported_access) &&
                    bus.read(status, 4) == 0x0F0F0F0Fu,
                "Reject buffer status, reserved bits and copy requests before clearing any errors");
    }
    require(serial.latch_errors(0x80000001) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(status, 4, 0x0F000300).has_value() && bus.read(status, 4) == 0x000F0C0Fu &&
                bus.write(status, 4, 0).has_value() && bus.read(status, 4) == 0x000F0C0Fu,
            "Only valid external events are latched and W1C clears exactly the selected errors");

    require(bus.read(status, 2) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(status + 1, 2, 0) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(status + 1, 4) == std::unexpected(GuestBusError::crosses_mapping) &&
                bus.read(status + 4, 4) == std::unexpected(GuestBusError::unmapped) &&
                bus.write(control + 0x4C, 4, 1) == std::unexpected(GuestBusError::unmapped) &&
                bus.write(control, 4, 1) == std::unexpected(GuestBusError::unsupported_access),
            "Status has exact word accesses and leaves clock lock, command RAM and start inaccessible");
}
