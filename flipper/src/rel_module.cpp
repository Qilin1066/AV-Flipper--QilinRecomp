// The game's relocatable modules (.rel files): code it loads from the disc and links itself,
// wherever its heap has room, several at once and each in turn at other places.
//
// Their code was lifted ahead of time, each at a placement of its own (rel.hpp, RelModule); the
// lifted code adds the distance from there wherever it forms an address in a module or its BSS,
// and calls into a module as linked reach its lifted functions (rt::link_module). That is set
// here, as OSLink or OSLinkFixed (lifted, wrapped) returns. First the module is recognised: by
// the module ID in its header, then by its code, which must be word for word what linking one of
// the build's files with that ID gives, at the game's placement, among the modules linked now. A
// module the build doesn't list, or whose code differs, or that isn't lifted, stops the game.
//
// A module that isn't a REL on the disc (RelModule::loader) is one the game makes in memory, with
// its own lifted code. There is no file to link again: the REL is taken from memory as the game
// hands it to OSLink, and must have the hash of the one the lifter's run of that code made.
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "boot.hpp"
#include "build.hpp"
#include "qilin/disc/disc.hpp"
#include "held.hpp"
#include "module_bytes.hpp"
#include "qilin/rt/report.hpp"
#include "qilin/rt/system.hpp"
#include "rel.hpp"
#include "sha256.hpp"

