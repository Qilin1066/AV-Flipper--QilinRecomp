#pragma once

#include "guest_bus.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>

namespace av_flipper {

// DSPCSR for an explicitly halted DSP and idle DMA engines. A device model
// may supply pending interrupt events. DSP execution, reset, and DMA control
// require their respective backends.
class GekkoDspControl {
public:
    static constexpr std::uint32_t physical_base = 0x0C00500A;
    static constexpr std::uint32_t uncached_base = 0xCC00500A;
    static constexpr std::uint32_t register_size = 2;
    static constexpr std::uint16_t halt = 0x0004;
    static constexpr std::uint16_t audio_dma_interrupt = 0x0008;
    static constexpr std::uint16_t aram_interrupt = 0x0020;
    static constexpr std::uint16_t dsp_interrupt = 0x0080;
    static constexpr std::uint16_t pending_bits = audio_dma_interrupt | aram_interrupt | dsp_interrupt;
    static constexpr std::uint16_t enable_bits = pending_bits << 1;

    std::expected<std::uint64_t, GuestBusError> read(std::uint32_t offset, std::size_t width) const noexcept
    {
        if (offset != 0 || width != register_size) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        return halt | pending_ | enabled_;
    }

    std::expected<void, GuestBusError> write(
        std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
    {
        constexpr auto supported = halt | pending_bits | enable_bits;
        const auto halfword = static_cast<std::uint16_t>(value);
        if (offset != 0 || width != register_size || (halfword & halt) == 0 ||
            (halfword & ~supported) != 0) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        enabled_ = halfword & enable_bits;
        pending_ = pending_ & ~halfword;
        return {};
    }

    std::expected<void, GuestBusError> latch_interrupts(std::uint16_t bits) noexcept
    {
        if ((bits & ~pending_bits) != 0) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        pending_ = pending_ | bits;
        return {};
    }

    bool interrupt_asserted() const noexcept { return (pending_ & (enabled_ >> 1)) != 0; }

    GuestBusDevice device() noexcept
    {
        return {
            this,
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<GekkoDspControl*>(context)->read(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<GekkoDspControl*>(context)->write(offset, width, value);
            },
        };
    }

private:
    std::uint16_t pending_ = 0;
    std::uint16_t enabled_ = 0;
};

} // namespace av_flipper
