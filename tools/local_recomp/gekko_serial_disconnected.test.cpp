#include "gekko_serial_control.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::GekkoSerialControl;
using av_flipper::GuestBus;
using av_flipper::GuestBusError;

constexpr auto control = GekkoSerialControl::uncached_base;
constexpr auto status = GekkoSerialControl::status_base;
constexpr std::uint32_t tc_pending = 0x80000000;
constexpr std::uint32_t tc_mask = 0x40000000;
constexpr std::uint32_t comerr = 0x20000000;
constexpr std::uint32_t read_pending = 0x10000000;
constexpr std::uint32_t read_mask = 0x08000000;
constexpr std::uint32_t start = 1;
constexpr std::uint32_t port_two_no_reply = 0x00000800;
constexpr std::uint32_t port_three_no_reply = 0x00000008;

void require(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

struct Fixture {
    GekkoSerialControl serial{GekkoSerialControl::Mode::disconnected};
    GuestBus bus;

    Fixture()
    {
        require(bus.map_device(control, GekkoSerialControl::register_size, serial.device()).has_value() &&
                    bus.map_device(status, GekkoSerialControl::register_size, serial.status_device()).has_value(),
                "Map the disconnected SI control and status words");
    }
};

void check_completion_and_masks()
{
    Fixture fixture;
    auto& serial = fixture.serial;
    auto& bus = fixture.bus;
    constexpr std::uint32_t config = (3u << 16) | (7u << 8) | (2u << 1);
    constexpr std::uint64_t part = 9'720;  // 20 us at 486 cycles/us.
    constexpr std::uint64_t delay = 92'340;  // 25 outgoing bits plus timeout = 190 us.

    require(bus.read(control, 4) == 0u && bus.read(status, 4) == 0u && !serial.interrupt_asserted(),
            "Start with no serial events pending");
    require(bus.write(control, 4, config | read_mask | comerr | read_pending).has_value() &&
                bus.read(control, 4) == (config | read_mask) && !serial.interrupt_asserted(),
            "Store the read-status mask and ignore writes to the two read-only flags");
    require(bus.write(control, 4, config | read_mask | start).has_value() &&
                bus.read(control, 4) == (config | read_mask | start) && bus.read(status, 4) == 0u &&
                !serial.interrupt_asserted(),
            "Start the transaction with busy visible and no error yet");
    serial.advance_cycles(part);

    require(bus.write(control, 4, config | tc_mask | tc_pending).has_value() &&
                bus.read(control, 4) == (config | tc_mask | start) && !serial.interrupt_asserted(),
            "Allow a mask update and completion acknowledgment during the same busy transfer");
    require(bus.write(control, 4, config | read_mask).has_value() &&
                bus.read(control, 4) == (config | read_mask | start),
            "Allow further mask changes without clearing busy");

    constexpr auto unsupported = std::unexpected(GuestBusError::unsupported_access);
    for (const auto change : std::array{start, 1u << 16, 1u << 8, 1u << 1}) {
        require(bus.write(control, 4, (config ^ change) | tc_mask) == unsupported &&
                    bus.read(control, 4) == (config | read_mask | start),
                "Reject restart and each transfer-parameter change without applying other writes");
    }

    serial.advance_cycles(delay - part - 1);
    require(bus.read(control, 4) == (config | read_mask | start) && bus.read(status, 4) == 0u &&
                !serial.interrupt_asserted(),
            "No completion one cycle before the disconnected transfer deadline");
    serial.advance_cycles(1);
    require(bus.read(control, 4) == (config | read_mask | tc_pending | comerr) &&
                bus.read(status, 4) == port_two_no_reply && !serial.interrupt_asserted(),
            "Complete exactly at the deadline with COMERR and only the selected port's NOREP");

    require(bus.write(control, 4, config | read_mask | tc_mask).has_value() &&
                bus.read(control, 4) == (config | read_mask | tc_mask | tc_pending | comerr) &&
                serial.interrupt_asserted(),
            "Unmask an already pending TC interrupt without acknowledging it");
    require(bus.write(control, 4, config | read_mask).has_value() && !serial.interrupt_asserted() &&
                bus.read(control, 4) == (config | read_mask | tc_pending | comerr),
            "Mask the TC interrupt without clearing its pending state");
    require(bus.write(control, 4, config | read_mask | tc_mask | tc_pending).has_value(),
            "Acknowledge TC while enabling its interrupt mask");
    const auto acknowledged = bus.read(control, 4);
    require(acknowledged && (*acknowledged & tc_pending) == 0u && !serial.interrupt_asserted() &&
                bus.read(status, 4) == port_two_no_reply,
            "Acknowledge TC independently of the port error");
    require(bus.write(status, 4, port_three_no_reply).has_value() &&
                bus.read(status, 4) == port_two_no_reply &&
                bus.write(status, 4, port_two_no_reply).has_value() && bus.read(status, 4) == 0u,
            "SISR write-one-to-clear affects only the selected error bits");
    const auto idle = bus.read(control, 4);
    serial.advance_cycles(delay);
    require(idle && bus.read(control, 4) == idle && bus.read(status, 4) == 0u &&
                !serial.interrupt_asserted(),
            "An idle disconnected port does not generate later events");
}

void check_zero_length_encoding()
{
    Fixture fixture;
    auto& serial = fixture.serial;
    auto& bus = fixture.bus;
    constexpr std::uint32_t config = (3u << 1) | tc_mask;
    // Zero output length encodes 128 bytes: 1,025 bits * 5 us + 65 us.
    constexpr std::uint64_t delay = 2'522'340;

    require(bus.write(control, 4, config | start).has_value(),
            "Start a transfer with length fields encoded as zero");
    serial.advance_cycles(delay - 1);
    require(bus.read(control, 4) == (config | start) &&
                bus.read(status, 4) == 0u && !serial.interrupt_asserted(),
            "Zero output length remains busy for the 128-byte transfer");
    serial.advance_cycles(1);
    require(bus.read(control, 4) == (config | tc_pending | comerr) &&
                bus.read(status, 4) == port_three_no_reply && serial.interrupt_asserted(),
            "The 128-byte no-reply transfer completes at the deadline and requests the enabled TC interrupt");
}

} // namespace

int main()
{
    check_completion_and_masks();
    check_zero_length_encoding();
}
