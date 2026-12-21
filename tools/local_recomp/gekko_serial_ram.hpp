#pragma once

#include "guest_bus.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace av_flipper {

// The CPU accesses the SI communication buffer as aligned big-endian words.
class GekkoSerialRam {
public:
    static constexpr std::uint32_t uncached_base = 0xCC006480;
    static constexpr std::size_t register_size = 128;

    GuestBusDevice device() noexcept
    {
        return {
            this,
            [](void* context, std::uint32_t offset, std::size_t width) {
                return static_cast<GekkoSerialRam*>(context)->read(offset, width);
            },
            [](void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) {
                return static_cast<GekkoSerialRam*>(context)->write(offset, width, value);
            },
        };
    }

private:
    static constexpr std::size_t word_size = sizeof(std::uint32_t);

    static bool valid_word(std::uint32_t offset, std::size_t width) noexcept
    {
        return width == word_size && offset % word_size == 0 && offset < register_size;
    }

    std::expected<std::uint64_t, GuestBusError> read(std::uint32_t offset, std::size_t width) const noexcept
    {
        if (!valid_word(offset, width)) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        return words_[offset / word_size];
    }

    std::expected<void, GuestBusError> write(
        std::uint32_t offset, std::size_t width, std::uint64_t value) noexcept
    {
        if (!valid_word(offset, width)) {
            return std::unexpected(GuestBusError::unsupported_access);
        }
        words_[offset / word_size] = static_cast<std::uint32_t>(value);
        return {};
    }

    std::array<std::uint32_t, register_size / word_size> words_{};
};

} // namespace av_flipper
