#pragma once

#include "guest_memory.hpp"

#include <cstdint>
#include <expected>

namespace av_flipper {

enum class GameCubeVideoMode : std::uint32_t {
    ntsc = 0,
    pal = 1,
    mpal = 4,
};

// Seed the low-memory hardware facts for a retail GameCube production board.
// The mapping must cover all 24 MiB at 0x80000000. Boot and OS state belong to
// the caller. A mapping error leaves the supplied memory unchanged.
std::expected<void, GuestMemoryError> initialize_retail_gamecube_boot_memory(
    GuestMemory& memory, GameCubeVideoMode mode);

} // namespace av_flipper
