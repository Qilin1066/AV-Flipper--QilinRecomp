// A build this port doesn't know, described from the one it knows of the same game: another region's
// disc, or another revision of it (docs/design.md, "Builds and regions").
//
// For each known build shapes_<id>.inc has the shapes of its functions around every place of its table
// and in every range of its plan: hashes of their instructions, how long they are, which functions they
// call and which data they refer to, by address. No code of a game is in it. `qilin shapes` writes it
// from the known disc.
//
// A function of the unknown build is one of the known build's when its code is the same (two hashes,
// below) and it is the only one that can be: by its hash alone if no other function on either side has
// it, else by what is known around it (the functions that call it, that it calls, the data it refers
// to, its neighbours). Each match gives more to know the next ones by. Where two would do, or
// something known speaks against it, there is no match: nothing is ever chosen between two.
//
// Developer tool code: std::format is fine here.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "builds.hpp"
#include "cfg.hpp"
#include "dol.hpp"
#include "region.hpp"

namespace qilin::region {

// ---- a program's functions, as the matcher sees them ----

struct Function {
    uint32_t address = 0;
    uint32_t words = 0;
    // Of the instructions with only what a link changes left out: branch targets and addresses.
    uint64_t strict = 0;
    // With every offset and most constants left out too (sdk_match.hpp's mask_word): the same
    // instructions, perhaps over structures laid out otherwise.
    uint64_t loose = 0;
    std::vector<uint32_t> calls;  // the functions it calls or branches to, in its code's order
    std::vector<uint32_t> refs;   // the addresses it forms, in its code's order
};

inline constexpr size_t kMostRefs = 48;

struct Program {
    std::vector<Function> functions;  // by address: every one
    uint32_t r13 = 0, r2 = 0, stack = 0, entry = 0;
    // The function at an address: its number, or -1.
    int at(uint32_t address) const;
};
// The program as linked for analysis (the modules' sections added), its functions found by `cfg`.
// `problem` says why there is nothing to match (no start-up code that sets the registers).
Program read_program(const Dol& dol, const Cfg& cfg, std::string& problem);

// ---- what is kept of a known build ----

struct Shape {
    uint32_t address, words;
    uint64_t strict, loose;
    uint32_t order;                       // its number among all the build's functions
    uint16_t strict_count, loose_count;   // how many of all the build's functions have each hash (this one too)
    bool alone;                           // no other has its loose hash, its calls and its references
    uint32_t calls, call_count, refs, ref_count;  // in Shapes::addresses
};
// A datum of its table: the `reference`th address the function forms, plus `delta`.
struct Recipe {
    std::string_view place;
    uint32_t function, reference;
    int32_t delta;
};
// An address in its code that the runtime names itself (flipper/games, flipper/src/triforce): a call's
// return address, or a function. `needed`: the game doesn't run without it.
struct Site {
    uint32_t address, function;
    bool needed;
};
struct Shapes {
    std::string_view disc_id;  // the known build
    std::span<const Shape> functions;  // by address
    std::span<const uint32_t> addresses;
    std::span<const Recipe> recipes;
    std::span<const Site> sites;
};
// A game's; nullptr if there are none for that disc ID.
const Shapes* shapes_of(std::string_view known_disc_id);

// ---- matching ----

struct Match {
    // By the shape's number: the function's in the program, or -1.
    std::vector<int> to;
    // By the function's number in the program: the shape's, or -1.
    std::vector<int> from;
    std::vector<bool> strict;                 // by the shape's number: matched, and the same code
    std::map<uint32_t, uint32_t> data;        // the known build's data found again
    // A function of the known build by its address: where it is here, 0 if not found.
    uint32_t function(const Shapes& known, const Program& program, uint32_t address, bool strictly = false) const;
};
// Whether a function of the known build can be one of the program's at all, by the module each is in.
using SameModule = std::function<bool(uint32_t known, uint32_t here)>;
// The names the other known builds' tables give to code speak too: a function whose code is another routine's
// there isn't taken for this one, and one whose code two routines share needs more than its code to be known by.
// `hidden`: a known build whose table and shapes are left out of that (the tests, for one that must be found).
Match match(const Shapes& known, const Program& program, const SameModule& same_module = {}, std::string_view hidden = {});

// Where a datum of the known build's table is, by its recipes; 0 if they don't give it, or not one alone.
uint32_t datum(const Shapes& known, const Program& program, const Match& match, std::string_view place);

// Where a place of the known build's table is, 0 if not found. The game's own (game_*) only where the code is
// the same: the runtime counts on what is in it.
uint32_t place_here(const Shapes& known, const Program& program, const Match& match, const Place& place);

struct PlanRow {
    uint32_t start, end;
    std::string plan, library;
};

// Where every place of the known build's table is, and how it was found. After place_here, for a library's:
//  - by the other games' shapes, whose libraries are of other dates: where the same code is, by them all;
//  - __start is where main.dol starts, and main what it calls between __init_user and exit;
//  - a routine the runtime replaces, whose own code changed: where two or more functions that are the same code
//    call it, and with a neighbour it has in the known build;
//  - or by the order its library is linked in: OSInit after DBInit in __start, the one function between two
//    that lie around it in a known build, or in its turn between two that are known, calling the same.
// `left_out` (address 0): every function where it would be is another, so the linker left it out.
enum class How : uint8_t { missing, same, alike, other_game, start, calls, left_out };
struct Where {
    uint32_t address = 0;
    How how = How::missing;
};
std::map<std::string_view, Where> find_places(const Shapes& known, const std::vector<PlanRow>& known_plan, const Dol& dol, const Program& program,
                                              const Match& match, std::string_view hidden = {});

// ---- the description made of it ----

struct Found {
    FoundRegion region;             // for the lifter, and for the runtime (builds.hpp)
    std::vector<PlanRow> plan;
    // What the game can't run without and wasn't found, or not surely. What it can do without is in
    // region.unfound (region_needs.hpp).
    std::vector<std::string> needed;
    std::string report;             // one line, for a player to send
    size_t places_right = 0;            // of the known build's, found
};
// The description of `program` from the known build's table, plan and shapes, with its places as find_places
// has them; `modules` is its own list.
Found describe(const Build& known, const Shapes& shapes, const std::vector<PlanRow>& known_plan, const Dol& dol, const Program& program,
               const Match& match, const std::map<std::string_view, Where>& found, std::string_view disc_id, unsigned revision, std::vector<RelModule> modules);

// ---- shapes_<id>.inc ----

// Its text, from the known build's own program. `sites`: the addresses the runtime names (Site; `function` 0).
std::string write_shapes(const Build& known, const Program& program, const std::vector<PlanRow>& plan, std::vector<Site> sites);

}  // namespace qilin::region
