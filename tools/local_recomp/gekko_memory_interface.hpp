#pragma once

#include "guest_bus.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>

namespace av_flipper {

// Flipper MI IRQ mask for a profile without configured protection regions or
// MI fault sources. Memory permission checks and fault delivery belong to the
// memory controller. Only the mask register is exposed by this device.
class GekkoMemoryInterface {
public:
    static constexpr std::uint32_t physical_base = 0x0C00401C;
    static constexpr std::uint32_t uncached_base = 0xCC00401C;
    static constexpr std::uint32_t register_size = 2;
    static constexpr std::uint16_t interrupt_bits = 0x001F;

    std::expected<std::uint64_t, GuestBusError> read(std::uint32_t offset, std::size_t width) const noexcept
    {
        if (offset != 0 || width != register_size) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        return interrupt_mask_;
    }

    std::expected<void, GuestBusError> write(
        std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
    {
        const auto halfword = static_cast<std::uint16_t>(value);
        if (offset != 0 || width != register_size || (halfword & ~interrupt_bits) != 0) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        interrupt_mask_ = halfword;
        return {};
    }

    GuestBusDevice device() noexcept
    {
        return {
            this,
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<GekkoMemoryInterface*>(context)->read(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<GekkoMemoryInterface*>(context)->write(offset, width, value);
            },
        };
    }

private:
    std::uint16_t interrupt_mask_ = 0;
};

} // namespace av_flipper
