#pragma once

#include "guest_bus.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace av_flipper {

// EXI parameters and transfer status with an optional disconnected SP1.
// The empty SP1 profile follows Dolphin's zero immediate readback and models
// only the nominal bit clock. It exposes no other device or DMA paths.
class GekkoExiControl {
public:
    enum class Mode { idle, empty_serial_port };

    explicit GekkoExiControl(Mode mode = Mode::idle) noexcept
    {
        channels_[0].empty_serial_port = mode == Mode::empty_serial_port;
    }

    static constexpr std::array<std::uint32_t, 3> uncached_bases{
        0xCC006800, 0xCC006814, 0xCC006828,
    };
    static constexpr std::uint32_t register_size = 4;
    static constexpr std::uint32_t transfer_control_offset = 0x0C;
    static constexpr std::uint32_t immediate_offset = 0x10;
    static constexpr std::uint32_t device_interrupt = 0x0002;
    static constexpr std::uint32_t transfer_interrupt = 0x0008;
    static constexpr std::uint32_t slot_interrupt = 0x0800;
    static constexpr std::uint32_t slot_present = 0x1000;
    static constexpr std::uint32_t rom_disabled = 0x2000;

    GuestBusDevice device(std::size_t channel) noexcept
    {
        if (channel >= channels_.size()) {
            return {};
        }
        return {
            &channels_[channel],
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<Channel*>(context)->read(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<Channel*>(context)->write(offset, width, value);
            },
        };
    }

    // No transfer has been started, and writes cannot start one.
    static GuestBusDevice transfer_control_device() noexcept
    {
        GuestBusDevice result;
        result.read = [](void*, std::uint32_t offset, std::size_t width)
            -> std::expected<std::uint64_t, GuestBusError> {
            if (offset != 0 || width != register_size) {
                return std::unexpected(GuestBusError::unsupported_access);
            }
            return 0;
        };
        return result;
    }

    GuestBusDevice transfer_control_device(std::size_t channel) noexcept
    {
        if (channel >= channels_.size()) {
            return {};
        }
        if (!channels_[channel].empty_serial_port) {
            return transfer_control_device();
        }
        return {
            &channels_[channel],
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<Channel*>(context)->read_transfer(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<Channel*>(context)->write_transfer(offset, width, value);
            },
        };
    }

    GuestBusDevice immediate_device() noexcept
    {
        if (!channels_[0].empty_serial_port) {
            return {};
        }
        return {
            &channels_[0],
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<Channel*>(context)->read_immediate(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<Channel*>(context)->write_immediate(offset, width, value);
            },
        };
    }

    void advance_cycles(std::uint64_t cycles) noexcept
    {
        auto& port = channels_[0];
        if (port.cycles_remaining == 0) {
            return;
        }
        if (cycles < port.cycles_remaining) {
            port.cycles_remaining -= cycles;
            return;
        }
        port.cycles_remaining = 0;
        port.transfer_control &= ~transfer_start;
        if ((port.transfer_control & transfer_direction_mask) == 0) {
            port.immediate_data = 0;
        }
        port.pending |= transfer_interrupt;
    }

    // The producer supplies an actual interrupt event. The disconnected
    // port produces only the controller's transfer-complete event.
    std::expected<void, GuestBusError> latch_interrupts(std::size_t channel, std::uint32_t bits) noexcept
    {
        if (channel >= channels_.size() || (bits & ~channels_[channel].pending_bits) != 0) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        channels_[channel].pending |= bits;
        return {};
    }

    bool interrupt_asserted() const noexcept
    {
        for (const auto& channel : channels_) {
            if ((channel.pending & (channel.enabled << 1)) != 0) {
                return true;
            }
        }
        return false;
    }

private:
    static constexpr std::uint32_t clock_mask = 0x0070;
    static constexpr std::uint32_t serial_port_select = 0x0200;
    static constexpr std::uint32_t port_parameter_bits = serial_port_select | clock_mask;
    static constexpr std::uint32_t transfer_start = 0x01;
    static constexpr std::uint32_t transfer_write = 0x04;
    static constexpr std::uint32_t transfer_direction_mask = 0x0C;
    static constexpr std::uint32_t transfer_length_mask = 0x30;

