// Booting the game (boot.cpp).
#pragma once

#include <filesystem>
#include <functional>
#include <span>
#include <string>

#include "qilin/rt/system.hpp"

namespace qilin::disc {
class Disc;  // qilin/disc/disc.hpp
}

namespace avf {

// Open the game's disc (an image: .iso, .gcm, .ciso, .gcz, .wia or .rvz, alone, in parts or in an
// archive; or an extracted folder with sys/ and files/), put its main.dol (checked against the build of this
// program's game: game.hpp, builds.hpp) into MEM1, and the boot information in low memory.
// The image is opened, and main.dol read, on a thread of their own: the drive it is on may have to
// spin up first. `waiting`, where given, is called over and over on this thread meanwhile. Whatever
// is wrong is said on this thread (rt::fatal), after it.
void load_game(const std::filesystem::path& disc, const std::function<void()>& waiting = {});
// How far the archive the disc is in has been unpacked, in percent, for `waiting`: -1 if it isn't being
// unpacked, or how much there is isn't known.
int unpacking_percent();
// The disc load_game opened: everything the drive reads comes from it (dvd.cpp).
const qilin::disc::Disc& game_disc();

// __start, natively: registers, data, DBInit, OSInit, constructors, main, exit.
[[noreturn]] void start_game();

// Each library's replacements (os.cpp, ...).
std::span<const qilin::rt::Provided> os_replacements();
std::span<const qilin::rt::Provided> dvd_replacements();
// For the log of a game that stands still (dvd.cpp): the last file it opened and how long ago
// (any thread), and the drive's state (the guest's running thread only).
std::string dvd_last_open();
void log_dvd_state();
// Why the game was told of a disc error, for the player, once ("": nothing new). Its own message says
// only that one has occurred. Also, once a run, of streamed music that couldn't be read. `stays`: the
// game can't go on, so the word needn't make room for it. Any thread.
std::string take_dvd_problem(bool* stays = nullptr);
// How the player is shown a disc error that stops the program (a message box), besides the log.
void on_dvd_lost(void (*show)(const char* message));
// Bytes just read from the disc, before the game is given them (rel_module.cpp keeps the modules'; the reader thread).
void keep_module_bytes(uint64_t offset, std::span<const uint8_t> bytes);
std::span<const qilin::rt::Provided> vi_replacements();
// The console settings the game reads from SRAM (os.cpp), from the settings
// file; after main.dol has chosen the build, before the game starts. `language`
// is SRAM's: 0 English, 1 German, 2 French, 3 Spanish, 4 Italian, 5 Dutch (one
// the disc hasn't reads as its default); `progressive` counts on an NTSC
// build, `eurgb60` (60 Hz) on a PAL one.
void set_console(unsigned language, bool stereo, bool progressive, bool eurgb60);
std::span<const qilin::rt::Provided> pad_replacements();
std::span<const qilin::rt::Provided> card_replacements();
std::span<const qilin::rt::Provided> exi_replacements();
std::span<const qilin::rt::Provided> ar_replacements();
std::span<const qilin::rt::Provided> rel_replacements();  // rel_module.cpp: OSLink, OSUnlink

}  // namespace avf
