#include "gekko_dsp_control.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::GekkoDspControl;
using av_flipper::GuestBus;
using av_flipper::GuestBusError;

constexpr auto csr = GekkoDspControl::uncached_base;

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
    GekkoDspControl dsp;
    GuestBus bus;
    require(bus.map_device(csr, GekkoDspControl::register_size, dsp.device()).has_value(),
            "Map just the known DSP control halfword");
    require(bus.read(csr, 2) == 0x0004u && !dsp.interrupt_asserted(),
            "The halted profile starts with no source pending or enabled");
    require(bus.write(csr, 2, 0x0154).has_value() && bus.read(csr, 2) == 0x0154u &&
                !dsp.interrupt_asserted(),
            "Interrupt enables read back without fabricating events");

    require(bus.write(csr, 2, 0x0044).has_value() &&
                dsp.latch_interrupts(0x0088).has_value() && bus.read(csr, 2) == 0x00CCu &&
                !dsp.interrupt_asserted(),
            "Masked pending sources are visible without asserting the PI signal");
    require(dsp.latch_interrupts(0x0020).has_value() && bus.read(csr, 2) == 0x00ECu &&
                dsp.interrupt_asserted(),
            "An enabled pending source asserts the PI signal");
    require(bus.write(csr, 2, 0x0064).has_value() && bus.read(csr, 2) == 0x00CCu &&
                !dsp.interrupt_asserted(),
            "Acknowledge one source while preserving the other latches");
    require(bus.write(csr, 2, 0x0104).has_value() && bus.read(csr, 2) == 0x018Cu &&
                dsp.interrupt_asserted(),
            "Enabling a previously pending source asserts the PI signal");

    for (const auto value : {0x0080u, 0x0085u, 0x0086u, 0x0284u, 0x0484u, 0x0884u, 0x1084u}) {
        require(bus.write(csr, 2, value) == std::unexpected(GuestBusError::unsupported_access) &&
                    bus.read(csr, 2) == 0x018Cu && dsp.interrupt_asserted(),
                "Reject unsupported control operations without acknowledging or masking interrupts");
    }
    require(dsp.latch_interrupts(0x0030) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(csr, 2) == 0x018Cu,
            "An invalid producer event changes no status bits");
    require(bus.write(csr, 2, 0x008C).has_value() && bus.read(csr, 2) == 0x0004u &&
                !dsp.interrupt_asserted(),
            "Acknowledge all remaining sources and remove their enables");

    require(bus.read(csr, 1) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(csr + 1, 1, 0) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(csr + 1, 2, 0) == std::unexpected(GuestBusError::crosses_mapping) &&
                bus.read(csr, 4) == std::unexpected(GuestBusError::crosses_mapping) &&
                bus.read(csr - 6, 2) == std::unexpected(GuestBusError::unmapped) &&
                bus.write(csr + 0x20, 2, 0) == std::unexpected(GuestBusError::unmapped),
            "Reject other access widths and leave mailbox and DMA registers to their own devices");
}
