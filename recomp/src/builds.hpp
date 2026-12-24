// The builds the port knows: one description per main.dol, holding every value
// that belongs to one build (docs/design.md, "Builds and regions"). The lifter
// and the runtime take a game's addresses only from here, never from constants
// of their own.
//
//  - The games: Super Monkey Ball (GMBE8P), Super Monkey Ball 2 (GM2E8P),
//    F-Zero GX (GFZE01) and F-Zero AX (GFZJ8P). Each is chosen by its main.dol's
//    SHA-256, never by the disc's ID alone. Its places are in builds_<id>.inc,
//    what its program doesn't contain in not_linked_<id>.inc.
//  - The shape source: Billy Hatcher and the Giant Egg (GEZE8P), whose places
//    are all known. sdk_match.hpp finds the SDK's functions in another main.dol
//    by the shape of its code: a way to start a map, whose results are read and
//    checked before they go into a table. It is no game of this port, and the
//    tests without a disc use its table.
//
// Runtime code: no std::format.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rel.hpp"

namespace qilin {

class Dol;

// A place in the build: a function (its first instruction) or a datum, by its
// SDK name, or this port's (game_*: the game's own code, for the enhancements;
// a build without one goes without that enhancement).
struct Place {
    std::string_view name;
    uint32_t address;
    bool code;
    // Data: a function (another place) whose instructions refer to it, or to an
    // address within 256 bytes of it: verify_build checks it, and sdk_match
    // finds the datum in another build from that function's code. Empty: none.
    std::string_view witness = {};
    // Only in some SDKs or games: find_by_shape doesn't report it missing.
    bool optional = false;
};

// An SDK routine lifted with a native fast path (native_memory.hpp): found at
// its place in the build, and used only if its bytes are the ones recorded
// (otherwise it is lifted plainly).
struct MemoryRoutine {
    std::string_view place;
    uint32_t size;
    std::string_view digest;  // SHA-256 of its bytes
    const char* helper;       // the try_native_ function the lifter calls
};

// The video standard the build is for: what VI and the boot ROM report (vi.cpp, boot.cpp).
enum class Video { Ntsc, Pal };
// The machine: a GameCube, or the Triforce arcade board (a GameCube's hardware with a
// media board, a baseboard and arcade controls in place of the drive and the pads).
enum class Console { GameCube, Triforce };

// The OS's language codes (OSGetLanguage, SRAM +0x12): 0 English, 1 German,
// 2 French, 3 Spanish, 4 Italian, 5 Dutch. A Japanese console answers 0 and
// shows Japanese by its font (OSGetFontEncode: Shift JIS).
inline constexpr unsigned kLanguageCount = 6;

// A library routine the known build has, or the runtime replaces, and that wasn't found for certain in one
// described by its likeness (region_needs.hpp), though the build goes on without it.
struct Unfound {
    enum class Then : uint8_t {
        stops,        // the functions it can be stop the program, by its name, if they are called
        before_save,  // so too, and the program stops before it changes a memory card at all (card.cpp)
        lifted,       // its own code runs, as the rest of the game's
    };
    std::string_view name;
    Then then;
};

struct Build {
    std::string_view disc_id;  // "GEZE8P"
    unsigned revision;
    std::string_view title;
    std::string_view sha256;  // of main.dol; empty: found by shape
    std::string_view source;  // where the description comes from, for messages
    std::span<const Place> places;
    // Places the runtime has a native replacement for and this build's program doesn't
    // contain (the linker left the routine out). Each is written out: a replacement whose
    // place is in neither list stops the runtime (flipper/src/build.hpp).
    std::span<const std::string_view> not_linked;
    std::span<const MemoryRoutine> memory_routines;
    std::span<const RelModule> modules;  // the RELs on its disc (rel.hpp)
    Console console;
    uint32_t memory_size;  // MEM1, in bytes: what low memory reports
    Video video;
    bool japanese;             // a Japanese console: Shift JIS font (the IPL's), VI's NTSC-J
    uint8_t languages;         // the languages the disc has, one bit each (1 << code)
    uint8_t default_language;  // when the settings' language is one it hasn't
    // The game codes (4 characters each, space-separated) whose memory-card
    // files are this game's (card.cpp).
    std::string_view card_game_codes;
    // A build the port doesn't know, described at the player's build from the known one of its game
    // (region.hpp): the disc ID of that one. Empty: a build the port knows.
    std::string_view like = {};
    // Of such a build: the addresses in the known one's code that the runtime names itself (flipper/games:
    // calls' return addresses), each with where it is here. By the known build's.
    std::span<const std::pair<uint32_t, uint32_t>> sites = {};
    // And the library places it does without, as they weren't found. In neither `places` nor `not_linked`.
    std::span<const Unfound> unfound = {};

