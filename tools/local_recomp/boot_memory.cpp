#include "boot_memory.hpp"

#include <array>

namespace av_flipper {
namespace {

constexpr std::uint32_t mem1_base = 0x80000000u;
constexpr std::uint32_t mem1_size = 24u * 1024u * 1024u;
constexpr std::uint32_t aram_size = 16u * 1024u * 1024u;
constexpr std::uint32_t retail_console_type = 3;
constexpr std::uint32_t bus_clock_hz = 162000000;
constexpr std::uint32_t cpu_clock_hz = 486000000;

struct BootWord {
    std::uint32_t offset;
    std::uint32_t value;
};

} // namespace

std::expected<void, GuestMemoryError> initialize_retail_gamecube_boot_memory(
    GuestMemory& memory, GameCubeVideoMode mode)
{
    if (const auto mem1 = memory.view(mem1_base, mem1_size); !mem1) {
        return std::unexpected(mem1.error());
    }

    // YAGCD chapter 4.2.1 documents the GameCube OS low-memory addresses.
    constexpr std::uint32_t video_mode_offset = 0xCC;
    const std::array words{
        BootWord{0x28, mem1_size},
        BootWord{0x2C, retail_console_type},
        BootWord{video_mode_offset, static_cast<std::uint32_t>(mode)},
        BootWord{0xD0, aram_size},
        BootWord{0xF8, bus_clock_hz},
        BootWord{0xFC, cpu_clock_hz},
    };
    for (const auto& [offset, value] : words) {
        if (auto result = memory.write(mem1_base + offset, sizeof(value), value); !result) {
            return result;
        }
    }
    return {};
}

} // namespace av_flipper
