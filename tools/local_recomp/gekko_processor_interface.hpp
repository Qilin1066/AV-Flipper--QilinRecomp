#pragma once

#include "guest_bus.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>

namespace av_flipper {

// The Flipper PI interrupt cause and mask registers. Sources are quiescent and
// disarmed at construction, with the reset switch released. Device models own
// their interrupt lines and CPU delivery owns scheduling and exception entry.
class GekkoProcessorInterface {
public:
    static constexpr std::uint32_t physical_base = 0x0C003000;
    static constexpr std::uint32_t uncached_base = 0xCC003000;
    static constexpr std::uint32_t register_size = 8;
    static constexpr std::uint32_t cause_offset = 0;
    static constexpr std::uint32_t mask_offset = 4;
    static constexpr std::uint32_t interrupt_bits = 0x00003FFF;
    static constexpr std::uint32_t reset_interrupt = 1u << 1;
    static constexpr std::uint32_t serial_interrupt = 1u << 3;
    static constexpr std::uint32_t expansion_interrupt = 1u << 4;
    static constexpr std::uint32_t reset_released = 1u << 16;

    std::expected<std::uint64_t, GuestBusError> read(std::uint32_t offset, std::size_t width) const noexcept
    {
        if (width != 4) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        if (offset == cause_offset) {
            return interrupt_causes() | (reset_pressed_ ? 0 : reset_released);
        }
        if (offset == mask_offset) {
            return interrupt_mask_;
        }
        return std::unexpected(GuestBusError::unsupported_access);
    }

    std::expected<void, GuestBusError> write(
        std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
    {
        if (width != 4) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        const auto word = static_cast<std::uint32_t>(value);
        if (offset == mask_offset && (word & ~interrupt_bits) == 0) {
            interrupt_mask_ = word;
            return {};
        }
        // The Flipper Linux driver documents PI-level write-one acknowledgment
        // for RSW. Other sources are controlled by their own device registers.
        if (offset == cause_offset && (word & ~reset_interrupt) == 0) {
            if ((word & reset_interrupt) != 0) {
                reset_pending_ = false;
            }
            return {};
        }
        return std::unexpected(GuestBusError::unsupported_access);
    }

    std::expected<void, GuestBusError> set_interrupt_levels(std::uint32_t active) noexcept
    {
        constexpr auto level_bits = interrupt_bits & ~reset_interrupt;
        if ((active & ~level_bits) != 0) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        active_levels_ = active;
        return {};
    }

    void set_serial_interrupt(bool asserted) noexcept
    {
        set_level(serial_interrupt, asserted);
    }

    void set_expansion_interrupt(bool asserted) noexcept
    {
        set_level(expansion_interrupt, asserted);
    }

    // The caller supplies the electrical switch level and any generated edge
    // separately. The level is visible in INTSR but does not enter INTMR.
    void set_reset_switch_pressed(bool pressed) noexcept { reset_pressed_ = pressed; }
    void latch_reset_interrupt() noexcept { reset_pending_ = true; }

    bool external_interrupt_asserted() const noexcept
    {
        return (interrupt_causes() & interrupt_mask_) != 0;
    }

    GuestBusDevice device() noexcept
    {
        return {
            this,
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<GekkoProcessorInterface*>(context)->read(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<GekkoProcessorInterface*>(context)->write(offset, width, value);
            },
        };
    }

private:
    void set_level(std::uint32_t mask, bool asserted) noexcept
    {
        active_levels_ = asserted ? active_levels_ | mask : active_levels_ & ~mask;
    }

    std::uint32_t interrupt_causes() const noexcept
    {
        return active_levels_ | (reset_pending_ ? reset_interrupt : 0);
    }

    std::uint32_t interrupt_mask_ = 0;
    std::uint32_t active_levels_ = 0;
    bool reset_pressed_ = false;
    bool reset_pending_ = false;
};

} // namespace av_flipper
