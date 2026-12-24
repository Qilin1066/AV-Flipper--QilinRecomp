// The build being run: every place in the game's code or data the runtime
// names comes from its description (recomp/src/builds.hpp), by name, never from
// a constant here (docs/design.md, "Builds and regions"). boot.cpp's load_game
// chooses it by main.dol before anything is provided or run; the tests choose
// the shape source, GEZE8P.
//
// What a build has not:
//  - A library routine the runtime replaces and the game's program doesn't
//    contain is written out in the build's not_linked list
//    (recomp/src/not_linked_<id>.inc) and skipped, said in the log. One in
//    neither list stops the program (check_described), with every such name.
//    A build described by its likeness has a third (Build::unfound): what wasn't
//    found in it and it does without, said loudly at the start (boot.cpp).
//  - A place of the game's own code (game_*), and any other place only an
//    enhancement needs (resolve_hooks), may simply be absent: that enhancement
//    is off in that game, said in the log.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "builds.hpp"
#include "qilin/rt/system.hpp"

namespace avf::build {

// The running build; stops if main.dol hasn't chosen one yet.
inline const qilin::Build& current() {
    const qilin::Build* b = qilin::running_build();
    if (!b) qilin::rt::fatal(nullptr, "a place in the game was asked for before main.dol chose its build");
    return *b;
}

// Whether the running build has the place: for what is optional.
inline bool has(std::string_view place) { return current().address(place) != 0; }

// Whether the running build is one whose own code flipper/games describes beyond the places: the return
// addresses its hooks tell callers by, and the numbers its modes and scenes have. Another region's release or
// a later revision has it where all of the cameras' code was found to be the same (region_match.hpp: its table
// then has them, and `known` below gives the addresses) and every function known to use the numbers too, which
// makes them likely the same, not certainly. Otherwise what needs them stays off.
inline bool hand_described() {
    const qilin::Build* b = qilin::running_build();
    if (b && !b->like.empty()) return b->address("game_ApplyCamera") != 0;
    if (!b || b->revision != 0) return false;
    for (const std::string_view id : {"GMBE8P", "GM2E8P", "GFZE01", "GFZJ8P"})
        if (b->disc_id == id) return true;
    return false;
}

// The address of a place in the running build; 0 if its program doesn't contain it (not_linked) or it wasn't
// found and isn't needed (unfound);
// stops if its description says nothing of it.
inline uint32_t find(std::string_view place) {
    const qilin::Build& b = current();
    const uint32_t a = b.address(place);
    if (!a && !b.lacks(place) && !b.not_found(place)) {
        const std::string name(place);
        qilin::rt::fatal(nullptr, "%s's description has no place %s, nor says its program doesn't contain it",
                         std::string(b.disc_id).c_str(), name.c_str());
    }
    return a;
}
// The same, for a place that must be there: stops if it isn't.
inline uint32_t at(std::string_view place) {
    const uint32_t a = find(place);
    if (!a) {
        const std::string name(place);
        qilin::rt::fatal(nullptr, current().not_found(place) ? "in %s's program %s wasn't found, which was needed"
                                                             : "%s's program doesn't contain %s, which was needed",
                         std::string(current().disc_id).c_str(), name.c_str());
    }
    return a;
}

// The runtime names some places inside the game's code by their address in the build the port knows (the
// callers' return addresses in flipper/games). In another region's build, described from that one
// (region.hpp), they are elsewhere: where such an address is here, 0 if it isn't known; and the other
// way, an address of the code that runs as the known build's, 0 if it is none of those.
inline uint32_t here(uint32_t known) {
    const qilin::Build& b = current();
    if (b.like.empty()) return known;
    for (const auto& [was, now] : b.sites)
        if (was == known) return now;
    return 0;
}
inline uint32_t known(uint32_t here) {
    const qilin::Build& b = current();
    if (b.like.empty()) return here;
    for (const auto& [was, now] : b.sites)
        if (now == here) return was;
    return 0;
}

// Where a place in the game's data is now. A relocatable module's is given in the build's table as
// the lifter placed the module; the game links it elsewhere. Stops if the module isn't linked.
class Data {
public:
    explicit Data(std::string_view place) : address_(at(place)) {
        const auto modules = current().modules;
        for (size_t n = 0; n < modules.size(); ++n)  // (their BSSs lie in the list's order)
            if (modules[n].bss <= address_) module_ = int(n);
        if (address_ < qilin::kModuleBase) module_ = -1;
        else if (module_ < 0) qilin::rt::fatal(nullptr, "%s (%08X) is in no module's BSS", std::string(place).c_str(), address_);
    }
    uint32_t operator()() const {
        if (module_ < 0) return address_;
        if (!qilin::rt::g_rel_linked[module_])
            qilin::rt::fatal(nullptr, "%08X is asked for while %s isn't linked", address_, std::string(current().modules[size_t(module_)].path).c_str());
        return address_ + qilin::rt::g_rel_delta[2 * module_ + 1];
    }
    bool linked() const { return module_ < 0 || qilin::rt::g_rel_linked[module_]; }

private:
    uint32_t address_;
    int module_ = -1;
};

// A native replacement, by the place it replaces.
struct Native {
    const char* place;            // its name in the builds' tables
    qilin::rt::Replacement fn;
    const char* label = nullptr;  // for messages; nullptr: the place's name
    bool one_region = false;      // only in some regions' SDK: a build that says nothing of it goes without, said in the log
};

// Places the natives resolved so far need that the running build says nothing of (check_described).
inline std::vector<std::string>& undescribed() {
    static std::vector<std::string> names;
    return names;
}

namespace detail {
inline std::span<const qilin::rt::Provided> resolve(std::span<const Native> natives, std::vector<qilin::rt::Provided>& out, bool hooks) {
    const qilin::Build& b = current();
    out.clear();
    std::string skipped, off;
    for (const Native& n : natives) {
        const std::string_view place = n.place;
        if (const uint32_t a = b.address(place)) out.push_back({a, n.label ? n.label : n.place, n.fn});
        else if (b.not_found(place)) continue;  // (named by boot.cpp)
        else if (b.lacks(place)) skipped += " " + std::string(place);
        else if (hooks || n.one_region || place.starts_with("game_")) off += " " + std::string(place);
        else undescribed().emplace_back(place);
    }
    if (!skipped.empty()) qilin::rt::log("not in %s's program, not replaced:%s", std::string(b.disc_id).c_str(), skipped.c_str());
    if (!off.empty()) qilin::rt::log("no such place in %s, left off:%s", std::string(b.disc_id).c_str(), off.c_str());
    return out;
}
}  // namespace detail

// The natives at the running build's addresses (kept in `out`, which the span shows).
inline std::span<const qilin::rt::Provided> resolve(std::span<const Native> natives, std::vector<qilin::rt::Provided>& out) {
    return detail::resolve(natives, out, false);
}
// The same for an enhancement's: a place the build hasn't is left off.
inline std::span<const qilin::rt::Provided> resolve_hooks(std::span<const Native> natives, std::vector<qilin::rt::Provided>& out) {
    return detail::resolve(natives, out, true);
}

// Once every library's natives are resolved: stops if the running build says nothing of a place
// one of them replaces, naming them all.
inline void check_described() {
    if (undescribed().empty()) return;
    std::string names;
    for (const std::string& n : undescribed()) names += " " + n;
    qilin::rt::fatal(nullptr, "%s: %zu places the runtime replaces are neither in its table nor in its list of what its program "
                     "doesn't contain:%s", std::string(current().disc_id).c_str(), undescribed().size(), names.c_str());
}

}  // namespace avf::build
