#include "guest_memory.hpp"

namespace av_flipper {
namespace {

constexpr std::uint64_t address_space_size = std::uint64_t{1} << 32;

constexpr bool valid_width(std::size_t width)
{
    return width == 1 || width == 2 || width == 4 || width == 8;
}

} // namespace

std::expected<GuestMemory, GuestMemoryError> GuestMemory::create(
    std::uint32_t base, std::span<std::byte> storage)
{
    if (storage.size() > address_space_size - base) {
        return std::unexpected(GuestMemoryError::invalid_mapping);
    }
    return GuestMemory(base, storage);
}

std::expected<std::size_t, GuestMemoryError> GuestMemory::offset(
    std::uint32_t address, std::size_t size) const
{
    if (address < base_) {
        return std::unexpected(GuestMemoryError::out_of_range);
    }
    const std::size_t start = address - base_;
    if (start > storage_.size() || size > storage_.size() - start) {
        return std::unexpected(GuestMemoryError::out_of_range);
    }
    return start;
}

std::expected<std::span<const std::byte>, GuestMemoryError> GuestMemory::view(
    std::uint32_t address, std::size_t size) const
{
    const auto start = offset(address, size);
    if (!start) {
        return std::unexpected(start.error());
    }
    return std::span<const std::byte>{storage_}.subspan(*start, size);
}

std::expected<std::span<std::byte>, GuestMemoryError> GuestMemory::view(
    std::uint32_t address, std::size_t size)
{
    const auto start = offset(address, size);
    if (!start) {
        return std::unexpected(start.error());
    }
    return storage_.subspan(*start, size);
}

std::expected<std::uint64_t, GuestMemoryError> GuestMemory::read(
    std::uint32_t address, std::size_t width) const
{
    if (!valid_width(width)) {
        return std::unexpected(GuestMemoryError::invalid_width);
    }
    const auto bytes = view(address, width);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    std::uint64_t value = 0;
    for (const std::byte byte : *bytes) {
        value = (value << 8) | std::to_integer<std::uint64_t>(byte);
    }
    return value;
}

std::expected<void, GuestMemoryError> GuestMemory::write(
    std::uint32_t address, std::size_t width, std::uint64_t value)
{
    if (!valid_width(width)) {
        return std::unexpected(GuestMemoryError::invalid_width);
    }
    const auto bytes = view(address, width);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    for (std::size_t remaining = width; remaining != 0; --remaining) {
        (*bytes)[remaining - 1] = static_cast<std::byte>(value & 0xFF);
        value >>= 8;
    }
    return {};
}

} // namespace av_flipper
