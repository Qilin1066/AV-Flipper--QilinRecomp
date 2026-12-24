// A disc's relocatable modules for the lifter: read, made where the game makes them, placed and linked
// with one another (rel.hpp), by a build's list of them. Developer tool code: std::format is fine here.
#pragma once

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "builds.hpp"
#include "cfg.hpp"
#include "decoder.hpp"
#include "dol.hpp"
#include "lift.hpp"
#include "module_loader.hpp"
#include "path.hpp"
#include "qilin/disc/disc.hpp"
#include "rel.hpp"
#include "sha256.hpp"

namespace qilin {

// What stops a command, for its message.
struct Failure {
    std::string message;
};

// The disc's ID and revision (its header), for --rel-disc; "" with no disc.
struct DiscId {
    std::string id;
    unsigned revision = 0;
};
inline DiscId disc_id_of(const std::string& path) {
    const auto disc = qilin::disc::Disc::open(native_path(path));
    if (!disc) throw Failure{disc.error()};
    return {disc->header().game_id, disc->header().revision};
}

inline std::vector<uint8_t> read_all(const qilin::disc::Disc& disc, const qilin::disc::Entry& entry) {
    std::vector<uint8_t> bytes(entry.size);
    if (const auto got = disc.read_file(entry, 0, bytes); !got) throw Failure{got.error()};
    return bytes;
}

// The REL a module's own loader makes of its file (RelModule::loader). It is kept in memory only.
inline std::vector<uint8_t> make(const qilin::disc::Disc& disc, const Dol& dol, const Build& build, const RelModule& m) {
    const RelModule* loader = nullptr;
    for (const RelModule& other : build.modules)
        if (other.path == m.loader) loader = &other;
    const auto* code = disc.find(m.loader);
    const auto* file = disc.find(m.path);
    if (!loader || !code || code->directory) throw Failure{std::format("the disc has no {}, which loads {}", m.loader, m.path)};
    if (!file || file->directory) throw Failure{std::format("the disc has no {}", m.path)};
    const auto rel = read_all(disc, *code);
    if (sha256_hex(rel) != loader->sha256) throw Failure{std::format("{}, which loads {}, differs from the build's module", m.loader, m.path)};
    static std::map<std::string, std::vector<uint8_t>> kept;  // (another region's is wanted more than once: region_disc.hpp)
    const std::string key = dol.sha256 + std::string(loader->sha256) + std::string(m.path);
    if (const auto it = kept.find(key); it != kept.end()) return it->second;
    auto made = run_module_loader(dol, build, rel, m.path, read_all(disc, *file));
    if (!made) throw Failure{made.error()};
    return kept[key] = std::move(*made);
}

// The build's relocatable modules (Build::modules), read from its disc, each at its placement and
// linked with the others there.
class Modules {
public:
    // Nothing without modules.
    Modules() = default;
    // `change`: for the tests, which make another region's of a file once it is known to be right.
    Modules(const Build& build, const Dol& dol, const std::string& path, const std::function<void(size_t, std::vector<uint8_t>&)>& change = {})
        : list_(build.modules), images_(build.modules.size()) {
        const auto disc = qilin::disc::Disc::open(native_path(path));
        if (!disc) throw Failure{disc.error()};
        const auto& header = disc->header();
        if (header.game_id != build.disc_id || header.revision != build.revision || header.disc_number != 0)
            throw Failure{std::format("the modules' disc: {} is {} revision {}, not {} revision {}", path, header.game_id, header.revision,
                                      build.disc_id, build.revision)};
        std::vector<std::vector<uint8_t>> files(list_.size());
        for (size_t n = 0; n < list_.size(); ++n) {
            const RelModule& m = list_[n];
            if (!m.lifted()) continue;
            files[n] = m.loader.empty() ? read(*disc, m) : make(*disc, dol, build, m);
            if (const std::string hash = sha256_hex(files[n]); hash != m.sha256)
                throw Failure{std::format("{} {}differs from the build's module (SHA-256 {})", m.path, m.loader.empty() ? "" : "gives a module that ", hash)};
            if (change) change(n, files[n]);
            auto placed = RelImage::place(files[n], m.address, m.bss);
            if (!placed) throw Failure{std::format("{}: {}", m.path, placed.error())};
            if (placed->id != m.id) throw Failure{std::format("{} is module {}, not {}", m.path, placed->id, m.id)};
            images_[n] = std::move(*placed);
        }
        check_apart();
        for (size_t n = 0; n < list_.size(); ++n) {
            const RelModule& m = list_[n];
            if (!m.lifted()) continue;
            auto linked = RelImage::link(files[n], m.address, m.bss, static_cast<unsigned>(n),
                                         [this](uint32_t id, unsigned section, uint32_t offset) { return target(id, section, offset); });
            if (!linked) throw Failure{std::format("{}: {}", m.path, linked.error())};
            slots_.insert(linked->ha_relocations.begin(), linked->ha_relocations.end());
            images_[n] = std::move(*linked);
        }
    }
    bool empty() const { return list_.empty(); }
    size_t size() const { return list_.size(); }
    const RelModule& operator[](size_t n) const { return list_[n]; }
    const std::vector<RelImage>& images() const { return images_; }  // by number; empty for one that isn't lifted
    std::vector<uint32_t> entries() const {
        std::vector<uint32_t> all;
        for (const RelImage& i : images_) all.insert(all.end(), i.entries.begin(), i.entries.end());
        return all;
    }
    // The number of the module an address is in (an unlifted one: a megabyte or more from its
    // placement), or -1: the main.dol's.
    int at(uint32_t address) const {
        for (size_t n = 0; n < list_.size(); ++n) {
            const RelModule& m = list_[n];
            if (!m.lifted() ? address - m.address < kUnliftedText : address - m.address < images_[n].end) return static_cast<int>(n);
        }
        return -1;
    }
    // Each module was linked against this main.dol: its calls there reach functions. A few entry
    // points only modules call lie inside one (the register save and restore, the maths library's);
    // when most do, the file belongs to another build, and lifting it would cut up the functions.
    void check_calls(const Cfg& dol) const {
        for (size_t n = 0; n < list_.size(); ++n) {
            size_t calls = 0, inside = 0;
            for (const DolSection& s : images_[n].sections) {
                if (!s.text) continue;
                for (uint32_t i = 0; i + 4 <= s.size; i += 4) {
                    const ppc::Insn in = ppc::decode(read_be32(images_[n].file.data() + s.offset + i));
                    const uint32_t to = in.op == ppc::Op::b && in.lk() ? in.branch_target(s.address + i) : 0;
                    if (!to || !dol.in_text(to)) continue;
                    ++calls;
                    const auto next = dol.functions().upper_bound(to);
                    if (next == dol.functions().begin()) continue;
                    const auto& [start, f] = *std::prev(next);
                    inside += to != start && to < f.end;
                }
            }
            if (inside > 16 && inside * 2 > calls)
                throw Failure{std::format("{}: {} of its {} calls into the main.dol land inside functions: it was linked against another build "
                                          "of it, and can't be lifted with this one", list_[n].path, inside, calls)};
        }
    }
    int slot(uint32_t pc) const {
        const auto it = slots_.find(pc);
        return it == slots_.end() ? -1 : int{it->second};
    }
    LiftInput::CrossModule cross(int from, uint32_t to) const {
        const int n = at(to);
        if (n < 0 || n == from) return {};
        return {n, list_[static_cast<size_t>(n)].lifted(), std::string(list_[static_cast<size_t>(n)].path)};
    }

private:
    static constexpr uint32_t kUnliftedText = 4u << 20;

