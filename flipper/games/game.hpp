// Which game this program is: what differs between Super Monkey Ball, Super
// Monkey Ball 2, F-Zero GX and F-Zero AX and isn't an address. The runtime
// (flipper/src) is compiled once; each game's description is flipper/games/
// <exe>.cpp, and each program picks its own with one small file compiled for it
// (select.cpp, -DAVF_GAME=<exe>), as CMake's avf_game() does.
//
// The build it runs (its addresses, its RELs, its console and memory) is
// recomp/src/builds.hpp's, by disc_id: boot.cpp's load_game checks the disc
// against it.
//
// Runtime code: no std::format.
#pragma once

#include <span>

#include "qilin/rt/system.hpp"

namespace avf {

struct Game {
    // The program's name: the executable, the data folder qilin/<exe>, <exe>.ini, <exe>.log.
    const char* exe;
    const char* title;         // "F-Zero GX": the menu, the messages
    const char* window_title;  // the window's, and what the system's sound mixer shows
    const char* disc_id;       // the build it plays (builds.hpp's region_for, revision 0)

    // ---- Of this game alone; each may be null ----

    // Natives over the game's own code, for rt::provide after the libraries' (build.hpp's
    // resolve_hooks gives their addresses).
    std::span<const qilin::rt::Provided> (*hooks)() = nullptr;
    // For the tests' input scripts (input_map.hpp's Walk and Goto): the camera's heading on the
    // ground (x and z, normalised) and where the first player is (x and z); false when there is
    // none. Read from the game's memory on the caller's thread, unsynchronised.
    bool (*camera_heading)(float& x, float& z) = nullptr;
    bool (*player_position)(float& x, float& z) = nullptr;
    // Motion control (the settings' motion): whether tilting the controller tilts the main stick now.
    // Null: this game has none. Read as the two above are.
    bool (*motion_steers)() = nullptr;
};

// This program's game (select.cpp).
const Game& game();

namespace games {
extern const Game supermonkeyball;   // GMBE8P
extern const Game supermonkeyball2;  // GM2E8P
extern const Game fzerogx;           // GFZE01
extern const Game fzeroax;           // GFZJ8P
}  // namespace games

}  // namespace avf
