#include "guest_bus.hpp"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <limits>
#include <utility>

namespace av_flipper {
namespace {

constexpr std::uint64_t address_space_size = std::uint64_t{1} << 32;

constexpr std::uint64_t mask_to_width(std::uint64_t value, std::size_t width)
{
    return value & (std::numeric_limits<std::uint64_t>::max() >> (64 - width * 8));
}

} // namespace

std::expected<void, GuestBusError> GuestBus::map_ram(
    std::uint32_t base, std::span<std::byte> storage)
{
    const auto memory = GuestMemory::create(base, storage);
    if (!memory || storage.empty()) {
        return std::unexpected(GuestBusError::invalid_mapping);
    }
    return insert({base, base + static_cast<std::uint64_t>(storage.size()), *memory});
}

std::expected<void, GuestBusError> GuestBus::map_device(
    std::uint32_t base, std::uint64_t size, GuestBusDevice device)
{
    if (size == 0 || size > address_space_size - base || (!device.read && !device.write)) {
        return std::unexpected(GuestBusError::invalid_mapping);
    }
    return insert({base, base + size, device});
}

std::expected<void, GuestBusError> GuestBus::insert(Mapping mapping)
{
    const auto next = std::ranges::lower_bound(mappings_, mapping.base, {}, &Mapping::base);
    if ((next != mappings_.end() && mapping.end > next->base) ||
        (next != mappings_.begin() && std::prev(next)->end > mapping.base)) {
        return std::unexpected(GuestBusError::overlap);
    }
    mappings_.insert(next, std::move(mapping));
    return {};
}

std::expected<std::size_t, GuestBusError> GuestBus::locate_access(
    std::uint32_t address, std::size_t width) const
{
    if (width != 1 && width != 2 && width != 4 && width != 8) {
        return std::unexpected(GuestBusError::invalid_width);
    }
    return locate_range(address, width);
}

std::expected<std::size_t, GuestBusError> GuestBus::locate_range(
    std::uint32_t address, std::size_t size) const
{
    const auto next = std::ranges::upper_bound(mappings_, address, {}, &Mapping::base);
    if (next == mappings_.begin()) {
        return std::unexpected(GuestBusError::unmapped);
    }
    const auto mapping = std::prev(next);
    if (address >= mapping->end) {
        return std::unexpected(GuestBusError::unmapped);
    }
    if (size > mapping->end - address) {
        return std::unexpected(GuestBusError::crosses_mapping);
    }
    return static_cast<std::size_t>(mapping - mappings_.begin());
}

std::expected<std::uint64_t, GuestBusError> GuestBus::read(
    std::uint32_t address, std::size_t width) const
{
    const auto index = locate_access(address, width);
    if (!index) {
        return std::unexpected(index.error());
    }
    const Mapping& mapping = mappings_[*index];
    if (const auto* memory = std::get_if<GuestMemory>(&mapping.backing)) {
        const auto value = memory->read(address, width);
        if (!value) {
            return std::unexpected(GuestBusError::crosses_mapping);
        }
        return *value;
    }
    const auto device = std::get<GuestBusDevice>(mapping.backing);
    if (!device.read) {
        return std::unexpected(GuestBusError::unsupported_access);
    }
    const auto value = device.read(device.context, address - mapping.base, width);
    if (!value) {
        return std::unexpected(value.error());
    }
    return mask_to_width(*value, width);
}

std::expected<void, GuestBusError> GuestBus::write(
    std::uint32_t address, std::size_t width, std::uint64_t value)
{
    const auto index = locate_access(address, width);
    if (!index) {
        return std::unexpected(index.error());
    }
    Mapping& mapping = mappings_[*index];
    if (auto* memory = std::get_if<GuestMemory>(&mapping.backing)) {
        if (!memory->write(address, width, value)) {
            return std::unexpected(GuestBusError::crosses_mapping);
        }
        return {};
    }
    const auto device = std::get<GuestBusDevice>(mapping.backing);
    if (!device.write) {
        return std::unexpected(GuestBusError::unsupported_access);
    }
    return device.write(device.context, address - mapping.base, width, mask_to_width(value, width));
}

std::expected<void, GuestBusError> GuestBus::copy_ram(
    std::uint32_t destination, std::uint32_t source, std::size_t size)
{
    if (size == 0) {
        return {};
    }
    const auto source_index = locate_range(source, size);
    if (!source_index) {
        return std::unexpected(source_index.error());
    }
    const auto destination_index = locate_range(destination, size);
    if (!destination_index) {
        return std::unexpected(destination_index.error());
    }
    const auto* source_memory = std::get_if<GuestMemory>(&mappings_[*source_index].backing);
    auto* destination_memory = std::get_if<GuestMemory>(&mappings_[*destination_index].backing);
    if (!source_memory || !destination_memory) {
        return std::unexpected(GuestBusError::unsupported_access);
    }
    const auto input = source_memory->view(source, size);
    const auto output = destination_memory->view(destination, size);
    if (!input || !output) {
        return std::unexpected(GuestBusError::crosses_mapping);
    }
    std::memmove(output->data(), input->data(), size);
    return {};
}

} // namespace av_flipper
