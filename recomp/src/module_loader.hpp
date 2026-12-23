// A module that isn't a REL on the disc (rel.hpp, RelModule::loader): F-Zero GX keeps module 1 in a
// scrambled file, and another of its modules, whose prolog does nothing else, reads that file and
// makes the REL of it. Here that prolog runs, out of the player's own disc, on an interpreter: what
// it does is only in the game's code, not in this project's.
#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "builds.hpp"
#include "dol.hpp"

namespace qilin {

// Runs the loader's prolog as main.dol would, up to its call of OSLinkFixed, and returns the REL it
// was about to link, as it was before linking. The calls it makes into main.dol are main.dol's own
// code, but for the clock (0) and the disc: it may open `path` only, and reads `file`. The build's
// places name those: OSGetTick, DVDOpen, game_ReadFile, DVDClose and OSLinkFixed. Anything else it
// can't run (hardware, memory that isn't there, no end) is an error that says so.
std::expected<std::vector<uint8_t>, std::string> run_module_loader(const Dol& dol, const Build& build, std::span<const uint8_t> loader,
                                                                   std::string_view path, std::span<const uint8_t> file);

}  // namespace qilin
