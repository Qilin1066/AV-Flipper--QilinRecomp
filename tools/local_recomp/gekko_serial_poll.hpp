#pragma once

#include "guest_bus.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>

namespace av_flipper {

// Serial Interface poll timing configuration for an idle SI. Poll enables
// and vblank output copying require a VI scheduler and actual SI channels.
class GekkoSerialPoll {
public:
    static constexpr std::uint32_t physical_base = 0x0C006430;
    static constexpr std::uint32_t uncached_base = 0xCC006430;
    static constexpr std::uint32_t register_size = 4;
    static constexpr std::uint32_t line_interval_mask = 0x03FF0000;
    static constexpr std::uint32_t polls_per_frame_mask = 0x0000FF00;
    static constexpr std::uint32_t timing_mask = line_interval_mask | polls_per_frame_mask;

    GuestBusDevice device() noexcept
    {
        return {
            this,
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<GekkoSerialPoll*>(context)->read(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<GekkoSerialPoll*>(context)->write(offset, width, value);
            },
        };
    }

private:
    std::expected<std::uint64_t, GuestBusError> read(std::uint32_t offset, std::size_t width) const noexcept
    {
        if (offset != 0 || width != register_size) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        return timing_;
    }

    std::expected<void, GuestBusError> write(
        std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
    {
        const auto word = static_cast<std::uint32_t>(value);
        if (offset != 0 || width != register_size || (word & ~timing_mask) != 0) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        timing_ = word;
        return {};
    }

    std::uint32_t timing_ = 0;
};

} // namespace av_flipper
