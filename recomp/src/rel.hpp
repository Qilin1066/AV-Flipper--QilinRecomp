#pragma once

#include "dol.hpp"

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <set>

namespace qilin {

// A relocatable module of one build (Build::modules; the tables are modules_<id>.inc). Its
// place in that list is its number everywhere: in the lifted code's deltas
// (qilin::rt::g_rel_delta) and in the runtime. Several files may share a module ID.
//
// A module whose `path` isn't a REL names its `loader`: the module of the list whose prolog makes
// the REL of it (module_loader.hpp). `sha256` and `size` are then that REL's (rel_extent), not the
// file's.
//
// `address` and `bss` are where the lifter places it: outside the console's memory (from
// kModuleBase), so no address the game uses can be mistaken for a lifted one, no two modules
// overlap, and every branch between the main.dol and a module, or two modules, is in range.
// The runtime moves the code to wherever the game links the module (rel_module.cpp).
struct RelModule {
    std::string_view path;    // on the disc: "mkb2.main_loop.rel"
    uint32_t id;              // its module ID, which other modules' import tables name
    std::string_view sha256;  // of the file; empty: a module known only by its ID, not lifted
    uint32_t size;            // of the file, in bytes
    uint32_t address, bss;    // the lifter's placement
    std::string_view loader = {};  // a module's path; empty: the file is the REL
    bool lifted() const { return !sha256.empty(); }
};

inline constexpr uint32_t kModuleBase = 0x81900000u;

inline constexpr uint32_t kModuleLimit = 0x84000000u;

// Where a section of a module known only by its ID is taken to be: its contents, and so its
// sections' sizes, aren't known. The text (section 1) must be within a branch's reach; the
// rest lie a megabyte apart from `bss`. Nothing runs or reads there: the runtime stops when
// the game links such a module.
inline constexpr uint32_t unlifted_section(const RelModule& m, unsigned section) {
    return section == 1 ? m.address : m.bss + (uint32_t{section} << 20);
}

// Where a relocation against another module points, for RelImage::link.
struct RelTarget {
    uint32_t address = 0;
    int slot = -1;  // the delta (qilin::rt::g_rel_delta) that moves it: 2 * number, + 1 in its BSS
};
// (module ID, section, offset in it); nothing for a module that isn't linked now, whose
// relocations then stay open. An error is a reason to refuse the module.
using RelResolver = std::function<std::expected<std::optional<RelTarget>, std::string>(uint32_t module, unsigned section, uint32_t offset)>;

// The size of a REL in memory, with more after it: to the end of its last section, table or
// relocation stream. An error if it isn't one.
std::expected<uint32_t, std::string> rel_extent(std::span<const uint8_t> bytes);

// Flatten a REL (versions 1 to 3) at a known guest placement: the ahead-of-time lifter's, or the
// one the game chose, to compare with what the game linked. The running guest still owns
// allocation, zeroing, and dynamic linking.
struct RelImage {
    std::vector<uint8_t> file;
    std::vector<DolSection> sections;
    std::array<uint32_t, 3> entries{}; // prolog, epilog, unresolved handler
    // The addis instructions in the module's text that take the high half of an address in
    // a module, with that address's delta slot (RelTarget): 0 or 1 for the module's own
    // sections and BSS when it is number 0. The game links a module wherever its heap has
    // room, so the lifted code adds the distance from the lifter's placement at run time
    // there (qilin::rt::g_rel_delta); the low halves, added to those registers, then follow.
    std::map<uint32_t, uint8_t> ha_relocations;
    // The words (offsets in the file) with a relocation against a module that isn't linked.
    std::set<uint32_t> open;
    uint32_t id = 0;
    uint32_t end = 0;  // of its last section with file data: what stays in memory (OSLinkFixed drops the rest)
    uint8_t bss_section = 0;

    // The sections and entry points at a placement, before any relocation.
    static std::expected<RelImage, std::string> place(std::span<const uint8_t> bytes, uint32_t address, uint32_t bss);
    // `number` is the module's in its build's list; `others` answers for every module it
    // imports but the main.dol and itself (none: it may import no other).
    static std::expected<RelImage, std::string> link(std::span<const uint8_t> bytes, uint32_t address, uint32_t bss,
                                                     unsigned number = 0, const RelResolver& others = {});
};

} // namespace qilin
