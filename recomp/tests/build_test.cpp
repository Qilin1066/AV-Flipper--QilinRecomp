// The builds' descriptions (builds.hpp) without a disc: the four games (their tables' consistency,
// what they say their programs don't contain, their consoles and card files) and the shape source's
// table. With a main.dol as an argument, also verify_build against its code; for GEZE8P's, that the
// shape matcher (sdk_match.hpp) finds every place again where the table has it.
#include <cstdio>
#include <cstring>
#include <iterator>
#include <set>
#include <string>
#include <string_view>

#include "builds.hpp"
#include "dol.hpp"
#include "sdk_match.hpp"

namespace {
int g_failed = 0;
void check(bool ok, const std::string& what) {
    if (!ok) ++g_failed;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
}
}  // namespace

int main(int argc, char** argv) {
    using namespace qilin;
    const Build& pinned = pinned_build();
    check(pinned.disc_id == "GEZE8P" && pinned.revision == 0 && pinned.checked(), "the shape source is GEZE8P revision 0, by its SHA-256");
    check(build_for(pinned.sha256) == &pinned && !build_for("00"), "chosen by main.dol's SHA-256 alone");
    // A few of its places.
    struct Known {
        const char* name;
        uint32_t address;
    };
    constexpr Known kKnown[] = {
        {"__start", 0x80003154u},          {"main", 0x8000EED8u},          {"OSInit", 0x801D2154u},
        {"OSGetTime", 0x801D98B8u},        {"OSLink", 0x801D664Cu},        {"GXLoadPosMtxImm", 0x801F7A6Cu},
        {"_SDA_BASE_", 0x802CB900u},       {"_SDA2_BASE_", 0x802CE2E0u},   {"_stack_addr", 0x802DD370u},
        {"Scb", 0x80286E40u},              {"DefaultThread", 0x802872B0u}, {"game_SetPerspective", 0x8020CD80u},
        {"game_LookAt", 0x8020CC6Cu},      {"game_MatrixCurrent", 0x802C6200u},
        {"game_ScreenSpaceMatrix", 0x80217248u},
    };
    bool known = true;
    for (const Known& k : kKnown) known &= pinned.address(k.name) == k.address;
    check(known, "GEZE8P's places where its game has them");
    check(pinned.address("no such place") == 0 && pinned.place("no such place") == nullptr, "a place it hasn't: none");

    // Every table: consistent in itself.
    const auto consistent = [&](const Build& b) {
        const std::string id(b.disc_id);
        std::set<std::string_view> names;
        std::string repeated, unwitnessed, both, twice, routines;
        for (const Place& p : b.places) {
            if (!names.insert(p.name).second || p.address == 0) repeated += " " + std::string(p.name);
            if (!p.witness.empty() && (!b.place(p.witness) || !b.place(p.witness)->code)) unwitnessed += " " + std::string(p.name);
            if (b.lacks(p.name)) both += " " + std::string(p.name);
        }
        std::set<std::string_view> left_out;
        for (const std::string_view n : b.not_linked)
            if (!n.empty() && !left_out.insert(n).second) twice += " " + std::string(n);
        for (const MemoryRoutine& r : b.memory_routines)
            if (!b.place(r.place) || r.size == 0) routines += " " + std::string(r.place);
        check(repeated.empty(), id + ": every place named once, with an address" + repeated);
        check(unwitnessed.empty(), id + ": every data place's witness is a function of the table" + unwitnessed);
        check(both.empty() && twice.empty(), id + ": nothing not linked is a place too, or listed twice" + both + twice);
        check(routines.empty(), id + ": the memory routines are places of the table" + routines);
        std::string start;
        for (const char* name : {"__start", "__init_registers", "_stack_addr", "_SDA_BASE_", "_SDA2_BASE_", "_rom_copy_info",
                                 "_bss_init_info", "DBInit", "OSInit", "__init_user", "main", "exit"})
            if (!b.address(name)) start += std::string(" ") + name;
        check(start.empty(), id + ": what the runtime starts the program with is described" + start);
    };
    consistent(pinned);

    // The games: each by its own main.dol, the same as identify's (dol.cpp), and no other.
    struct Game {
        const char* id;
        Console console;
        bool japanese;
    };
    constexpr Game kGames[] = {{"GMBE8P", Console::GameCube, false}, {"GM2E8P", Console::GameCube, false},
                               {"GFZE01", Console::GameCube, false}, {"GFZJ8P", Console::Triforce, true}};
    check(builds().size() == std::size(kGames) && known_builds().size() == std::size(kGames), "four games");
    for (const Game& g : kGames) {
        const Build* b = region_for(g.id, 0);
        check(b != nullptr, std::string(g.id) + ": described");
        if (!b) continue;
        const KnownBuild* identify = known_build(b->sha256);
        check(b->checked() && build_for(b->sha256) == b && identify && identify->disc_id == b->disc_id &&
                  identify->revision == b->revision && identify->title == b->title,
              std::string(g.id) + ": chosen by its main.dol, as identify has it");
        check(b->console == g.console && b->triforce() == (g.console == Console::Triforce) && b->japanese == g.japanese &&
                  b->video == Video::Ntsc && b->memory_size >= 24u << 20,
              std::string(g.id) + ": its console");
        check(b->offers_language(0) && b->offers_language(b->default_language) && !b->offers_language(1), std::string(g.id) + ": one language");
        const std::string own = g.id;
        check(b->shares_card_file(reinterpret_cast<const uint8_t*>(own.data()), std::string_view(own).substr(4)),
              std::string(g.id) + ": its own card files are its own");
        consistent(*b);
    }
    // F-Zero AX finds F-Zero GX's files, asked for as GX's maker's (card.cpp gives the slot's); not the reverse.
    const auto file = [](const char* id) { return reinterpret_cast<const uint8_t*>(id); };
    check(region_for("GFZJ8P", 0)->shares_card_file(file("GFZE01"), "01") && !region_for("GFZJ8P", 0)->shares_card_file(file("GFZE01"), "8P") &&
              !region_for("GFZE01", 0)->shares_card_file(file("GFZJ8P"), "8P"),
          "GFZJ8P finds a USA F-Zero GX's save");
    // Every module is lifted. F-Zero GX's module 1 is made by another module of its list, which is a
    // REL on the disc and comes first; the others are all RELs.
    for (const Build& b : builds()) {
        check(b.missing_module().empty(), std::string(b.disc_id) + ": every module of its is lifted");
        unsigned made = 0;
        bool found = true;
        for (size_t n = 0; n < b.modules.size(); ++n) {
            const std::string_view loader = b.modules[n].loader;
            if (loader.empty()) continue;
            ++made;
            bool before = false;
            for (size_t k = 0; k < n; ++k) before = before || (b.modules[k].path == loader && b.modules[k].loader.empty());
            found = found && before;
        }
        check(found && made == (b.disc_id == "GFZE01" ? 1u : 0u), std::string(b.disc_id) + ": the modules that aren't RELs name their loader");
    }
    // What a build with a module missing says: the module's number and its file.
    {
        const RelModule gap[] = {{"some/file.bin", 5, "", 0, 0x81900000u, 0x82800000u}};
        Build b = pinned;
        b.modules = gap;
        const std::string missing = b.missing_module();
        check(missing.find("module 5 ") != std::string::npos && missing.find("some/file.bin") != std::string::npos, "a missing module is named");
    }
    check(!region_for("GEZE8P", 0) && !region_for("GMBE8P", 1) && !region_for("GMSE01", 0), "no other disc is a game of this port");
    check(!pinned.lacks("OSInit") && !pinned.lacks(""), "a build lacks only what it lists");

    // A card file of another region of the same game, from the same maker, where the description names it.
    const auto shares = [&](const char* code) { return pinned.shares_card_file(reinterpret_cast<const uint8_t*>(code), "8P"); };
    check(shares("GEZE8P") && shares("GEZP8P") && shares("GEZJ8P"), "a card file of any region of the game is shared");
    check(!shares("GEZX8P") && !shares("GEZP01") && !shares("GMSE01"), "nor another game's, or another maker's");

    if (argc >= 2) {  // a main.dol: a game's, or GEZE8P's
        const auto dol = Dol::load(argv[1]);
        const Build* b = dol ? build_for(*dol) : nullptr;
        check(b != nullptr, "the main.dol given is a described build's");
        if (b) {
            const std::string verify = verify_build(*b, *dol, [&](uint32_t a) {
                for (const Place& p : b->places)
                    if (p.code && p.address == a) return true;
                return false;
            });
            if (!verify.empty()) std::printf("%s", verify.c_str());
            check(verify.empty(), std::string(b->disc_id) + ": its places agree with its code");
        }
        if (b == &pinned) {
            const std::string problems = sdk::check_pinned(*dol);
            if (!problems.empty()) std::printf("%s", problems.c_str());
            check(problems.empty(), "the shapes find every place of the table where it has it");
        }
    }
    std::printf(g_failed ? "%d failed\n" : "all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
