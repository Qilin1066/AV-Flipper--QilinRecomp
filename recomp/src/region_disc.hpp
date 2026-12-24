// Another region's or revision's disc, described (region_match.hpp): its modules listed, made and
// linked, its functions found and matched. Developer tool code: std::format is fine here.
#pragma once

#include <algorithm>
#include <cstdint>
#include <format>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cfg.hpp"
#include "modules.hpp"
#include "region.hpp"
#include "region_match.hpp"

namespace qilin::region {

// main.dol with a build's modules linked, and what the matcher sees of them.
struct Linked {
    std::unique_ptr<Dol> dol;
    std::unique_ptr<Cfg> cfg;
    Program program;
};
inline Linked link(const Dol& dol, const Modules& modules) {
    Linked l;
    l.dol = std::make_unique<Dol>(dol);
    for (const RelImage& m : modules.images())
        if (auto added = l.dol->add_analysis_sections(m.sections, m.file); !added) throw Failure{added.error()};
    l.cfg = std::make_unique<Cfg>(*l.dol);
    l.cfg->run(modules.entries());
    std::string problem;
    l.program = read_program(*l.dol, *l.cfg, problem);
    if (!problem.empty()) throw Failure{problem};
    return l;
}

// What a module's file is called whatever the region: "fze.movie.rel" in one is "fz.movie.rel" in another.
inline std::string_view kin(std::string_view path) {
    if (const size_t slash = path.rfind('/'); slash != std::string_view::npos) path.remove_prefix(slash + 1);
    const size_t dot = path.find('.');
    return dot != std::string_view::npos && path.find('.', dot + 1) != std::string_view::npos ? path.substr(dot + 1) : path;
}

// A function of a known build's module can only be one of the file of that name (kin) here, if there is one,
// and main.dol's only main.dol's when the modules' files have the same names.
inline SameModule by_file(const Build& known, const std::vector<RelModule>& here) {
    const auto file_of = [](std::span<const RelModule> list, uint32_t address) {
        const RelModule* in = nullptr;
        for (const RelModule& m : list)
            if (m.address <= address) in = !in || in->address < m.address ? &m : in;
        return address < kModuleBase || !in ? std::string_view{} : kin(in->path);
    };
    bool named_alike = false;
    for (const RelModule& a : known.modules)
        for (const RelModule& b : here) named_alike = named_alike || kin(a.path) == kin(b.path);
    return [=, modules = std::span<const RelModule>(here), of_known = known.modules](uint32_t was, uint32_t now) {
        if (!named_alike) return true;
        const std::string_view a = file_of(of_known, was), b = file_of(modules, now);
        return a == b || (!a.empty() && !b.empty() && std::ranges::none_of(modules, [&](const RelModule& m) { return kin(m.path) == a; }));
    };
}

// The disc's modules as a build's list: the files named as the known build's are, placed one after
// another as `qilin modules` places them. One the game makes itself has no hash yet: finish_made's.
inline std::vector<RelModule> list_modules(FoundRegion& keep, const Build& known, const disc::Disc& disc) {
    std::string prefix;
    bool first = true;
    for (const RelModule& m : known.modules) {
        if (!m.loader.empty()) continue;
        size_t same = 0;
        while (same < prefix.size() && same < m.path.size() && prefix[same] == m.path[same]) ++same;
        prefix = first ? std::string(m.path) : prefix.substr(0, same);
        first = false;
    }
    std::vector<const disc::Entry*> files;
    for (const auto& e : disc.entries())
        if (!e.directory && e.name.ends_with(".rel") && e.path.starts_with(prefix)) files.push_back(&e);
    if (files.empty())  // (another region's may be named otherwise: a language's letter)
        for (const auto& e : disc.entries())
            if (!e.directory && e.name.ends_with(".rel")) files.push_back(&e);
    std::ranges::sort(files, {}, [](const auto* e) { return e->path; });
    if (files.empty()) throw Failure{std::format("the disc has no modules (*.rel), as {}'s has", known.title)};
    std::vector<RelModule> list;
    const auto known_path = [&](std::string_view path) { return std::ranges::any_of(known.modules, [&](const RelModule& m) { return kin(m.path) == kin(path); }); };
    for (const auto* e : files) {
        const auto bytes = read_all(disc, *e);
        const auto placed = RelImage::place(bytes, kModuleBase, 0x82800000u);
        if (!placed) throw Failure{std::format("{}: {}", e->path, placed.error())};
        RelModule m{keep.keep(e->path), placed->id, keep.keep(sha256_hex(bytes)), static_cast<uint32_t>(bytes.size()), placed->end, read_be32(bytes.data() + 0x20)};
        // Two files with one ID: the one the known build has is the game's.
        const auto other = std::ranges::find(list, m.id, &RelModule::id);
        if (other == list.end()) list.push_back(m);
        else if (known_path(m.path) == known_path(other->path)) throw Failure{std::format("{} and {} are both module {}", other->path, m.path, m.id)};
        else if (known_path(m.path)) *other = m;
    }
    for (const RelModule& m : known.modules)
        if (!m.loader.empty()) {
            if (std::ranges::find(list, m.id, &RelModule::id) != list.end()) continue;
            if (const auto* e = disc.find(m.path); !e || e->directory) throw Failure{std::format("the disc has no {}, as {}'s has", m.path, known.title)};
            const auto loader = std::ranges::find(list, kin(m.loader), [](const RelModule& l) { return kin(l.path); });
            if (loader == list.end()) throw Failure{std::format("the disc has no module like {}, which loads {}", m.loader, m.path)};
            list.push_back({m.path, m.id, {}, 0, 0, 0, loader->path});
        }
    return list;
}
// Their placement: `address` and `bss` hold their sizes before.
inline void place(std::vector<RelModule>& list) {
    constexpr uint32_t bss_base = 0x82800000u;
    const auto up = [](uint32_t v) { return (v + 0xFFu) & ~0xFFu; };
    uint32_t at = kModuleBase, bss = bss_base;
    for (RelModule& m : list) {
        const uint32_t size = m.address, zero = m.bss;
        m.address = at, m.bss = bss;
        at = up(at + size), bss = up(bss + zero);
    }
    if (at > bss_base) throw Failure{"the modules' code runs into their BSS: the placement needs another base"};
}

inline Found find(const Dol& dol, const std::string& path, const DiscId& id, const Build& known, const std::vector<PlanRow>& known_plan) {
    const Shapes* shapes = shapes_of(known.disc_id);
    if (!shapes) throw Failure{std::format("there are no shapes of {}", known.title)};
    const auto disc = disc::Disc::open(native_path(path));
    if (!disc) throw Failure{disc.error()};
    FoundRegion interim;
    describe_header(interim, known, id.id, id.revision, dol.sha256);
    std::vector<RelModule> sizes = list_modules(interim, known, *disc);
    const auto described = [&](std::vector<RelModule> modules) {
        interim.modules = modules;
        interim.finish();
        const Linked l = link(dol, Modules(interim.build, dol, path));
        const Match m = match(*shapes, l.program, by_file(known, modules));
        return describe(known, *shapes, known_plan, dol, l.program, m, find_places(*shapes, known_plan, dol, l.program, m), id.id, id.revision, modules);
    };
    const auto placed = [&] {
        std::vector<RelModule> list = sizes;
        place(list);
        return list;
    };
    if (std::ranges::any_of(sizes, [](const RelModule& m) { return !m.lifted(); })) {
        // What the game's loader of them needs is in main.dol: found first, without them.
        const Found first = described(placed());
        for (RelModule& m : sizes) {
            if (m.lifted()) continue;
            for (const std::string_view name : {"game_ReadFile", "OSGetTick", "DVDOpen", "DVDClose", "OSLinkFixed", "__OSArenaLo", "__OSArenaHi", "__ArenaLo"})
                if (!first.region.build.address(name))
                    throw Failure{std::format("{} can't be made: {} wasn't found in main.dol. {}", m.path, name, first.report)};
            const auto bytes = make(*disc, dol, first.region.build, m);
            const auto image = RelImage::place(bytes, kModuleBase, 0x82800000u);
            if (!image) throw Failure{std::format("{}: {}", m.path, image.error())};
            m.id = image->id, m.sha256 = interim.keep(sha256_hex(bytes)), m.size = static_cast<uint32_t>(bytes.size());
            m.address = image->end, m.bss = read_be32(bytes.data() + 0x20);
        }
    }
    return described(placed());
}

}  // namespace qilin::region