    bool triforce() const { return console == Console::Triforce; }
    bool checked() const { return !sha256.empty() && like.empty(); }
    // The build the port knows this game by: for what is the same in all its regions.
    std::string_view known_id() const { return like.empty() ? disc_id : like; }
    bool offers_language(unsigned code) const { return code < 8 && (languages >> code & 1u) != 0; }
    const Place* place(std::string_view name) const;
    // The address of a place; 0 when the description has none.
    uint32_t address(std::string_view name) const;
    bool lacks(std::string_view name) const;  // in not_linked
    bool not_found(std::string_view name) const;  // in unfound
    // Why the game can't be built or started yet: a module (modules) whose code isn't lifted,
    // named; "" when there is none. The lifter and the runtime stop with it.
    std::string missing_module() const;
    // Whether a card file with this game code (4 bytes) and maker code (2)
    // belongs to this game.
    bool shares_card_file(const uint8_t* game_and_maker, std::string_view own_maker) const;
};

// The games, in the order their programs are listed (the shape source isn't one).
std::span<const Build> builds();
// The description of main.dol (a game's, or the shape source's), by its SHA-256
// (lower-case hex); nullptr if none.
const Build* build_for(std::string_view sha256_hex);
const Build* build_for(const Dol& dol);
// A game's description by its disc ID and revision; nullptr for a disc this port doesn't know.
const Build* region_for(std::string_view disc_id, unsigned revision);
// The shape source (GEZE8P): the build the shapes come from, and the tests'.
const Build& pinned_build();

// A description found by shape, with the storage its places need (keep it
// alive while it is in use).
struct FoundBuild {
    Build build{};
    std::vector<Place> places;
    std::vector<MemoryRoutine> memory_routines;
    std::vector<std::string_view> missing;  // places the shapes didn't find (optional ones left out)
    std::vector<uint32_t> anchor_from, anchor_to;  // the shape source's functions found again (sdk_match's anchors)
    std::string problem;  // why nothing could be matched
    bool ok() const { return problem.empty() && missing.empty(); }
    // Where a function of the shape source, by its address there, is in this one; 0 if not found.
    uint32_t anchor(uint32_t pinned_address) const;
};
// The shape source's places found again in `dol` (sdk_match.hpp), as a description
// with `region`'s settings: candidates for a build's table.
FoundBuild find_by_shape(const Build& region, const Dol& dol);
// What wasn't found, as a message ("" if all was).
std::string describe_missing(const FoundBuild& found);

// The build the runtime is running, once main.dol has chosen it (boot.cpp);
// nullptr before.
const Build* running_build();
void set_running_build(const Build& build);

// Checks the parts of a description that the build's own code can confirm:
//  - __init_registers' lis/ori pairs set r1, r2 and r13 to _stack_addr,
//    _SDA2_BASE_ and _SDA_BASE_;
//  - __start has a bl to each of DBInit, OSInit, __init_user, main and exit;
//  - every code place is a function's first instruction (is_function: the
//    lifter's function discovery, or the lifted program's table);
//  - every data place with a witness is referred to by the witness's code
//    (a lis/addi, lis/ori or lis/load-store pair, or an r13/r2-relative one),
//    or an address within 256 bytes of it is.
// Empty if all agree, else what doesn't, one line each.
std::string verify_build(const Build& build, const Dol& dol, const std::function<bool(uint32_t)>& is_function);

}  // namespace qilin