    static std::vector<uint8_t> read(const qilin::disc::Disc& disc, const RelModule& m) {
        const auto* entry = disc.find(m.path);
        if (!entry || entry->directory) throw Failure{std::format("the disc has no {}", m.path)};
        if (entry->size != m.size) throw Failure{std::format("{} is {} bytes, not {}", m.path, entry->size, m.size)};
        return read_all(disc, *entry);
    }
    void check_apart() const {
        std::vector<std::pair<DolSection, size_t>> all;
        for (size_t n = 0; n < list_.size(); ++n)
            for (const DolSection& s : images_[n].sections)
                if (s.size) all.emplace_back(s, n);
        std::ranges::sort(all, {}, [](const auto& s) { return s.first.address; });
        for (size_t k = 1; k < all.size(); ++k)
            if (all[k].first.address < all[k - 1].first.end())
                throw Failure{std::format("{} and {} overlap at {:08X}: their placements are too close", list_[all[k - 1].second].path,
                                          list_[all[k].second].path, all[k].first.address)};
    }
    std::expected<std::optional<RelTarget>, std::string> target(uint32_t id, unsigned section, uint32_t offset) const {
        std::optional<size_t> found;
        for (size_t n = 0; n < list_.size(); ++n) {
            if (list_[n].id != id) continue;
            if (found) return std::unexpected(std::format("it imports module {}, and both {} and {} have that ID", id, list_[*found].path, list_[n].path));
            found = n;
        }
        if (!found) return std::unexpected(std::format("it imports module {}, which isn't in the build's list", id));
        const RelModule& m = list_[*found];
        const int slot = static_cast<int>(2 * *found);
        if (!m.lifted()) {
            if (section == 1 && offset >= kUnliftedText) return std::unexpected(std::format("it reaches 0x{:X} into module {}'s text", offset, id));
            return RelTarget{unlifted_section(m, section) + offset, slot};
        }
        const auto& sections = images_[*found].sections;
        if (section >= sections.size() || !sections[section].size || offset > sections[section].size)
            return std::unexpected(std::format("the target is outside {}'s section {}", m.path, section));
        return RelTarget{sections[section].address + offset, slot + (sections[section].offset ? 0 : 1)};
    }

    std::span<const RelModule> list_;
    std::vector<RelImage> images_;
    std::map<uint32_t, uint8_t> slots_;  // every module's ha_relocations
};

}  // namespace qilin
