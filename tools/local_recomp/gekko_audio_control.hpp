#pragma once

#include "guest_bus.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>

namespace av_flipper {

// AICR for an explicitly stopped stream and idle audio DMA. The configured
// sample-rate fields stay fixed until the streaming and DMA engines exist.
class GekkoAudioControl {
public:
    static constexpr std::uint32_t physical_base = 0x0C006C00;
    static constexpr std::uint32_t uncached_base = 0xCC006C00;
    static constexpr std::uint32_t register_size = 4;
    static constexpr std::uint32_t stream_rate_48khz = 0x02;
    static constexpr std::uint32_t interrupt_enable = 0x04;
    static constexpr std::uint32_t interrupt_pending = 0x08;
    static constexpr std::uint32_t dma_rate_32khz = 0x40;
    static constexpr std::uint32_t stopped_profile = stream_rate_48khz | dma_rate_32khz;

    std::expected<std::uint64_t, GuestBusError> read(std::uint32_t offset, std::size_t width) const noexcept
    {
        if (offset != 0 || width != register_size) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        return stopped_profile | enabled_ | pending_;
    }

    std::expected<void, GuestBusError> write(
        std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
    {
        const auto word = static_cast<std::uint32_t>(value);
        if (offset != 0 || width != register_size ||
            (word & ~(interrupt_enable | interrupt_pending)) != stopped_profile) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        enabled_ = word & interrupt_enable;
        pending_ = pending_ & ~word;
        return {};
    }

    // The caller supplies a latched interrupt from outside this stopped
    // control profile. Bus activity itself never produces an event.
    void latch_interrupt() noexcept { pending_ = interrupt_pending; }

    bool interrupt_asserted() const noexcept { return pending_ != 0 && enabled_ != 0; }

    GuestBusDevice device() noexcept
    {
        return {
            this,
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<GekkoAudioControl*>(context)->read(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<GekkoAudioControl*>(context)->write(offset, width, value);
            },
        };
    }

private:
    std::uint32_t enabled_ = 0;
    std::uint32_t pending_ = 0;
};

} // namespace av_flipper