    struct Channel {
        std::uint32_t fixed_status;
        std::uint32_t pending_bits;
        std::uint32_t enabled = 0;
        std::uint32_t pending = 0;
        bool empty_serial_port = false;
        std::uint32_t port_parameters = 0;
        std::uint32_t transfer_control = 0;
        std::uint32_t immediate_data = 0;
        std::uint64_t cycles_remaining = 0;

        bool serial_port_selected() const noexcept
        {
            return (port_parameters & serial_port_select) != 0;
        }

        std::expected<std::uint64_t, GuestBusError> read(std::uint32_t offset, std::size_t width) const noexcept
        {
            if (offset != 0 || width != register_size) {
                return std::unexpected(GuestBusError::unsupported_access);
            }
            return fixed_status | enabled | pending | port_parameters;
        }

        std::expected<void, GuestBusError> write(
            std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
        {
            const auto enable_bits = pending_bits >> 1;
            // Channel 0 ROM disable is already latched in this profile.
            // Writing either bit value preserves it until a global reset.
            const auto transfer_parameters = empty_serial_port ? port_parameter_bits : 0u;
            const auto supported_bits = enable_bits | pending_bits | fixed_status | transfer_parameters;
            const auto word = static_cast<std::uint32_t>(value);
            const auto new_port_parameters = word & transfer_parameters;
            const auto clock_selector = (new_port_parameters & clock_mask) >> 4;
            if (offset != 0 || width != register_size || (word & ~supported_bits) != 0 ||
                clock_selector > 5 || (cycles_remaining != 0 && new_port_parameters != port_parameters)) {
                return std::unexpected(GuestBusError::unsupported_access);
            }
            enabled = word & enable_bits;
            pending &= ~word;
            port_parameters = new_port_parameters;
            return {};
        }

        std::expected<std::uint64_t, GuestBusError> read_transfer(
            std::uint32_t offset, std::size_t width) const noexcept
        {
            if (offset != 0 || width != register_size) {
                return std::unexpected(GuestBusError::unsupported_access);
            }
            return transfer_control;
        }

        std::expected<void, GuestBusError> write_transfer(
            std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
        {
            constexpr auto supported = transfer_start | transfer_write | transfer_length_mask;
            const auto word = static_cast<std::uint32_t>(value);
            if (offset != 0 || width != register_size || (word & ~supported) != 0 ||
                !serial_port_selected() || cycles_remaining != 0) {
                return std::unexpected(GuestBusError::unsupported_access);
            }
            transfer_control = word;
            if ((word & transfer_start) != 0) {
                const auto clock_mhz = 1u << ((port_parameters & clock_mask) >> 4);
                const auto bytes = ((word & transfer_length_mask) >> 4) + 1;
                // Round the nominal 486 MHz CPU-cycle count up on a partial cycle.
                cycles_remaining = (bytes * 8u * 486u + clock_mhz - 1) / clock_mhz;
            }
            return {};
        }

        std::expected<std::uint64_t, GuestBusError> read_immediate(
            std::uint32_t offset, std::size_t width) const noexcept
        {
            if (offset != 0 || width != register_size || !serial_port_selected()) {
                return std::unexpected(GuestBusError::unsupported_access);
            }
            return immediate_data;
        }

        std::expected<void, GuestBusError> write_immediate(
            std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
        {
            if (offset != 0 || width != register_size || !serial_port_selected() || cycles_remaining != 0) {
                return std::unexpected(GuestBusError::unsupported_access);
            }
            immediate_data = static_cast<std::uint32_t>(value);
            return {};
        }
    };

    static constexpr auto common_pending = device_interrupt | transfer_interrupt;
    std::array<Channel, uncached_bases.size()> channels_{{
        {rom_disabled, common_pending | slot_interrupt},
        {0, common_pending | slot_interrupt},
        {0, common_pending},
    }};
};

} // namespace av_flipper