namespace avf {
namespace rt = qilin::rt;
using rt::Cpu;

namespace {

struct Loaded {
    std::string name;               // the file's path (messages; rt::link_module keeps a pointer)
    std::vector<uint8_t> file;      // the REL before linking, once the game has linked it
    std::optional<qilin::RelImage> image;  // as linked, while it is
    uint32_t address = 0;
    // The code as the game left it when it unlinked the module: address and bytes of each section.
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> left;
};

// By number: the build's list. (Only the thread that links touches it: the game's.)
std::vector<Loaded>& modules() {
    static std::vector<Loaded> all = [] {
        std::vector<Loaded> out(build::current().modules.size());
        if (out.size() > rt::kMaxModules)
            rt::fatal(nullptr, "the build has %zu relocatable modules; the runtime has room for %u", out.size(), rt::kMaxModules);
        for (size_t n = 0; n < out.size(); ++n) out[n].name = build::current().modules[n].path;
        return out;
    }();
    return all;
}

// The modules' files as the game reads them, by number.
ModuleBytes& kept() {
    static ModuleBytes& files = [] () -> ModuleBytes& {
        ModuleBytes& made = *new ModuleBytes;  // (never destroyed: the reader thread may be in it at exit)
        for (const auto& m : build::current().modules) {
            const auto* entry = m.loader.empty() && m.lifted() ? game_disc().find(m.path) : nullptr;
            if (entry && !entry->directory) made.add(entry->offset, entry->size);
            else made.add(0, 0);
        }
        return made;
    }();
    return files;
}

// The file from the disc, which must be the one the code was lifted from.
const std::vector<uint8_t>& file_of(size_t n) {
    Loaded& m = modules()[n];
    if (!m.file.empty()) return m.file;
    const std::string_view loader = build::current().modules[n].loader;
    if (!loader.empty()) rt::fatal(nullptr, "%s was linked, but not taken from memory before", m.name.c_str());
    const auto& disc = game_disc();
    const auto* entry = disc.find(m.name);
    if (!entry || entry->directory) rt::fatal(nullptr, "the disc has no %s", m.name.c_str());
    std::vector<uint8_t> file;
    if (auto read_by_game = kept().take(n)) {
        file = std::move(*read_by_game);
    } else {  // (the game read it otherwise than from its start to its end)
        const held::Wait wait("the game's thread", "a module read from the disc image");
        rt::log("%s is read again from the disc image: the game hasn't read it whole itself", m.name.c_str());
        file.resize(entry->size);
        if (const auto read = disc.read_file(*entry, 0, file); !read)
            rt::fatal(nullptr, "can't read %s from the disc: %s", m.name.c_str(), read.error().c_str());
    }
    if (qilin::sha256_hex(file) != build::current().modules[n].sha256)
        rt::fatal(nullptr, "%s differs from the module the game was lifted with", m.name.c_str());
    m.file = std::move(file);
    return m.file;
}

// rt::set_stale_code_check: nothing has been written over the code of a module that was unlinked.
bool code_still_there(unsigned n) {
    if (n >= modules().size() || modules()[n].left.empty()) return false;
    for (const auto& [address, bytes] : modules()[n].left)
        if (std::memcmp(rt::guest_ptr(address), bytes.data(), bytes.size()) != 0) return false;
    return true;
}

// Where a relocation against another module points now: nothing while it isn't linked.
std::expected<std::optional<qilin::RelTarget>, std::string> linked_target(uint32_t id, unsigned section, uint32_t offset) {
    for (size_t n = 0; n < modules().size(); ++n) {
        const Loaded& m = modules()[n];
        if (!m.image || m.image->id != id) continue;
        if (section >= m.image->sections.size() || offset > m.image->sections[section].size)
            return std::unexpected("the target is outside " + m.name + "'s section " + std::to_string(section));
        const auto& s = m.image->sections[section];
        return qilin::RelTarget{s.address + offset, static_cast<int>(2 * n + (s.offset ? 0 : 1))};
    }
    return std::optional<qilin::RelTarget>{};
}

// The first word of the module's code in memory that isn't what linking gave, if any. A word with
// a relocation against a module that isn't linked is the game's to fill in when that one is.
std::optional<uint32_t> first_difference(const qilin::RelImage& image) {
    for (const auto& s : image.sections) {
        if (!s.text || !s.size) continue;
        const uint8_t* const here = rt::guest_ptr(s.address);
        const uint8_t* const want = image.file.data() + s.offset;
        if (std::memcmp(here, want, s.size) == 0) continue;
        for (uint32_t i = 0; i < s.size; i += 4)
            if (std::memcmp(here + i, want + i, 4) != 0 && !image.open.contains(s.offset + i)) return s.address + i;
    }
    return std::nullopt;
}

// After the game linked the module at `address`: which of the build's it is, and its code as lifted.
void linked(Cpu& c, uint32_t address, uint32_t bss) {
    const uint32_t id = rt::peek32(address);
    const auto list = build::current().modules;
    std::string tried;
    for (size_t n = 0; n < list.size(); ++n) {
        if (list[n].id != id) continue;
        Loaded& m = modules()[n];
        if (!list[n].lifted())
            rt::fatal(&c, "the game linked module %u at %08X (%s), which isn't lifted: its code can't run", id, address, m.name.c_str());
        // (By number, not by the build's: a copy linked before must be unlinked first.)
        if (m.image && m.address != address) {
            tried += " " + m.name + " (is still linked);";
            continue;
        }
        auto image = qilin::RelImage::link(file_of(n), address, bss, static_cast<unsigned>(n), linked_target);
        if (!image) {
            tried += " " + m.name + " (" + image.error() + ");";
            continue;
        }
        if (const auto at = first_difference(*image)) {
            char text[48];
            std::snprintf(text, sizeof text, " (differs at %08X);", *at);
            tried += " " + m.name + text;
            continue;
        }
        rt::link_module(static_cast<unsigned>(n), {m.name.c_str(), image->end, list[n].address, list[n].bss, address, bss});
        m.image = std::move(*image);
        m.left.clear();
        m.address = address;
        rt::log("module %u, %s: linked at %08X, BSS at %08X", id, m.name.c_str(), address, bss);
        return;
    }
    if (tried.empty()) rt::fatal(&c, "the game linked module %u at %08X, which the build doesn't list", id, address);
    rt::fatal(&c, "the game linked module %u at %08X (BSS %08X), whose code is none of the build's with that ID:%s", id, address, bss, tried.c_str());
}

// Before the game links the module at `address`: if it is one the game makes itself, the REL as it is there.
void take_made(Cpu& c, uint32_t address) {
    const uint32_t end = 0x80000000u + build::current().memory_size;
    if (address < 0x80000000u || address >= end || end - address < 4) return;  // (OSLink's to refuse)
    const uint32_t id = rt::peek32(address);
    const auto list = build::current().modules;
    for (size_t n = 0; n < list.size(); ++n) {
        if (list[n].id != id || list[n].loader.empty()) continue;
        Loaded& m = modules()[n];
        const std::span<const uint8_t> here(rt::guest_ptr(address), end - address);
        const auto size = qilin::rel_extent(here);
        if (!size) rt::fatal(&c, "module %u at %08X, which the game made of %s, isn't a REL: %s", id, address, m.name.c_str(), size.error().c_str());
        std::vector<uint8_t> file(here.begin(), here.begin() + *size);
        if (const std::string hash = qilin::sha256_hex(file); hash != list[n].sha256)
            rt::fatal(&c, "module %u at %08X, which the game made of %s, isn't the module the game was lifted with (SHA-256 %s)", id, address,
                      m.name.c_str(), hash.c_str());
        m.file = std::move(file);
    }
}

// OSLink(module, bss) -> BOOL; OSLinkFixed the same, for a module whose relocations are then dropped
void link_with(Cpu& c, const char* place) {
    const uint32_t module = c.r[3], bss = c.r[4];
    take_made(c, module);
    rt::wrapped(build::at(place))(c);
    if (c.r[3]) linked(c, module, bss);
    else rt::log("%s refused the module at %08X (BSS %08X)", place, module, bss);
}
void OSLink(Cpu& c) { link_with(c, "OSLink"); }
void OSLinkFixed(Cpu& c) { link_with(c, "OSLinkFixed"); }

// OSUnlink(module) -> BOOL
void OSUnlink(Cpu& c) {
    const uint32_t module = c.r[3];
    rt::wrapped(build::at("OSUnlink"))(c);
    if (!c.r[3]) return;
    for (size_t n = 0; n < modules().size(); ++n) {
        Loaded& m = modules()[n];
        if (!m.image || m.address != module) continue;
        rt::unlink_module(static_cast<unsigned>(n));
        m.left.clear();
        for (const auto& s : m.image->sections) {
            if (!s.text || !s.size) continue;
            const uint8_t* const code = rt::guest_ptr(s.address);
            m.left.emplace_back(s.address, std::vector<uint8_t>(code, code + s.size));
        }
        rt::set_stale_code_check(code_still_there);
        m.image.reset();
        rt::log("%s: unlinked from %08X", m.name.c_str(), module);
        return;
    }
    rt::fatal(&c, "the game unlinked a module at %08X, where none is linked", module);
}

const build::Native kWrappers[] = {
    {"OSLink", OSLink, "OSLink (the modules' placement)"},
    {"OSLinkFixed", OSLinkFixed, "OSLinkFixed (the modules' placement)"},
    {"OSUnlink", OSUnlink},
};

}  // namespace

void keep_module_bytes(uint64_t offset, std::span<const uint8_t> bytes) { kept().read(offset, bytes); }

std::span<const rt::Provided> rel_replacements() {
    static std::vector<rt::Provided> at;  // (the running build's addresses)
    return build::resolve(kWrappers, at);
}

}  // namespace avf
