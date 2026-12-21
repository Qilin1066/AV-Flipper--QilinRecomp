#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

namespace av_flipper {

enum class GuestMemoryError {
    invalid_mapping,
    invalid_width,
    out_of_range,
};

// A non-owning view of one contiguous range of the 32-bit guest address space.
// The caller owns the backing storage and keeps it alive while the view is used.
class GuestMemory {
public:
    static std::expected<GuestMemory, GuestMemoryError> create(
        std::uint32_t base, std::span<std::byte> storage);

    std::expected<std::span<const std::byte>, GuestMemoryError> view(
        std::uint32_t address, std::size_t size) const;
    std::expected<std::span<std::byte>, GuestMemoryError> view(
        std::uint32_t address, std::size_t size);

    // Width is 1, 2, 4 or 8 bytes. Accesses are big-endian and permit unaligned
    // addresses. Writes store the low bits of value and validate the complete
    // range before changing any byte.
    std::expected<std::uint64_t, GuestMemoryError> read(
        std::uint32_t address, std::size_t width) const;
    std::expected<void, GuestMemoryError> write(
        std::uint32_t address, std::size_t width, std::uint64_t value);

private:
    GuestMemory(std::uint32_t base, std::span<std::byte> storage)
        : base_(base), storage_(storage)
    {}

    std::expected<std::size_t, GuestMemoryError> offset(
        std::uint32_t address, std::size_t size) const;

    std::uint32_t base_;
    std::span<std::byte> storage_;
};

} // namespace av_flipper
