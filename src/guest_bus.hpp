#pragma once

#include "guest_memory.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace av_flipper {

enum class GuestBusError {
    invalid_mapping,
    overlap,
    invalid_width,
    unmapped,
    crosses_mapping,
    unsupported_access,
    device_fault,
};

// Offsets are relative to the mapped base. An omitted callback makes that
// direction unsupported. The caller keeps the device context alive.
struct GuestBusDevice {
    void* context = nullptr;
    std::expected<std::uint64_t, GuestBusError> (*read)(
        void* context, std::uint32_t offset, std::size_t width) = nullptr;
    std::expected<void, GuestBusError> (*write)(
        void* context, std::uint32_t offset, std::size_t width, std::uint64_t value) = nullptr;
};

class GuestBus {
public:
    // RAM mappings borrow their backing storage. Devices need at least one callback.
    std::expected<void, GuestBusError> map_ram(std::uint32_t base, std::span<std::byte> storage);
    std::expected<void, GuestBusError> map_device(
        std::uint32_t base, std::uint64_t size, GuestBusDevice device);

    // Width is 1, 2, 4 or 8. Accesses fit wholly into one mapping and use the
    // low width * 8 bits. RAM is big-endian and permits unaligned accesses.
    std::expected<std::uint64_t, GuestBusError> read(std::uint32_t address, std::size_t width) const;
    std::expected<void, GuestBusError> write(
        std::uint32_t address, std::size_t width, std::uint64_t value);

    // Copy between RAM ranges with overlap support. Validate both ranges
    // before writing and never dispatch device callbacks. Size zero is a no-op.
    std::expected<void, GuestBusError> copy_ram(
        std::uint32_t destination, std::uint32_t source, std::size_t size);

private:
    struct Mapping {
        std::uint32_t base;
        std::uint64_t end;
        std::variant<GuestMemory, GuestBusDevice> backing;
    };

    std::expected<void, GuestBusError> insert(Mapping mapping);
    std::expected<std::size_t, GuestBusError> locate_access(
        std::uint32_t address, std::size_t width) const;
    std::expected<std::size_t, GuestBusError> locate_range(
        std::uint32_t address, std::size_t size) const;

    std::vector<Mapping> mappings_;
};

} // namespace av_flipper
