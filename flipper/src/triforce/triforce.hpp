// F-Zero AX's arcade hardware, in place of the library functions that reach it (docs/triforce.md).
#pragma once

#include <filesystem>
#include <span>
#include <string>

#include "qilin/rt/system.hpp"
#include "triforce/baseboard.hpp"

namespace avf {

// The replacements, at F-Zero AX's (GFZJ8P) addresses.
std::span<const qilin::rt::Provided> triforce_replacements();

namespace triforce {

// Before the game runs: the cabinet's memories and card are files in `folder`, made when first
// written. Stops, naming the file, if one there can't be used.
void start(const std::filesystem::path& folder, Region region = Region::Japan);
// Everything written so far is in the files when this returns true: at the program's end, and
// before it starts again. Any thread.
bool flush();
// The same while the game goes on, parked: a card in the reader is saved and stays there.
bool save_now();
// Whether the cabinet's memories (rankings, settings) couldn't be saved since this was last asked: they
// are tried again with the game's next change to them, by save_now and by flush. Any thread.
bool take_memory_unsaved();
// Whether the player's licence card couldn't be saved since this was last asked: it is kept and tried
// again (the card button, flush). Any thread.
bool take_card_unsaved();
// Whether the card button found a licence-card.bin that isn't a card (damaged, or another file) since
// this was last asked: it is left as it is. Any thread.
bool take_card_refused();

// Who answers for the player: called on the game's thread, once a frame. None: nothing is held.
void set_input_source(Inputs (*source)());
// The lamps and the wheel's motor, any thread.
Outputs outputs();

}  // namespace triforce
}  // namespace avf
