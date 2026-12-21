#include "dol.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

constexpr std::uint32_t guest_base = 0x80003100;
constexpr std::byte untouched{0xAA};

using Image = std::array<std::byte, 0x110>;
using GuestMemory = std::array<std::byte, 40>;

void require(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

void word(Image& image, std::size_t offset, std::uint32_t value)
{
    for (std::size_t remaining = 4; remaining != 0; --remaining) {
        image[offset + remaining - 1] = static_cast<std::byte>(value & 0xFF);
        value >>= 8;
    }
}

void section(Image& image, std::size_t slot, std::uint32_t file,
             std::uint32_t address, std::uint32_t size)
{
    word(image, slot * 4, file);
    word(image, 0x48 + slot * 4, address);
    word(image, 0x90 + slot * 4, size);
}

Image fixture()
{
    Image image{};
    section(image, 0, 0x100, guest_base + 24, 4);
    section(image, 1, 0xFFFFFFFF, 0xFFFFFFFF, 0); // Inactive slots are ignored.
    section(image, 7, 0x104, guest_base + 8, 6);
    section(image, 8, 0x10A, guest_base + 32, 4);
    word(image, 0xD8, guest_base + 6);
    word(image, 0xDC, 27);
    word(image, 0xE0, guest_base + 24);

    for (std::size_t offset = 0; offset < 14; ++offset) {
        image[0x100 + offset] = static_cast<std::byte>(offset + 1);
    }
    return image;
}

void check_load()
{
    const Image image = fixture();
    GuestMemory guest;
    guest.fill(untouched);
    av_flipper::DolTextRanges text;
    std::ranges::fill(text, av_flipper::DolTextRange{1, 1});
    const auto result = av_flipper::load_dol(image, guest_base, guest, &text);
    require(result && *result == guest_base + 24, "Expected the text entry point");
    require(text[0].address == guest_base + 24 && text[0].size == 4,
            "Expected the exact loaded text bytes");
    require(std::ranges::all_of(std::span{text}.subspan(1), [](auto range) {
                return range.address == 0 && range.size == 0;
            }), "Inactive text slots must not include adjacent data");

    GuestMemory expected;
    expected.fill(untouched);
    std::fill_n(expected.begin() + 6, 2, std::byte{0});
    std::fill_n(expected.begin() + 14, 10, std::byte{0});
    std::fill_n(expected.begin() + 28, 4, std::byte{0});
    std::copy_n(image.begin() + 0x100, 4, expected.begin() + 24);
    std::copy_n(image.begin() + 0x104, 6, expected.begin() + 8);
    std::copy_n(image.begin() + 0x10A, 4, expected.begin() + 32);
    require(guest == expected, "Expected initialized sections, zeroed BSS gaps and untouched guard bytes");
}

void check_rejected(std::span<const std::byte> image, std::string_view error)
{
    GuestMemory guest;
    guest.fill(untouched);
    av_flipper::DolTextRanges text;
    std::ranges::fill(text, av_flipper::DolTextRange{1, 1});
    const auto result = av_flipper::load_dol(image, guest_base, guest, &text);
    require(!result && result.error().find(error) != std::string::npos, error);
    require(std::ranges::all_of(text, [](auto range) { return range.address == 1 && range.size == 1; }),
            "A rejected image must not change reported text ranges");
    require(std::ranges::all_of(guest, [](std::byte byte) { return byte == untouched; }),
            "A rejected image must not modify guest memory");
}

void check_invalid_images()
{
    const Image original = fixture();
    check_rejected(std::span{original}.first(0xFF), "header is truncated");
    check_rejected(std::span{original}.first(0x10D), "outside the image data");

    Image image = original;
    word(image, 0x00, 0xFC);
    check_rejected(image, "outside the image data");

    image = original;
    word(image, 0x48 + 8 * 4, guest_base + 39);
    check_rejected(image, "outside guest memory");

    image = original;
    word(image, 0x48 + 8 * 4, guest_base + 11);
    check_rejected(image, "loaded sections overlap");

    image = original;
    word(image, 0xE0, guest_base + 25);
    check_rejected(image, "not word aligned");
    word(image, 0xE0, guest_base + 8);
    check_rejected(image, "does not address a complete text instruction");
    word(image, 0xE0, guest_base + 24);
    word(image, 0x90, 3);
    check_rejected(image, "does not address a complete text instruction");

    image = original;
    word(image, 0xDC, 0xFFFFFFFF);
    check_rejected(image, "BSS is outside guest memory");

    image = original;
    const auto aliased = av_flipper::load_dol(image, guest_base, image);
    require(!aliased && aliased.error().find("overlaps") != std::string::npos && image == original,
            "An aliased image must be rejected without modification");
}

void check_top_of_address_space()
{
    constexpr std::uint32_t top = 0xFFFFFFFC;
    Image image{};
    section(image, 0, 0x100, top, 4);
    word(image, 0xD8, guest_base); // No BSS means its address is ignored.
    word(image, 0xE0, top);
    image[0x103] = std::byte{0x55};
    std::array<std::byte, 5> guest{};
    const auto result = av_flipper::load_dol(image, top, std::span{guest}.first<4>());
    require(result && *result == top && guest[3] == std::byte{0x55},
            "Mapping may end on the 32-bit address boundary");
    const auto overflow = av_flipper::load_dol(image, top, guest);
    require(!overflow && overflow.error().find("32-bit address space") != std::string::npos,
            "Reject mappings extending past the 32-bit address boundary");
}

} // namespace

int main()
{
    check_load();
    check_invalid_images();
    check_top_of_address_space();
}
