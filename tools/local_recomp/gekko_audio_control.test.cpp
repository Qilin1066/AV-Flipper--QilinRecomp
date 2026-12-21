#include "gekko_audio_control.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::GekkoAudioControl;
using av_flipper::GuestBus;
using av_flipper::GuestBusError;

constexpr auto control = GekkoAudioControl::uncached_base;
constexpr auto stopped = GekkoAudioControl::stopped_profile;
constexpr auto enable = GekkoAudioControl::interrupt_enable;
constexpr auto pending = GekkoAudioControl::interrupt_pending;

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
    GekkoAudioControl audio;
    GuestBus bus;
    require(bus.map_device(control, GekkoAudioControl::register_size, audio.device()).has_value(),
            "Map only the Audio Interface control word");
    require(bus.read(control, 4) == 0x42u && !audio.interrupt_asserted(),
            "The stopped profile starts quiescent at its configured sample rates");
    require(bus.write(control, 4, stopped | enable).has_value() &&
                bus.read(control, 4) == (stopped | enable) && !audio.interrupt_asserted(),
            "Unmasking a quiet source generates no interrupt");
    require(bus.write(control, 4, stopped).has_value(), "Mask the interrupt before a device event");
    audio.latch_interrupt();
    require(bus.read(control, 4) == (stopped | pending) && !audio.interrupt_asserted(),
            "A masked pending interrupt is visible on non-destructive read");
    require(bus.write(control, 4, stopped | enable).has_value() &&
                bus.read(control, 4) == (stopped | enable | pending) && audio.interrupt_asserted(),
            "A mask-only write leaves a pending event latched and can assert the PI signal");

    for (const auto changed : {0x01u, 0x02u, 0x10u, 0x20u, 0x40u, 0x80u, 0x80000000u}) {
        require(bus.write(control, 4, (stopped | pending) ^ changed) ==
                    std::unexpected(GuestBusError::unsupported_access) &&
                    bus.read(control, 4) == (stopped | enable | pending) && audio.interrupt_asserted(),
                "Unsupported changes leave the enable and pending interrupt intact");
    }
    require(bus.write(control, 4, stopped | enable | pending).has_value() &&
                bus.read(control, 4) == (stopped | enable) && !audio.interrupt_asserted(),
            "Writing one clears the interrupt without modifying a separately enabled mask");

    require(bus.read(control, 2) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.write(control + 1, 2, 0) == std::unexpected(GuestBusError::unsupported_access) &&
                bus.read(control + 1, 4) == std::unexpected(GuestBusError::crosses_mapping) &&
                bus.read(control + 4, 4) == std::unexpected(GuestBusError::unmapped) &&
                bus.read(control + 8, 4) == std::unexpected(GuestBusError::unmapped) &&
                bus.write(control + 12, 4, 0) == std::unexpected(GuestBusError::unmapped),
            "Reject other widths and leave volume, sample counter and timing unmapped");
}
