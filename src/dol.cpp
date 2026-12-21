#include "dol.hpp"

#include <algorithm>
#include <array>
#include <functional>

namespace av_flipper {
namespace {

constexpr std::size_t header_size = 0x100;
constexpr std::size_t text_slots = DolTextRanges{}.size();
constexpr std::size_t section_slots = text_slots + 11;
constexpr std::uint64_t guest_limit = std::uint64_t{1} << 32;

struct Section {
    std::size_t file_offset;
    std::uint64_t guest_begin;
    std::uint64_t guest_end;
};

std::uint32_t read_word(std::span<const std::byte> image, std::size_t offset)
{
    std::uint32_t value = 0;
    for (std::byte byte : image.subspan(offset, 4)) {
        value = (value << 8) | std::to_integer<std::uint32_t>(byte);
    }
    return value;
}

} // namespace

std::expected<std::uint32_t, std::string> load_dol(
    std::span<const std::byte> image,
    std::uint32_t guest_base,
    std::span<std::byte> guest_memory,
    DolTextRanges* text_ranges)
{
    if (image.size() < header_size) {
        return std::unexpected("DOL header is truncated");
    }
    if (guest_memory.size() > guest_limit - guest_base) {
        return std::unexpected("Guest memory extends beyond the 32-bit address space");
    }
    const std::less<const std::byte*> before;
    if (!guest_memory.empty() && before(image.data(), guest_memory.data() + guest_memory.size()) &&
        before(guest_memory.data(), image.data() + image.size())) {
        return std::unexpected("DOL image overlaps the guest memory buffer");
    }
    const std::uint64_t guest_end = guest_base + static_cast<std::uint64_t>(guest_memory.size());
    const auto in_memory = [guest_base, guest_end](std::uint64_t begin, std::uint64_t end) {
        return begin >= guest_base && end <= guest_end;
    };
    const std::uint32_t entry = read_word(image, 0xE0);
    if (entry % 4 != 0) {
        return std::unexpected("DOL entry point is not word aligned");
    }

    std::array<Section, section_slots> sections{};
    DolTextRanges loaded_text{};
    std::size_t count = 0;
    bool entry_in_text = false;
    for (std::size_t slot = 0; slot < section_slots; ++slot) {
        const std::size_t field = slot * 4;
        const std::uint32_t size = read_word(image, 0x90 + field);
        if (size == 0) {
            continue;
        }
        const std::uint32_t offset = read_word(image, field);
        if (offset < header_size || offset > image.size() || size > image.size() - offset) {
            return std::unexpected("DOL section " + std::to_string(slot) + " is outside the image data");
        }
        const std::uint64_t begin = read_word(image, 0x48 + field);
        const std::uint64_t end = begin + size;
        if (!in_memory(begin, end)) {
            return std::unexpected("DOL section " + std::to_string(slot) + " is outside guest memory");
        }
        sections[count++] = {offset, begin, end};
        if (slot < text_slots) {
            loaded_text[slot] = {static_cast<std::uint32_t>(begin), size};
            entry_in_text |= entry >= begin && static_cast<std::uint64_t>(entry) + 4 <= end;
        }
    }
    if (!entry_in_text) {
        return std::unexpected("DOL entry point does not address a complete text instruction");
    }
    const std::span<Section> loaded{sections.data(), count};
    std::ranges::sort(loaded, {}, &Section::guest_begin);
    for (std::size_t index = 1; index < loaded.size(); ++index) {
        if (loaded[index].guest_begin < loaded[index - 1].guest_end) {
            return std::unexpected("DOL loaded sections overlap in guest memory");
        }
    }

    const std::uint64_t bss_begin = read_word(image, 0xD8);
    const std::uint64_t bss_size = read_word(image, 0xDC);
    const std::uint64_t bss_end = bss_begin + bss_size;
    if (bss_size != 0 && !in_memory(bss_begin, bss_end)) {
        return std::unexpected("DOL BSS is outside guest memory");
    }

    const auto guest_range = [guest_base, guest_memory](std::uint64_t begin, std::uint64_t end) {
        return guest_memory.subspan(
            static_cast<std::size_t>(begin - guest_base),
            static_cast<std::size_t>(end - begin));
    };
    if (bss_size != 0) {
        std::uint64_t cursor = bss_begin;
        for (const Section& section : loaded) {
            if (section.guest_end <= cursor) {
                continue;
            }
            if (section.guest_begin >= bss_end) {
                break;
            }
            if (cursor < section.guest_begin) {
                std::ranges::fill(guest_range(cursor, section.guest_begin), std::byte{0});
            }
            cursor = section.guest_end;
        }
        if (cursor < bss_end) {
            std::ranges::fill(guest_range(cursor, bss_end), std::byte{0});
        }
    }
    for (const Section& section : loaded) {
        auto destination = guest_range(section.guest_begin, section.guest_end);
        std::ranges::copy(image.subspan(section.file_offset, destination.size()), destination.begin());
    }
    if (text_ranges) {
        *text_ranges = loaded_text;
    }
    return entry;
}

} // namespace av_flipper
