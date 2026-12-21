#include "boot_memory.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string_view>
#include <vector>

namespace {

using av_flipper::GameCubeVideoMode;
using av_flipper::GuestMemory;
using av_flipper::GuestMemoryError;
using av_flipper::initialize_retail_gamecube_boot_memory;

constexpr std::uint32_t base = 0x80000000;
constexpr std::size_t size = 24 * 1024 * 1024;
constexpr std::byte sentinel{0xA5};

void require(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

} // namespace

int main()
{
    std::vector<std::byte> storage(size, sentinel);
    auto short_mapping = GuestMemory::create(base, std::span{storage}.first(size - 1));
    require(short_mapping.has_value(), "Expected the smaller test mapping to construct");
    require(initialize_retail_gamecube_boot_memory(*short_mapping, GameCubeVideoMode::ntsc)
                == std::unexpected(GuestMemoryError::out_of_range),
            "Reject a mapping that misses the last byte of MEM1");
    require(short_mapping->read(base + 0x28, 4) == 0xA5A5A5A5,
            "Rejected initialization must leave low memory untouched");

    auto memory = GuestMemory::create(base, storage);
    require(memory.has_value(), "Expected a mapping covering MEM1");
    require(initialize_retail_gamecube_boot_memory(*memory, GameCubeVideoMode::ntsc).has_value(),
            "Initialize an NTSC retail profile");
    require(memory->read(base + 0x28, 4) == 0x01800000, "Expected 24 MiB of physical memory");
    require(memory->read(base + 0x2C, 4) == 3, "Expected the retail production console type");
    require(memory->read(base + 0xCC, 4) == 0, "Expected NTSC mode");
    require(memory->read(base + 0xD0, 4) == 0x01000000, "Expected 16 MiB of ARAM");
    require(memory->read(base + 0xF8, 4) == 162000000, "Expected 162 MHz bus clock");
    require(memory->read(base + 0xFC, 4) == 486000000, "Expected 486 MHz CPU clock");
    require(std::array{storage[0xF8], storage[0xF9], storage[0xFA], storage[0xFB]}
                == std::array{std::byte{0x09}, std::byte{0xA7}, std::byte{0xEC}, std::byte{0x80}},
            "Expected big-endian byte representation of the bus clock");
    for (const std::uint32_t offset : {0x00, 0x20, 0x24, 0x30, 0x38, 0xF0, 0xF4, 0x100}) {
        require(memory->read(base + offset, 4) == 0xA5A5A5A5,
                "Unspecified boot or OS state must remain untouched");
    }
    require(storage.back() == sentinel, "Memory beyond the boot fields must remain untouched");

    require(initialize_retail_gamecube_boot_memory(*memory, GameCubeVideoMode::pal).has_value()
                && memory->read(base + 0xCC, 4) == 1,
            "Expected PAL mode");
    require(initialize_retail_gamecube_boot_memory(*memory, GameCubeVideoMode::mpal).has_value()
                && memory->read(base + 0xCC, 4) == 4,
            "Expected MPAL mode");
}
