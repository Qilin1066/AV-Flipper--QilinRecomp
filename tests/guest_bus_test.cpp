#include "guest_bus.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string_view>

namespace {

using av_flipper::GuestBus;
using av_flipper::GuestBusDevice;
using av_flipper::GuestBusError;

struct DeviceState {
    std::uint32_t offset = 0;
    std::size_t width = 0;
    std::uint64_t value = 0xFEDCBA9876543210ull;
    unsigned reads = 0;
    unsigned writes = 0;
    bool fault = false;
};

void require(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

std::expected<std::uint64_t, GuestBusError> device_read(
    void* context, std::uint32_t offset, std::size_t width)
{
    auto& state = *static_cast<DeviceState*>(context);
    if (state.fault) {
        return std::unexpected(GuestBusError::device_fault);
    }
    ++state.reads;
    state.offset = offset;
    state.width = width;
    return state.value;
}

std::expected<void, GuestBusError> device_write(
    void* context, std::uint32_t offset, std::size_t width, std::uint64_t value)
{
    auto& state = *static_cast<DeviceState*>(context);
    if (state.fault) {
        return std::unexpected(GuestBusError::device_fault);
    }
    ++state.writes;
    state.offset = offset;
    state.width = width;
    state.value = value;
    return {};
}

void check_dispatch()
{
    GuestBus bus;
    DeviceState state;
    constexpr std::uint32_t base = 0x80001000;
    std::array<std::byte, 8> ram{};
    require(bus.map_device(base + 8, 12, {&state, device_read, device_write}).has_value(),
            "Expected device registration");
    require(bus.map_ram(base, ram).has_value(), "Expected adjacent RAM registration out of order");
    require(bus.map_ram(base + 19, ram) == std::unexpected(GuestBusError::overlap),
            "Reject overlap with the previous mapping");
    require(bus.map_ram(base - 1, ram) == std::unexpected(GuestBusError::overlap),
            "Reject overlap with the next mapping");
    require(bus.map_device(base, 1, {&state, device_read}) == std::unexpected(GuestBusError::overlap),
            "Reject duplicate starts");

    require(bus.write(base + 1, 4, 0xA1B2C3D4).has_value(), "Expected an unaligned RAM write");
    require(bus.read(base + 1, 4) == 0xA1B2C3D4, "Expected a big-endian RAM read");
    require(ram[1] == std::byte{0xA1} && ram[4] == std::byte{0xD4},
            "Bus RAM must use caller storage");
    require(bus.read(base + 9, 2) == 0x3210u, "Narrow device reads must use the low bits");
    require(state.reads == 1 && state.offset == 1 && state.width == 2,
            "Read callback must receive a relative offset and width");
    require(bus.read(base + 9, 8) == 0xFEDCBA9876543210ull, "Allow full-width device reads");
    require(bus.write(base + 10, 2, 0xAABBCCDD).has_value(), "Expected a device write");
    require(state.writes == 1 && state.offset == 2 && state.width == 2 && state.value == 0xCCDD,
            "Write callback must receive a relative offset, width and narrowed value");

    const auto prior = ram;
    require(bus.read(base + 7, 2) == std::unexpected(GuestBusError::crosses_mapping),
            "Reject reads spanning two adjacent mappings");
    require(bus.write(base + 7, 2, 0xFFFF) == std::unexpected(GuestBusError::crosses_mapping),
            "Reject writes spanning two adjacent mappings");
    require(ram == prior, "A rejected bus write must not partially modify RAM");
    require(bus.write(base + 19, 2, 0xFFFF) == std::unexpected(GuestBusError::crosses_mapping),
            "A device access cannot cross a mapping into a gap");
    require(bus.read(base + 8, 3) == std::unexpected(GuestBusError::invalid_width),
            "Reject unsupported widths");
    require(state.reads == 2 && state.writes == 1,
            "Rejected accesses must not invoke a callback");
    state.fault = true;
    require(bus.read(base + 8, 2) == std::unexpected(GuestBusError::device_fault),
            "Propagate device read failure");
    require(bus.write(base + 8, 2, 0) == std::unexpected(GuestBusError::device_fault),
            "Propagate device write failure");
}

void check_errors()
{
    constexpr auto last_address = std::numeric_limits<std::uint32_t>::max();
    GuestBus bus;
    DeviceState state;
    std::array<std::byte, 2> ram{};
    require(bus.read(0, 1) == std::unexpected(GuestBusError::unmapped), "Reject reads on an empty bus");
    require(bus.map_device(0, 0, {&state, device_read}) == std::unexpected(GuestBusError::invalid_mapping),
            "Reject empty device mappings");
    require(bus.map_ram(0, {}) == std::unexpected(GuestBusError::invalid_mapping),
            "Reject empty RAM mappings");
    require(bus.map_device(0, 1, {}) == std::unexpected(GuestBusError::invalid_mapping),
            "Reject devices without any callbacks");
    require(bus.map_device(last_address, 2, {&state, device_read})
                == std::unexpected(GuestBusError::invalid_mapping),
            "Reject device mappings that wrap the address space");
    require(bus.map_ram(last_address, ram) == std::unexpected(GuestBusError::invalid_mapping),
            "Reject RAM mappings that wrap the address space");

    require(bus.map_device(last_address, 1, {&state, device_read}).has_value(),
            "Allow mappings that end at the top of the address space");
    require(bus.read(last_address, 1) == 0x10u && state.offset == 0, "Allow reading the last address");
    require(bus.write(last_address, 1, 0x22) == std::unexpected(GuestBusError::unsupported_access),
            "A read-only device must reject writes");
    require(bus.read(last_address, 2) == std::unexpected(GuestBusError::crosses_mapping),
            "Reject accesses that would wrap at the last address");
    require(bus.map_device(0, 1, {&state, nullptr, device_write}).has_value(),
            "Allow write-only devices");
    require(bus.read(0, 1) == std::unexpected(GuestBusError::unsupported_access),
            "A write-only device must reject reads");
    require(bus.write(0, 1, 0x77).has_value(), "Allow writing a write-only device");
    require(bus.write(1, 1, 0x77) == std::unexpected(GuestBusError::unmapped),
            "Reject writes in gaps");
}

void check_ram_copy()
{
    constexpr std::uint32_t base = 0x80001000;
    constexpr auto top = std::numeric_limits<std::uint32_t>::max() - 3;
    constexpr auto zero = std::byte{0};
    constexpr auto one = std::byte{1};
    constexpr auto two = std::byte{2};
    constexpr auto three = std::byte{3};
    constexpr auto four = std::byte{4};
    constexpr auto five = std::byte{5};
    const std::array original{zero, one, two, three, four, five};
    auto ram = original;
    std::array<std::byte, 4> upper{};
    DeviceState state;
    GuestBus bus;
    require(bus.map_ram(base, ram).has_value(), "Expected RAM registration for copies");
    require(bus.map_ram(top, upper).has_value(), "Expected RAM mapped through the final address");
    require(bus.map_ram(base + 16, std::span{ram}.subspan(1)).has_value(),
            "Distinct guest ranges may share host storage");
    require(bus.map_device(base + 6, 4, {&state, device_read, device_write}).has_value(),
            "Expected device adjacent to RAM");

    require(bus.copy_ram(base + 1, base, 4).has_value(), "Expected an overlapping forward copy");
    require(ram == std::array{zero, zero, one, two, three, five}, "Copy forward with memmove semantics");
    ram = original;
    require(bus.copy_ram(base, base + 1, 4).has_value(), "Expected an overlapping backward copy");
    require(ram == std::array{one, two, three, four, four, five}, "Copy backward with memmove semantics");
    ram = original;
    require(bus.copy_ram(base + 16, base, 4).has_value(), "Expected copy to an alias mapping");
    require(ram == std::array{zero, zero, one, two, three, five},
            "Distinct guest mappings may overlap in host storage");
    ram = original;
    require(bus.copy_ram(top, base + 2, 4).has_value(), "Expected a copy ending at the last guest byte");
    require(upper == std::array{two, three, four, five}, "Unexpected bytes in separate RAM destination");
    require(bus.copy_ram(base, base, ram.size()).has_value() && ram == original,
            "An exact self-copy preserves RAM");

    require(bus.copy_ram(base + 5, base, 2) == std::unexpected(GuestBusError::crosses_mapping),
            "Reject destinations crossing from RAM into a device");
    require(bus.copy_ram(base, base + 5, 2) == std::unexpected(GuestBusError::crosses_mapping),
            "Reject sources crossing from RAM into a device");
    require(bus.copy_ram(base, base + 6, 1) == std::unexpected(GuestBusError::unsupported_access),
            "Reject a device source without reading it");
    require(bus.copy_ram(base + 6, base, 1) == std::unexpected(GuestBusError::unsupported_access),
            "Reject a device destination without writing it");
    require(bus.copy_ram(base, base - 1, 1) == std::unexpected(GuestBusError::unmapped),
            "Reject an unmapped source");
    require(bus.copy_ram(base - 1, base, 1) == std::unexpected(GuestBusError::unmapped),
            "Reject an unmapped destination");
    require(bus.copy_ram(top + 2, base, 3) == std::unexpected(GuestBusError::crosses_mapping),
            "Reject copies that would wrap the guest address space");
    require(bus.copy_ram(base, base, std::numeric_limits<std::size_t>::max())
                == std::unexpected(GuestBusError::crosses_mapping),
            "Reject oversized copy lengths without overflow");
    require(bus.copy_ram(base - 1, base + 6, 0).has_value(),
            "A zero-size copy succeeds without an address lookup");
    require(ram == original && upper == std::array{two, three, four, five} &&
                state.reads == 0 && state.writes == 0,
            "Rejected copies and no-ops must not alter RAM or dispatch to a device");
}

} // namespace

int main()
{
    check_dispatch();
    check_errors();
    check_ram_copy();
}
