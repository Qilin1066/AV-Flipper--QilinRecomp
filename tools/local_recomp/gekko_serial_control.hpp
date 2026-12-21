#pragma once

#include "guest_bus.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>

namespace av_flipper {

// SICOMCSR and SISR for either an idle SI or an SI with all ports unplugged.
class GekkoSerialControl {
public:
    static constexpr std::uint32_t physical_base = 0x0C006434;
    static constexpr std::uint32_t uncached_base = 0xCC006434;
    static constexpr std::uint32_t status_base = 0xCC006438;
    static constexpr std::uint32_t register_size = 4;
    static constexpr std::uint32_t transfer_complete = 0x80000000;
    static constexpr std::uint32_t status_error_bits = 0x0F0F0F0F;

    enum class Mode { idle, disconnected };

    explicit GekkoSerialControl(Mode mode = Mode::idle) noexcept : mode_(mode) {}

    void advance_cycles(std::uint64_t cycles) noexcept
    {
        if (cycles_remaining_ == 0) {
            return;
        }
        if (cycles < cycles_remaining_) {
            cycles_remaining_ -= cycles;
            return;
        }
        cycles_remaining_ = 0;
        const auto channel = (configuration_ & channel_bits) >> 1;
        status_errors_ |= 0x08000000u >> (8u * channel);
        communication_error_ = true;
        transfer_complete_pending_ = true;
    }

    bool interrupt_asserted() const noexcept
    {
        return transfer_complete_pending_ && (configuration_ & transfer_complete_mask) != 0;
    }

    // The caller supplies a transfer-complete event from outside this profile.
    // No guest access to this device can generate such an event.
    void latch_transfer_complete() noexcept { transfer_complete_pending_ = true; }

    std::expected<void, GuestBusError> latch_errors(std::uint32_t bits) noexcept
    {
        if ((bits & ~status_error_bits) != 0) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        status_errors_ |= bits;
        return {};
    }

    GuestBusDevice device() noexcept
    {
        return {
            this,
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<GekkoSerialControl*>(context)->read(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<GekkoSerialControl*>(context)->write(offset, width, value);
            },
        };
    }

    GuestBusDevice status_device() noexcept
    {
        return {
            this,
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<GekkoSerialControl*>(context)->read_status(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<GekkoSerialControl*>(context)->write_status(offset, width, value);
            },
        };
    }

private:
    static constexpr std::uint32_t start_bit = 1;
    static constexpr std::uint32_t channel_bits = 0x00000006;
    static constexpr std::uint32_t length_bits = 0x007F7F00;
    static constexpr std::uint32_t transfer_parameters = channel_bits | length_bits;
    static constexpr std::uint32_t receive_status_mask = 0x08000000;
    static constexpr std::uint32_t receive_status = 0x10000000;
    static constexpr std::uint32_t communication_error = 0x20000000;
    static constexpr std::uint32_t transfer_complete_mask = 0x40000000;
    static constexpr std::uint32_t writable_configuration =
        transfer_parameters | receive_status_mask | transfer_complete_mask;

    static std::uint64_t no_response_cycles(std::uint32_t configuration) noexcept
    {
        const auto output_length = (configuration >> 16) & 0x7Fu;
        const auto output_bytes = output_length == 0 ? 128u : output_length;
        constexpr std::uint64_t cycles_per_microsecond = 486;
        // Approximate the wire time, including its stop bit, plus a response timeout.
        return ((8u * output_bytes + 1u) * 5u + 65u) * cycles_per_microsecond;
    }

    std::expected<std::uint64_t, GuestBusError> read(std::uint32_t offset, std::size_t width) const noexcept
    {
        if (offset != 0 || width != register_size) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        return configuration_ | (cycles_remaining_ != 0 ? start_bit : 0) |
               (communication_error_ ? communication_error : 0) |
               (transfer_complete_pending_ ? transfer_complete : 0);
    }

    std::expected<void, GuestBusError> write(
        std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
    {
        const auto word = static_cast<std::uint32_t>(value);
        if (offset != 0 || width != register_size) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        if (mode_ == Mode::idle) {
            if (word != transfer_complete) {
                return std::unexpected(GuestBusError::unsupported_access);
            }
        } else {
            constexpr auto supported = writable_configuration | transfer_complete | start_bit |
                                       communication_error | receive_status;
            const bool start = (word & start_bit) != 0;
            const auto configuration = word & writable_configuration;
            if ((word & ~supported) != 0 ||
                (cycles_remaining_ != 0 && (start || ((configuration ^ configuration_) & transfer_parameters) != 0))) {
                return std::unexpected(GuestBusError::unsupported_access);
            }
            configuration_ = configuration;
            if (start) {
                cycles_remaining_ = no_response_cycles(configuration);
            }
        }
        if ((word & transfer_complete) != 0) {
            transfer_complete_pending_ = false;
        }
        return {};
    }

    std::expected<std::uint64_t, GuestBusError> read_status(
        std::uint32_t offset, std::size_t width) const noexcept
    {
        if (offset != 0 || width != register_size) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        return status_errors_;
    }

    std::expected<void, GuestBusError> write_status(
        std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
    {
        const auto word = static_cast<std::uint32_t>(value);
        if (offset != 0 || width != register_size || (word & ~status_error_bits) != 0) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        status_errors_ &= ~word;
        return {};
    }

    Mode mode_;
    std::uint64_t cycles_remaining_ = 0;
    std::uint32_t configuration_ = 0;
    std::uint32_t status_errors_ = 0;
    bool transfer_complete_pending_ = false;
    bool communication_error_ = false;
};

} // namespace av_flipper
