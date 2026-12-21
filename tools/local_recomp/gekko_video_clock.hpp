#pragma once

#include "guest_bus.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>

namespace av_flipper {

enum class GekkoVideoClockRate : std::uint16_t {
    mhz_27 = 0,
    mhz_54 = 1,
};

// Readback of a fixed VICLK selection. A scanout backend is required to
// expose clock changes, beam counters, and video interrupts.
class GekkoVideoClock {
public:
    static constexpr std::uint32_t physical_base = 0x0C00206C;
    static constexpr std::uint32_t uncached_base = 0xCC00206C;
    static constexpr std::uint32_t register_size = 2;

    explicit GekkoVideoClock(GekkoVideoClockRate rate) noexcept : rate_(rate) {}

    GuestBusDevice device() noexcept
    {
        GuestBusDevice result;
        result.context = this;
        result.read = [](void* context, std::uint32_t offset, std::size_t width) {
            return static_cast<GekkoVideoClock*>(context)->read(offset, width);
        };
        return result;
    }

private:
    std::expected<std::uint64_t, GuestBusError> read(std::uint32_t offset, std::size_t width) const noexcept
    {
        if (offset != 0 || width != register_size) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        return static_cast<std::uint16_t>(rate_);
    }

    const GekkoVideoClockRate rate_;
};

} // namespace av_flipper
