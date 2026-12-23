// What was last loaded into a stretch of the game's memory, for the report of a display list the
// decoder can't read (gpu.cpp): the disc's reads and the transfers from audio RAM, the latest few
// thousand. What the game's own code writes isn't here. Never read unless the game is stopping.
// Runtime code: no std::format.
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <mutex>

namespace avf {

struct LoadTrace {
    struct Load {
        uint64_t at = 0;  // the game's time base
        uint32_t address = 0, bytes = 0, from = 0;  // physical; its offset on the disc or in audio RAM
        bool disc = false;
    };
    std::mutex lock;
    std::array<Load, 4096> loads;
    uint64_t count = 0;

    void note(uint64_t at, uint32_t address, uint32_t bytes, bool disc, uint32_t from) {
        const std::lock_guard l(lock);
        loads[count++ % loads.size()] = {at, address & 0x03FFFFFFu, bytes, from, disc};
    }
    // The latest that touched [address, +bytes), as a sentence's end; or that there is none.
    void describe(char* text, size_t room, uint64_t now, uint64_t ticks_a_second, uint32_t address, uint32_t bytes) {
        const std::lock_guard l(lock);
        address &= 0x03FFFFFFu;
        const uint64_t kept = count < loads.size() ? count : loads.size();
        for (uint64_t i = 1; i <= kept; ++i) {
            const Load& f = loads[(count - i) % loads.size()];
            if (f.address >= uint64_t{address} + bytes || address >= uint64_t{f.address} + f.bytes) continue;
            const uint64_t ms = now > f.at ? (now - f.at) * 1000 / ticks_a_second : 0;
            std::snprintf(text, room, "last loaded %llu.%03llu s of game time before, with %u bytes to %08X from %08X %s", static_cast<unsigned long long>(ms / 1000),
                          static_cast<unsigned long long>(ms % 1000), f.bytes, 0x80000000u | f.address, f.from, f.disc ? "on the disc" : "in audio RAM");
            return;
        }
        std::snprintf(text, room, "not in any of the last %llu loads from the disc or audio RAM", static_cast<unsigned long long>(kept));
    }
};
inline LoadTrace g_load_trace;

}  // namespace avf
