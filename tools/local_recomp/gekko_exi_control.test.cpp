#include "gekko_exi_control.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::GekkoExiControl;
using av_flipper::GuestBus;
using av_flipper::GuestBusError;

constexpr auto exi0 = GekkoExiControl::uncached_bases[0];
constexpr auto exi1 = GekkoExiControl::uncached_bases[1];
constexpr auto exi2 = GekkoExiControl::uncached_bases[2];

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
    GekkoExiControl exi;
    GuestBus bus;
    for (std::size_t channel = 0; channel < GekkoExiControl::uncached_bases.size(); ++channel) {
        require(bus.map_device(GekkoExiControl::uncached_bases[channel],
                               GekkoExiControl::register_size, exi.device(channel)).has_value(),
                "Map exactly one parameter word per EXI channel");
    }
    require(exi.device(3).read == nullptr && exi.device(3).write == nullptr,
            "An invalid channel does not expose a device");
    require(bus.read(exi0, 4) == 0x2000u && bus.read(exi1, 4) == 0u &&
                bus.read(exi2, 4) == 0u && !exi.interrupt_asserted(),
            "Start with ROM state locked, empty slots and no pending interrupts");

    require(bus.write(exi0, 4, 0).has_value() && bus.read(exi0, 4) == 0x2000u,
            "An all-zero mask write leaves the ROM disabled");
    require(bus.write(exi0, 4, 0x0405).has_value() &&
                bus.write(exi1, 4, 0x0405).has_value() && bus.write(exi2, 4, 0x0005).has_value() &&
                bus.read(exi0, 4) == 0x2405u && bus.read(exi1, 4) == 0x0405u &&
                bus.read(exi2, 4) == 0x0005u && !exi.interrupt_asserted(),
            "Each channel retains only its supported enables and creates no events");
    require(bus.write(exi1, 4, 0).has_value() &&
                exi.latch_interrupts(1, 0x0800).has_value() && bus.read(exi1, 4) == 0x0800u &&
                !exi.interrupt_asserted(),
            "A supplied slot edge is visible independently of slot presence and its mask");
    require(bus.write(exi1, 4, 0x0400).has_value() && bus.read(exi1, 4) == 0x0C00u &&
                exi.interrupt_asserted(),
            "Unmasking a pending source asserts the interrupt line");
    require(exi.latch_interrupts(0, 0x000A).has_value() && bus.read(exi0, 4) == 0x240Fu &&
                bus.write(exi1, 4, 0x0C00).has_value() && bus.read(exi1, 4) == 0x0400u &&
                exi.interrupt_asserted(),
            "Acknowledging one channel leaves another channel pending");
    require(bus.write(exi0, 4, 0x2407).has_value() && bus.read(exi0, 4) == 0x240Du &&
                bus.read(exi2, 4) == 0x0005u && exi.interrupt_asserted(),
            "W1C clears only the written latch and preserves other channels");
    require(bus.write(exi0, 4, 0x240D).has_value() && bus.read(exi0, 4) == 0x2405u &&
                !exi.interrupt_asserted(),
            "Clearing the final pending source deasserts the interrupt line");

    require(exi.latch_interrupts(2, 0x0800) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(exi2, 4, 0x0404) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(exi2, 4, 0x0804) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(exi2, 4) == 0x0005u,
            "Channel 2 has no external slot status, mask or events");
    require(exi.latch_interrupts(0, 0x0002).has_value(), "Latch a device event before invalid writes");
    for (const auto value : {0x2417u, 0x2487u, 0x3407u, 0x6407u}) {
        require(bus.write(exi0, 4, value) == std::unexpected(GuestBusError::unsupported_access) &&
                    bus.read(exi0, 4) == 0x2407u && exi.interrupt_asserted(),
                "Reject clock, selection, presence and reserved writes before mutation");
    }
    require(bus.write(exi1, 4, 0x2000) == std::unexpected(GuestBusError::unsupported_access),
            "Channel 1 cannot set the channel 0 ROM state");
    require(bus.read(exi0, 2) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(exi0 + 1, 4) == std::unexpected(GuestBusError::crosses_mapping),
            "Parameter accesses must fit the exact 32-bit word");

    for (const auto base : GekkoExiControl::uncached_bases) {
        const auto control = base + GekkoExiControl::transfer_control_offset;
        require(bus.map_device(control, GekkoExiControl::register_size,
                               GekkoExiControl::transfer_control_device()).has_value(),
                "Map each transfer control word independently");
        require(bus.read(control, 4) == 0u &&
                    bus.write(control, 4, 0) == std::unexpected(GuestBusError::unsupported_access) &&
                    bus.write(control, 4, 1) == std::unexpected(GuestBusError::unsupported_access) &&
                    bus.read(control, 4) == 0u,
                "A read observes idle and no write can start or configure a transfer");
        require(bus.read(control, 2) == std::unexpected(GuestBusError::unsupported_access) &&
                    bus.read(control + 1, 4) == std::unexpected(GuestBusError::crosses_mapping) &&
                    bus.read(base + 4, 4) == std::unexpected(GuestBusError::unmapped) &&
                    bus.write(base + 8, 4, 0) == std::unexpected(GuestBusError::unmapped) &&
                    bus.read(base + 16, 4) == std::unexpected(GuestBusError::unmapped),
                "Reject other widths and leave transfer address, length and data unmapped");
    }

    GekkoExiControl serial_port(GekkoExiControl::Mode::empty_serial_port);
    GuestBus serial_bus;
    constexpr auto control0 = exi0 + GekkoExiControl::transfer_control_offset;
    constexpr auto control1 = exi1 + GekkoExiControl::transfer_control_offset;
    constexpr auto data0 = exi0 + GekkoExiControl::immediate_offset;
    constexpr auto select = 0x0200u;
    constexpr auto clock_32mhz = 0x0050u;
    constexpr auto tc_enable = 0x0004u;
    constexpr auto tc = GekkoExiControl::transfer_interrupt;
    constexpr auto rom_disabled = GekkoExiControl::rom_disabled;
    constexpr auto payload = 0xA7C35129u;

    require(serial_bus.map_device(exi0, GekkoExiControl::register_size, serial_port.device(0)).has_value() &&
                serial_bus.map_device(control0, GekkoExiControl::register_size,
                                      serial_port.transfer_control_device(0)).has_value() &&
                serial_bus.map_device(control1, GekkoExiControl::register_size,
                                      serial_port.transfer_control_device(1)).has_value() &&
                serial_bus.map_device(data0, GekkoExiControl::register_size,
                                      serial_port.immediate_device()).has_value(),
            "Map the opt-in port independently from the other idle channels");
    require(serial_bus.read(control0, 4) == 0u && serial_bus.read(control1, 4) == 0u &&
                serial_bus.write(control1, 4, 1) == std::unexpected(GuestBusError::unsupported_access) &&
                serial_bus.read(data0, 4) == std::unexpected(GuestBusError::unsupported_access) &&
                serial_bus.write(control0, 4, 1) == std::unexpected(GuestBusError::unsupported_access),
            "Keep other channels idle and require the external port to be selected");

    for (const auto invalid : {0x80u, 0x130u, 0x280u, 0x300u, 0x260u, 0x270u}) {
        require(serial_bus.write(exi0, 4, invalid) == std::unexpected(GuestBusError::unsupported_access) &&
                    serial_bus.read(exi0, 4) == rom_disabled,
                "Reject other devices, combined selection and reserved clock dividers");
    }
    for (const auto clock_setting : {0x00u, 0x10u, 0x20u, 0x30u, 0x40u, 0x50u}) {
        require(serial_bus.write(exi0, 4, select | clock_setting).has_value() &&
                    serial_bus.read(exi0, 4) == (rom_disabled | select | clock_setting),
                "Read back CS2 and every valid divider while keeping the fixed ROM state");
    }
    require(serial_bus.write(data0, 4, payload).has_value() && serial_bus.read(data0, 4) == payload,
            "An aligned CPU write stores the immediate data in guest word order");
    for (const auto invalid : {0x03u, 0x09u, 0x0Du, 0x41u}) {
        require(serial_bus.write(control0, 4, invalid) == std::unexpected(GuestBusError::unsupported_access) &&
                    serial_bus.read(control0, 4) == 0u && serial_bus.read(data0, 4) == payload,
                "Reject DMA, bidirectional and reserved controls before starting");
    }

    require(serial_bus.write(control0, 4, 0x05).has_value() && serial_bus.read(control0, 4) == 0x05u,
            "Start a one-byte immediate write with the high byte in the first lane");
    require(serial_bus.write(data0, 4, 0) == std::unexpected(GuestBusError::unsupported_access) &&
                serial_bus.write(control0, 4, 1) == std::unexpected(GuestBusError::unsupported_access) &&
                serial_bus.write(exi0, 4, 0) == std::unexpected(GuestBusError::unsupported_access),
            "Reject concurrent DATA writes, transfer starts and deselection while busy");
    serial_port.advance_cycles(121);
    require(serial_bus.read(control0, 4) == 0x05u &&
                serial_bus.read(exi0, 4) == (rom_disabled | select | clock_32mhz) &&
                !serial_port.interrupt_asserted(),
            "A 32 MHz byte is still busy at 121 CPU cycles");
    serial_port.advance_cycles(1);
    require(serial_bus.read(control0, 4) == 0x04u && serial_bus.read(data0, 4) == payload &&
                serial_bus.read(exi0, 4) == (rom_disabled | select | clock_32mhz | tc) &&
                !serial_port.interrupt_asserted(),
            "At 122 cycles the absent device consumes nothing and masked TC still latches");
    require(serial_bus.write(exi0, 4, select | tc_enable).has_value() && serial_port.interrupt_asserted() &&
                serial_bus.write(exi0, 4, select | tc_enable | tc).has_value() &&
                !serial_port.interrupt_asserted(),
            "Enabling a pending TC asserts the line and W1C clears it");

    require(serial_bus.write(control0, 4, 0x31).has_value(), "Start a four-byte read at 1 MHz");
    serial_port.advance_cycles(15551);
    require(serial_bus.read(control0, 4) == 0x31u && serial_bus.read(data0, 4) == payload &&
                !serial_port.interrupt_asserted(),
            "Readback and completion change only when the last bit has elapsed");
    serial_port.advance_cycles(1);
    require(serial_bus.read(control0, 4) == 0x30u && serial_bus.read(data0, 4) == 0u &&
                serial_bus.read(exi0, 4) == (rom_disabled | select | tc_enable | tc) &&
                serial_port.interrupt_asserted(),
            "A completed read has zero empty-port bytes and latches only TC");
    for (const auto length : {2u, 3u}) {
        const auto command = ((length - 1u) << 4) | 0x05u;
        require(serial_bus.write(exi0, 4, select | tc).has_value() &&
                    serial_bus.write(control0, 4, command).has_value(),
                "Start a two- or three-byte write at 1 MHz");
        serial_port.advance_cycles(3888u * length - 1u);
        require(serial_bus.read(control0, 4) == command, "Transfer remains busy before its final cycle");
        serial_port.advance_cycles(1);
        require(serial_bus.read(control0, 4) == (command & ~1u) &&
                    serial_bus.read(exi0, 4) == (rom_disabled | select | tc),
                "A two- or three-byte write also completes at its configured bit rate");
    }
    require(serial_bus.write(exi0, 4, tc).has_value() && serial_bus.read(exi0, 4) == rom_disabled &&
                serial_bus.read(data0, 4) == std::unexpected(GuestBusError::unsupported_access) &&
                serial_bus.read(data0, 2) == std::unexpected(GuestBusError::unsupported_access) &&
                serial_bus.read(exi0 + 4, 4) == std::unexpected(GuestBusError::unmapped),
            "Deselect without clearing the fixed ROM state or mapping the DMA path");
}
