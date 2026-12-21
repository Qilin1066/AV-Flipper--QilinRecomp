#include "gekko_processor_interface.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::GekkoProcessorInterface;
using av_flipper::GuestBus;
using av_flipper::GuestBusError;

constexpr auto base = GekkoProcessorInterface::uncached_base;
constexpr auto cause = base + GekkoProcessorInterface::cause_offset;
constexpr auto mask = base + GekkoProcessorInterface::mask_offset;
constexpr auto reset = GekkoProcessorInterface::reset_interrupt;
constexpr auto released = GekkoProcessorInterface::reset_released;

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
    GekkoProcessorInterface pi;
    GuestBus bus;
    require(bus.map_device(base, GekkoProcessorInterface::register_size, pi.device()).has_value(),
            "Map only the two verified interrupt registers");
    require(bus.read(mask, 4) == 0u && bus.read(cause, 4) == released &&
                !pi.external_interrupt_asserted(),
            "No source is pending initially and the reset switch is released");
    require(bus.write(mask, 4, 0xF0).has_value() && bus.read(mask, 4) == 0xF0u &&
                bus.read(cause, 4) == released && !pi.external_interrupt_asserted(),
            "Writing INTMR changes only the mask");
    require(pi.set_interrupt_levels(0x100).has_value() && bus.read(cause, 4) == (released | 0x100u) &&
                !pi.external_interrupt_asserted(),
            "An actual asserted but masked source remains visible without requesting the CPU");
    require(bus.write(mask, 4, 0x100).has_value() && pi.external_interrupt_asserted() &&
                bus.read(cause, 4) == bus.read(cause, 4),
            "Unmasking a live source requests the CPU and reading does not clear it");
    require(pi.set_interrupt_levels(0).has_value() && !pi.external_interrupt_asserted(),
            "The interrupt deasserts when its device lowers the line");

    pi.set_reset_switch_pressed(true);
    require(bus.read(cause, 4) == 0u && !pi.external_interrupt_asserted(),
            "Pressed state is active-low and separate from the reset interrupt latch");
    pi.latch_reset_interrupt();
    require(bus.write(mask, 4, reset).has_value() && bus.read(cause, 4) == reset &&
                pi.external_interrupt_asserted(),
            "An explicit reset event raises the independently maskable reset interrupt");
    pi.set_reset_switch_pressed(false);
    require(bus.read(cause, 4) == (released | reset) && pi.external_interrupt_asserted(),
            "Reset release changes the read-only state without clearing the pending edge");
    require(bus.write(cause, 4, 0).has_value() && pi.external_interrupt_asserted(),
            "A zero acknowledgment does not clear RSW");
    require(bus.write(cause, 4, reset).has_value() && bus.read(cause, 4) == released &&
                !pi.external_interrupt_asserted(),
            "Writing one to RSW acknowledges only its latch");

    require(bus.read(mask, 2) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(mask, 1, 0) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(base + 2, 4) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(base + 8, 4) == std::unexpected(GuestBusError::unmapped),
            "Reject unverified widths, unaligned offsets and adjacent registers");
    require(bus.write(mask, 4, 0x10000) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(cause, 4, 0x10000) == std::unexpected(GuestBusError::unsupported_access) &&
                pi.set_interrupt_levels(reset) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(mask, 4) == reset && bus.read(cause, 4) == released,
            "Rejected writes leave the mask, latch and source status unchanged");
}
