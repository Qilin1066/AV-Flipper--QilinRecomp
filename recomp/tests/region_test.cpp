// Another region's or revision's build, described from a known one (region.hpp, region_match.hpp).
//
//   qilin_region_test                          without a disc: the rules on made-up functions, the text a program carries
//   qilin_region_test <data folder> <disc>...  with known discs: each of their descriptions made without its table,
//     from its own shapes and from the other games', and again after its main.dol was taken apart: functions put in
//     another order, some with other constants, new ones between, the data elsewhere (a made-up "other region").
//     Right, missing and wrong places are counted. One wrong is a failure.
//
// Nothing here shows that a real disc of another region works: the project has had none.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "builds.hpp"
#include "command_line.hpp"
#include "modules.hpp"
#include "region.hpp"
#include "region_disc.hpp"
#include "region_match.hpp"
#include "region_needs.hpp"

using namespace qilin;

namespace {

int g_failed = 0;
void check(bool ok, const std::string& what) {
    if (ok) return;
    std::printf("FAILED: %s\n", what.c_str());
    ++g_failed;
}

// ---- without a disc ----

void rules() {
    using region::Shape;
    // Six functions: two alike getters (B, C) told apart by who calls them; D twice alike with nothing to tell; F unlike.
    constexpr uint32_t A = 0x80004000, B = 0x80004100, C = 0x80004200, D = 0x80004300, E = 0x80004400, F = 0x80004500;
    const std::vector<uint32_t> addresses{B, C, 0x80100000, 0x80100010};
    const std::vector<Shape> shapes{
        {A, 40, 1, 1, 0, 1, 1, true, 0, 2, 0, 0},  {B, 2, 2, 2, 1, 2, 2, true, 0, 0, 2, 1}, {C, 2, 2, 2, 2, 2, 2, true, 0, 0, 3, 1},
        {D, 6, 4, 4, 10, 2, 2, false, 0, 0, 0, 0}, {E, 6, 4, 4, 20, 2, 2, false, 0, 0, 0, 0}, {F, 50, 6, 6, 30, 1, 1, true, 0, 0, 0, 0}};
    const region::Shapes known{"", shapes, addresses, {}, {}};
    region::Program p;
    p.functions = {{0x80005000, 6, 4, 4, {}, {}},           {0x80005100, 2, 2, 2, {}, {0x80200010}}, {0x80005200, 2, 2, 2, {}, {0x80200000}},
                   {0x80005300, 40, 1, 1, {0x80005200, 0x80005100}, {}}, {0x80005400, 6, 4, 4, {}, {}}, {0x80005500, 50, 7, 7, {}, {}}};
    const region::Match m = region::match(known, p);
    check(m.function(known, p, A) == 0x80005300, "found by its hash alone");
    check(m.function(known, p, B) == 0x80005200 && m.function(known, p, C) == 0x80005100, "two alike, told apart by the calls to them");
    check(!m.function(known, p, D) && !m.function(known, p, E), "two alike with nothing to tell them apart: neither");
    check(!m.function(known, p, F), "changed code isn't matched");
    check(m.data.at(0x80100000) == 0x80200000 && m.data.at(0x80100010) == 0x80200010, "the data they refer to");
}

// Data by one witness, and beside what a witness forms: `was` and `now` are what the same function refers to.
void data_rules() {
    using region::Shape;
    const auto find = [](std::vector<uint32_t> was, std::vector<uint32_t> now, int32_t delta) {
        const uint32_t n = static_cast<uint32_t>(was.size());
        const std::vector<Shape> shapes{{0x80004000, 40, 1, 1, 0, 1, 1, true, 0, 0, 0, n}};
        const std::vector<region::Recipe> recipes{{"Datum", 0x80004000, 0, delta}};
        const region::Shapes known{"", shapes, was, recipes, {}};
        region::Program p;
        p.functions = {{0x80005000, 40, 1, 1, {}, std::move(now)}};
        return region::datum(known, p, region::match(known, p), "Datum");
    };
    check(find({0x80100000, 0x80100004}, {0x80200000, 0x80200004}, 0) == 0x80200000, "a datum by its one witness");
    check(find({0x80100000, 0x80100004}, {0x80200004, 0x80200000}, 0) == 0, "a witness that loads two things in another order gives neither");
    check(find({0x80100100, 0x80100040}, {0x80200100, 0x80200040}, -0x80) == 0x80200080, "beside what its witness forms, with all around moved alike");
    check(find({0x80100100, 0x80100040}, {0x80200110, 0x80200040}, -0x80) == 0, "the same in a structure that grew");
}

void module_names() {
    check(region::kin("fze.movie.rel") == region::kin("fz.movie.rel") && region::kin("test/mkbe.option.rel") == region::kin("test/mkbp.option.rel") &&
              region::kin("fze.movie.rel") != region::kin("fze.movie_module.rel") && region::kin("enemy_line/line__.bin") == "line__.bin",
          "a module's file, whatever the region calls it");
}

void description() {
    check(known_like("GMBP8P", 0) && known_like("GMBP8P", 0)->disc_id == "GMBE8P" && known_like("GM2J8P", 1)->disc_id == "GM2E8P" &&
              known_like("GFZP01", 0)->disc_id == "GFZE01" && known_like("GFZE01", 1)->disc_id == "GFZE01" && known_like("GFZE8P", 0)->disc_id == "GFZJ8P",
          "each region's known build");
    check(!known_like("GMBE8P", 0, true) && !known_like("GFZE01", 0, true) && known_like("GFZJ8P", 0, true) && !known_like("GFZJ8P", 0) && !known_like("GALE01", 0),
          "the known discs, and other games");
    FoundRegion made;
    const Build& known = *region_for("GFZE01", 0);
    describe_header(made, known, "GFZP01", 0, std::string(64, 'a'));
    made.places = {{"OSInit", 0x80001234u, true}, {"BootInfo", 0x80005678u, false, "OSInit"}};
    made.modules = {{"a.rel", 3, known.sha256, 77, 0x81900000u, 0x82800000u}, {"b.bin", 1, known.sha256, 78, 0x81901000u, 0x82800100u, "a.rel"}};
    made.not_linked = {"", "VIInit"};
    made.unfound = {{"LCDisable", Unfound::Then::stops}, {"CARDRename", Unfound::Then::before_save}, {"memcpy", Unfound::Then::lifted}};
    made.sites = {{0x80000001u, 0x80000002u}};
    made.finish();
    const std::string text = write_region(made, "a report");
    FoundRegion read;
    std::string report;
    check(read_region(text, read, report).empty() && report == "a report" && write_region(read, report) == text, "a description is read back as it was written");
    const Build& b = read.build;
    check(b.disc_id == "GFZP01" && b.video == Video::Pal && !b.checked() && b.known_id() == "GFZE01" && b.address("OSInit") == 0x80001234u && b.lacks("VIInit") &&
              b.modules[1].loader == "a.rel" && b.title == "F-Zero GX (Europe)",
          "what it says");
    check(b.unfound.size() == 3 && b.not_found("CARDRename") && !b.lacks("CARDRename") && b.unfound[1].then == Unfound::Then::before_save && unfound_lines(b).size() == 3,
          "what it does without");
    const auto file = [](const char* id) { return reinterpret_cast<const uint8_t*>(id); };
    check(b.shares_card_file(file("GFZP01"), "01") && !b.shares_card_file(file("GFZE01"), "01") && !known.shares_card_file(file("GFZP01"), "01"),
          "each region's saves are its own");
    std::string none, problem;
    check(!added_region(none, problem) && problem.empty(), "a known build's program carries none");
    for (const size_t cut : {size_t{0}, size_t{30}, text.size() / 2, text.size() - 3}) {
        FoundRegion part;
        check(!read_region(std::string_view(text).substr(0, cut), part, report).empty(), "a cut one is refused");
    }
}

// ---- with discs ----

std::vector<region::PlanRow> plan_of(const std::string& folder, const Build& b) {
    std::ifstream f(native_path(folder + "/" + std::string(b.disc_id) + "/plan.tsv"));
    std::vector<region::PlanRow> rows;
    for (std::string line; std::getline(f, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream in(line);
        std::string start, end, plan;
        in >> start >> end >> plan;
        rows.push_back({static_cast<uint32_t>(std::stoul(start, nullptr, 16)), static_cast<uint32_t>(std::stoul(end, nullptr, 16)), plan, "a library"});
    }
    return rows;
}

struct Counts {
    unsigned right = 0, missing = 0, wrong = 0;
};
// Every place of `like`'s table (that `there` gives an address for) against what is found.
template <class There>
Counts compare(const Build& like, const std::string& data, const Dol& dol, const region::Program& program, const region::SameModule& same, std::string_view hidden,
               const There& there, const char* what) {
    const region::Shapes& shapes = *region::shapes_of(like.disc_id);
    const region::Match m = region::match(shapes, program, same, hidden);
    const auto found = region::find_places(shapes, plan_of(data, like), dol, program, m, hidden);
    Counts c;
    std::string missing;
    unsigned by[6] = {};
    for (const Place& p : like.places) {
        const std::optional<uint32_t> want = there(p);
        if (!want) continue;
        const uint32_t got = found.at(p.name).address;
        ++by[static_cast<size_t>(found.at(p.name).how)];
        if (!got) ++c.missing, missing += " " + std::string(p.name);
        else if (got == *want) ++c.right;
        else ++c.wrong, std::printf("  WRONG %s: %08X, it is at %08X\n", std::string(p.name).c_str(), got, *want);
    }
    std::printf("%s: %u right (%u by another game, %u by the start, %u by calls), %u missing, %u wrong%s%s\n", what, c.right, by[3], by[4], by[5], c.missing, c.wrong, missing.empty() ? "" : "; missing:", missing.substr(0, 1500).c_str());
    check(c.wrong == 0, std::string(what) + ": a wrong place");
    return c;
}

// main.dol made another region's: see the top. `moved`: where each of its addresses is now.
struct Changed {
    std::vector<uint8_t> file;
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> code;  // by its old start: end, and where it is now
    std::set<uint32_t> altered;                              // functions whose own instructions changed
    uint32_t data_from = 0, data_to = 0, data_shift = 0;
    uint32_t moved(uint32_t a) const {
        if (const auto it = code.upper_bound(a); it != code.begin())
            if (const auto& [start, to] = *std::prev(it); a < to.first) return to.second + (a - start);
        return a >= data_from && a < data_to ? a + data_shift : a;
    }
};
void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (size_t i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
}

// `constants`: whether some functions get others.
Changed change(const Dol& dol, uint32_t seed, bool constants) {
    std::mt19937 random(seed);
    Changed out;
    Cfg cfg(dol);
    cfg.run();
    // The largest text section is taken apart, at function starts nothing but a call crosses.
    const DolSection* text = nullptr;
    for (const DolSection& s : dol.sections)
        if (s.text && (!text || s.size > text->size)) text = &s;
    std::set<uint32_t> cuts;
    for (const auto& [start, f] : cfg.functions())
        if (text->contains(start)) cuts.insert(start);
    cuts.insert(text->address), cuts.insert(text->end());
    const auto keep_together = [&](uint32_t a, uint32_t b) {
        if (a > b) std::swap(a, b);
        cuts.erase(cuts.upper_bound(a), cuts.upper_bound(b));
        cuts.insert(text->address), cuts.insert(text->end());
    };
    for (uint32_t a = text->address; a < text->end(); a += 4) {
        const ppc::Insn in = ppc::decode(dol.u32(a));
        if (in.op != ppc::Op::b && in.op != ppc::Op::bc) continue;
        const uint32_t to = in.branch_target(a);
        const bool call = in.op == ppc::Op::b && cfg.functions().contains(to);
        if (!call && text->contains(to)) keep_together(a, to);
    }
    for (const auto& [start, f] : cfg.functions())
        if (f.falls_into && text->contains(start)) keep_together(start, f.falls_into);
    std::vector<std::vector<std::pair<uint32_t, uint32_t>>> files(1);  // runs of pieces, as a linker's object files
    for (auto it = cuts.begin(); std::next(it) != cuts.end(); ++it) {
        files.back().emplace_back(*it, *std::next(it));
        if (random() % 24 == 0) files.emplace_back();
    }
    for (size_t k = 1; k + 1 < files.size(); ++k)  // some files change places
        if (random() % 3 == 0) std::swap(files[k], files[1 + random() % (files.size() - 2)]);

    // Everything after the text moves by a whole number of 64 KB.
    uint32_t lowest = 0xFFFFFFFFu;
    for (const DolSection& s : dol.sections)
        if (s.address >= text->end()) lowest = std::min(lowest, s.address);
    out.data_from = lowest, out.data_to = dol.image_end() + 0x20000, out.data_shift = 0x30000;
    std::vector<std::pair<uint32_t, std::pair<uint32_t, uint32_t>>> added;  // new functions: where, and what they copy
    uint32_t at = text->address;
    std::vector<uint8_t> code;
    const auto copy = [&](uint32_t from, uint32_t to) {
        const auto bytes = dol.image().subspan(from - dol.base(), to - from);
        code.insert(code.end(), bytes.begin(), bytes.end());
        at += to - from;
    };
    for (auto& pieces : files)
        for (const auto& [from, to] : pieces) {
            out.code[from] = {to, at};
            copy(from, to);
            // New functions: another's code with a constant of its own, called by nobody.
            if (random() % 150 == 0 && to - from >= 32 && at + (to - from) < text->end() + 0x28000) {
                const size_t mark = code.size();
                added.push_back({at, {from, to}});
                copy(from, to);
                put32(code, mark + 8, 0x38600000u | (random() & 0x7FFFu));
            }
        }
    // The links: branches, addresses in two halves, pointers in the data.
    const auto word_at = [&](uint32_t old) { return static_cast<size_t>(out.moved(old) - text->address); };
    for (uint32_t a = text->address; a < text->end(); a += 4) {
        const uint32_t w = dol.u32(a), now = out.moved(a);
        const ppc::Insn in = ppc::decode(w);
        if (in.op == ppc::Op::b) put32(code, now - text->address, (w & 0xFC000003u) | ((out.moved(in.branch_target(a)) - now) & 0x03FFFFFCu));
    }
    for (const auto& [start, of] : added)
        for (uint32_t a = of.first; a < of.second; a += 4) {
            const ppc::Insn in = ppc::decode(dol.u32(a));
            const uint32_t to = in.op == ppc::Op::b ? in.branch_target(a) : 0, now = start + (a - of.first);
            if (to && (to < of.first || to >= of.second) && a != of.first + 8)
                put32(code, now - text->address, (dol.u32(a) & 0xFC000003u) | ((out.moved(to) - now) & 0x03FFFFFCu));
        }
    std::vector<uint8_t> image(dol.image().begin(), dol.image().end());
    const auto refs_of = [&](uint32_t start, uint32_t end, const auto& set) {
        std::map<uint32_t, uint32_t> high;  // a register: its lis
        for (uint32_t a = start; a < end; a += 4) {
            const uint32_t w = dol.u32(a), op = w >> 26, d = w >> 21 & 31, ra = w >> 16 & 31;
            if (op == 15 && ra == 0) {
                high[d] = a;
                continue;
            }
            const bool ori = op == 24;
            const uint32_t base = ori ? d : ra;
            if ((op == 14 || ori || (op >= 32 && op <= 55)) && high.contains(base)) {
                const uint32_t hi = dol.u32(high[base]) << 16, low = w & 0xFFFFu;
                const uint32_t v = ori ? hi | low : hi + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(low)));
                if (const uint32_t to = out.moved(v); to != v) {
                    set(high[base], (dol.u32(high[base]) & 0xFFFF0000u) | ((ori ? to : to + 0x8000u) >> 16));
                    set(a, (w & 0xFFFF0000u) | (to & 0xFFFFu));
                }
            }
            if (op == 14 || (op >= 32 && op < 48)) high.erase(d);
            else if (op == 31 || op == 21) high.erase(d), high.erase(ra);
            else if (ori && ra != d) high.erase(ra);
            else if (op == 18 && (w & 1u))
                for (uint32_t r = 0; r <= 12; ++r) high.erase(r);
        }
    };
    for (const auto& [start, f] : cfg.functions()) {
        if (text->contains(start)) refs_of(start, f.end, [&](uint32_t a, uint32_t w) { put32(code, word_at(a), w); });
        else refs_of(start, f.end, [&](uint32_t a, uint32_t w) { put32(image, a - dol.base(), w); });
    }
    for (const DolSection& s : dol.sections) {
        for (uint32_t a = s.address; a + 4 <= s.end(); a += 4) {
            const uint32_t w = dol.u32(a);
            if (!s.text) {
                if (const uint32_t to = out.moved(w); w % 4 == 0 && to != w) put32(image, a - dol.base(), to);
            } else if (&s != text) {  // (.init's calls into the rest)
                const ppc::Insn in = ppc::decode(w);
                if (in.op == ppc::Op::b) put32(image, a - dol.base(), (w & 0xFC000003u) | ((out.moved(in.branch_target(a)) - a) & 0x03FFFFFCu));
            }
        }
    }
    // Other constants, in one function of thirty.
    for (const auto& [start, f] : cfg.functions()) {
        if (!constants || !text->contains(start) || random() % 30) continue;
        for (uint32_t a = start; a < f.end; a += 4)
            if (const uint32_t w = dol.u32(a); (w & 0xFC1F0000u) == 0x38000000u) {  // li
                put32(code, word_at(a), w ^ (1u + (random() & 0xFFu)));
                out.altered.insert(start);
                break;
            }
    }
    // The file again.
    out.file.assign(0x100, 0);
    unsigned texts = 0, datas = 0;
    for (const DolSection& s : dol.sections) {
        const size_t slot = s.text ? texts++ : 7 + datas++;
        const std::vector<uint8_t> own(image.begin() + (s.address - dol.base()), image.begin() + (s.end() - dol.base()));
        const std::vector<uint8_t>& bytes = &s == text ? code : own;
        put32(out.file, 4 * slot, static_cast<uint32_t>(out.file.size()));
        put32(out.file, 0x48 + 4 * slot, s.address >= lowest ? s.address + out.data_shift : s.address);
        put32(out.file, 0x90 + 4 * slot, static_cast<uint32_t>((bytes.size() + 31) & ~size_t{31}));
        out.file.insert(out.file.end(), bytes.begin(), bytes.end());
        out.file.resize((out.file.size() + 31) & ~size_t{31});
    }
    put32(out.file, 0xD8, dol.bss_address + out.data_shift), put32(out.file, 0xDC, dol.bss_size), put32(out.file, 0xE0, dol.entry);
    return out;
}

// A module's file for the changed main.dol: its links to it, and a constant here and there.
void change_module(std::vector<uint8_t>& rel, const Changed& to, std::mt19937& random) {
    const auto u32 = [&](size_t at) { return read_be32(rel.data() + at); };
    const uint32_t imports = u32(0x28), size = u32(0x2C);
    for (uint32_t i = imports; i < imports + size; i += 8) {
        if (u32(i) != 0) continue;
        for (size_t at = u32(i + 4); rel[at + 2] != 203; at += 8)  // R_DOLPHIN_END
            if (rel[at + 2] < 201) put32(rel, at + 4, to.moved(u32(at + 4)));
    }
    const uint32_t sections = u32(0x10);
    for (uint32_t n = 0; n < u32(0x0C); ++n) {
        const uint32_t from = u32(sections + 8 * n), bytes = u32(sections + 8 * n + 4);
        if (!(from & 1u)) continue;
        for (uint32_t a = from & ~3u; a < (from & ~3u) + bytes; a += 4)
            if (const uint32_t w = u32(a); (w & 0xFFE08000u) == 0x38600000u && random() % 400 == 0) put32(rel, a, w ^ 1u);  // li r3, n
    }
}

// Each library place not found in turn: the build goes on without those of region_needs.hpp, its functions made to
// stop the program by their name (or lifted), and refuses without any other. And what that list says nobody calls.
void without_each(const Build& own, const region::Shapes& shapes, const std::vector<region::PlanRow>& plan, const Dol& dol, const region::Program& program,
                  const region::Match& match, const std::vector<RelModule>& modules) {
    const std::string game(own.disc_id);
    const auto row = [](const std::vector<region::PlanRow>& rows, uint32_t a) {
        const region::PlanRow* best = nullptr;
        for (const auto& r : rows)
            if (a >= r.start && a < r.end && (!best || r.end - r.start < best->end - best->start)) best = &r;
        return best;
    };
    const auto places = region::find_places(shapes, plan, dol, program, match);
    unsigned stops = 0, before_save = 0, lifted = 0, needed = 0;
    for (const Place& p : own.places) {
        if (p.name.starts_with("game_") || p.name == "GXLoadPosMtxImm" || p.name == "C_MTXLightPerspective") continue;  // (enhancements')
        region::Match m = match;
        auto found = places;
        found[p.name] = {};
        const int n = p.code ? program.at(p.address) : -1;
        if (n >= 0 && m.from[size_t(n)] >= 0) {
            const auto f = size_t(m.from[size_t(n)]);
            m.to[f] = -1, m.strict[f] = false, m.from[size_t(n)] = -1;
        }
        const region::Found f = region::describe(own, shapes, plan, dol, program, m, found, own.disc_id, own.revision, modules);
        const region::MayMiss* may = region::may_miss(p.name, own.disc_id);
        const std::string what = game + " without " + std::string(p.name);
        if (!may) {
            ++needed;
            // (A few of F-Zero AX's are also among the addresses the runtime names itself.)
            check(std::ranges::count(f.needed, p.name) == 1 && std::ranges::all_of(f.needed, [&](const std::string& s) { return s == p.name || s.starts_with("the known build's"); }),
                  what + ": it should refuse, for that alone");
            continue;
        }
        check(f.needed.empty() && f.region.unfound.size() == 1 && f.region.build.not_found(p.name) && !f.region.build.address(p.name), what + ": it should go on, naming it");
        const region::PlanRow* now = p.code ? row(f.plan, p.address) : nullptr;
        if (may->then == Unfound::Then::lifted) {
            ++lifted;
            check(!now || now->plan == "lift", what + ": it should be lifted");
        } else {
            ++(may->then == Unfound::Then::stops ? stops : before_save);
            check(now && now->plan == "replace" && now->library.find(p.name) != std::string::npos, what + ": a call of it should stop the program by its name");
        }
    }
    std::printf("%s without each library place in turn: %u stop, %u before a save, %u lifted, %u refuse\n", game.c_str(), stops, before_save, lifted, needed);
    // What runs lifted: from what is called by nothing known (threads, tables of pointers) and what those call. A
    // function no other calls or forms the address of, and no data points to, is dead code.
    std::set<uint32_t> held;
    for (const DolSection& s : dol.sections)
        for (uint32_t a = s.address; !s.text && a + 4 <= s.end(); a += 4) held.insert(dol.u32(a));
    std::set<uint32_t> live, called;
    for (const auto& f : program.functions) {
        if (f.address >= kModuleBase || held.contains(f.address)) live.insert(f.address);
        for (const uint32_t a : f.refs) live.insert(a);
        for (const uint32_t a : f.calls)
            if (a != f.address) live.insert(a);
    }
    for (const auto& f : program.functions) {
        const region::PlanRow* r = row(plan, f.address);
        if (!live.contains(f.address) || (r && (r->plan == "replace" || r->plan == "drop"))) continue;
        called.insert(f.calls.begin(), f.calls.end()), called.insert(f.refs.begin(), f.refs.end());
    }
    for (const Place& p : own.places)
        if (const region::MayMiss* may = region::may_miss(p.name, own.disc_id); may && may->uncalled)
            check(!called.contains(p.address), game + ": the game's own code calls " + std::string(p.name));
}

// A routine whose own code changed, found by the order its library is linked in: on a program made of a known build's
// shapes, each function as long as there and in its order, all of it 0x10000 on.
void link_order() {
    constexpr uint32_t kOn = 0x10000u, kText = 0x80003100u, kTextSize = 0x140000u;
    std::vector<uint8_t> file(0x100 + kTextSize);
    put32(file, 0x00, 0x100), put32(file, 0x48, kText), put32(file, 0x90, kTextSize), put32(file, 0xE0, kText);
    const auto dol = Dol::parse(file);
    if (!dol) return check(false, "a made-up main.dol: " + dol.error());
    const Build& own = *std::ranges::find(builds(), std::string_view("GMBE8P"), &Build::disc_id);
    const region::Shapes& shapes = *region::shapes_of("GMBE8P");
    const std::vector<region::PlanRow> plan{{0x80003100u, 0x80200000u, "replace", "all"}};
    region::Program same;
    for (const region::Shape& f : shapes.functions) {
        if (f.address >= 0x80200000u) continue;
        region::Function& to = same.functions.emplace_back(region::Function{f.address + kOn, f.words, f.strict, f.loose, {}, {}});
        for (const uint32_t a : shapes.addresses.subspan(f.calls, f.call_count)) to.calls.push_back(a + kOn);
        for (const uint32_t a : shapes.addresses.subspan(f.refs, f.ref_count)) to.refs.push_back(a + kOn);
    }
    same.entry = own.address("__start") + kOn;
    const auto places = [&](const region::Program& p) { return region::find_places(shapes, plan, *dol, p, region::match(shapes, p)); };
    for (const std::string_view name : {"OSInit", "OSResetSystem", "CARDProbeEx", "CARDCancel", "CARDFastOpen"}) {
        const uint32_t right = own.address(name) + kOn;
        check(places(same).at(name).address == right, std::string(name) + ": by its own shape");
        region::Program p = same;
        const size_t n = size_t(p.at(right));
        p.functions[n].strict ^= 0x5555u, p.functions[n].loose ^= 0x5555u;
        check(places(p).at(name).address == right, std::string(name) + ": its code changed, found by what is around it");
    }
    // Left out by the linker, its neighbours side by side; not taken to be while a function still calls it.
    const uint32_t gone = own.address("CARDCancel") + kOn;
    region::Program without = same;
    std::erase_if(without.functions, [&](const region::Function& f) { return f.address == gone; });
    check(places(without).at("CARDCancel").how != region::How::left_out, "a routine that is still called isn't left out");
    for (region::Function& f : without.functions)
        if (std::ranges::find(f.calls, gone) != f.calls.end()) f.strict ^= 0x33u, f.loose ^= 0x33u, f.calls.clear();
    const auto where = places(without).at("CARDCancel");
    check(!where.address && where.how == region::How::left_out, "a routine the linker left out");
}

void with_discs(const std::string& data, const std::vector<std::string>& discs) {
    for (const std::string& path : discs) {
        const auto disc = disc::Disc::open(native_path(path));
        if (!disc) throw Failure{disc.error()};
        const auto file = disc->dol();
        if (!file) throw Failure{file.error()};
        const auto dol = Dol::parse(*file);
        if (!dol) throw Failure{dol.error()};
        const Build* own = build_for(*dol);
        if (!own) throw Failure{path + " isn't a known disc"};
        const std::string name(own->disc_id);
        const region::Linked linked = region::link(*dol, Modules(*own, *dol, path));
        const std::vector<RelModule> list(own->modules.begin(), own->modules.end());
        const auto plan = plan_of(data, *own);

        // Its own table hidden: from its own shapes, and from the others'.
        for (const Build& like : builds()) {
            const auto there = [&](const Place& p) -> std::optional<uint32_t> {
                const Place* q = own->place(p.name);
                return q ? std::optional(q->address) : std::nullopt;
            };
            const std::string_view hidden = &like == own ? std::string_view{} : own->disc_id;
            compare(like, data, *dol, linked.program, region::by_file(like, list), hidden, there, (name + ", its table hidden, from " + std::string(like.disc_id)).c_str());
        }
        {  // Each library place's own code changed in turn, a tenth of them at a time: found otherwise, or not, but never elsewhere.
            const region::Shapes& shapes = *region::shapes_of(own->disc_id);
            unsigned right = 0, wrong = 0;
            std::string missing;
            for (size_t turn = 0; turn < 10; ++turn) {
                region::Program changed = linked.program;
                std::vector<const Place*> which;
                for (size_t k = turn; k < own->places.size(); k += 10)
                    if (const Place& p = own->places[k]; p.code && !p.name.starts_with("game_"))
                        if (const int n = changed.at(p.address); n >= 0) {
                            which.push_back(&p);
                            auto& f = changed.functions[static_cast<size_t>(n)];
                            f.strict ^= 0x5555u, f.loose ^= 0x5555u;
                        }
                const auto found = region::find_places(shapes, plan, *dol, changed, region::match(shapes, changed, region::by_file(*own, list)));
                for (const Place* p : which) {
                    const uint32_t got = found.at(p->name).address;
                    right += got == p->address, wrong += got && got != p->address;
                    if (!got) missing += " " + std::string(p->name);
                }
                for (const Place& p : own->places)
                    if (const uint32_t got = found.at(p.name).address; got && got != p.address) std::printf("  WRONG %s: %08X\n", std::string(p.name).c_str(), got), ++wrong;
            }
            std::printf("%s, each library routine's code changed: %u found by what is around it, %u wrong; not found:%s\n", name.c_str(), right, wrong, missing.c_str());
            check(!wrong, name + ": a routine whose code changed, found where it isn't");
        }
        {  // And the whole description, as for a disc nobody knows: the same places and nothing added.
            const region::Shapes& shapes = *region::shapes_of(own->disc_id);
            const region::Match m = region::match(shapes, linked.program, region::by_file(*own, list));
            const region::Found f = region::describe(*own, shapes, plan, *dol, linked.program, m, region::find_places(shapes, plan, *dol, linked.program, m), own->disc_id, own->revision, list);
            unsigned differ = 0;
            for (const Place& p : f.region.places) differ += own->address(p.name) != p.address;
            check(!differ && f.region.places.size() <= own->places.size(), name + ": described from its own shapes, with another place or one too many");
            // Its plan, function by function, is the known one.
            unsigned otherwise = 0;
            for (const auto& fn : linked.program.functions) {
                const auto kind = [&](const std::vector<region::PlanRow>& rows) {
                    const region::PlanRow* best = nullptr;
                    for (const auto& r : rows)
                        if (fn.address >= r.start && fn.address < r.end && (!best || r.end - r.start < best->end - best->start)) best = &r;
                    return best ? best->plan : std::string("lift");
                };
                if (kind(plan) != kind(f.plan) && !(kind(plan) == "drop" && kind(f.plan) == "lift") && ++otherwise <= 5)
                    std::printf("  plan: %08X is %s, not %s\n", fn.address, kind(f.plan).c_str(), kind(plan).c_str());
            }
            std::printf("%s described from its own shapes: %u functions planned otherwise. %s\n", name.c_str(), otherwise, f.report.c_str());
            check(!otherwise && f.region.unfound.empty(), name + ": its plan");
            without_each(*own, shapes, plan, *dol, linked.program, m, list);
        }
        // A made-up other region: the same code elsewhere, then with other constants in some functions too.
        for (const bool constants : {false, true}) {
            std::mt19937 random(7);
            const Changed other = change(*dol, 20260, constants);
            const auto made = Dol::parse(other.file);
            if (!made) throw Failure{"the changed main.dol: " + made.error()};
            const region::Linked there = region::link(*made, Modules(*own, *dol, path, [&](size_t, std::vector<uint8_t>& rel) { change_module(rel, other, random); }));
            const region::SameModule same = region::by_file(*own, list);
            compare(*own, data, *made, there.program, same, {}, [&](const Place& p) { return std::optional(p.address >= kModuleBase ? p.address : other.moved(p.address)); },
                    (name + (constants ? " taken apart, with other constants" : " taken apart") + " (a made-up other region)").c_str());
            const region::Shapes& shapes = *region::shapes_of(own->disc_id);
            const region::Match m = region::match(shapes, there.program, same);
            const region::Found f = region::describe(*own, shapes, plan, *made, there.program, m, region::find_places(shapes, plan, *made, there.program, m), own->disc_id,
                                                     own->revision, list);
            const std::string problems = verify_build(f.region.build, *there.dol, [&](uint32_t a) { return there.cfg->functions().contains(a); });
            std::printf("  %u of its functions had other constants. %s\n", static_cast<unsigned>(other.altered.size()), f.report.c_str());
            if (f.needed.empty()) std::printf("%s", problems.c_str());
            check(!f.needed.empty() || problems.empty(), name + ": the found places and the changed code");
            check(constants || f.needed.empty(), name + ": all it needs is found where only the places changed");
            // The functions the plan replaces, wraps or drops there are those it does here.
            unsigned wrong = 0;
            for (const auto& [start, to] : other.code) {
                (void)to;
                const int n = there.program.at(other.moved(start));
                if (n < 0) continue;
                const auto kind = [](const std::vector<region::PlanRow>& rows, uint32_t a) {
                    const region::PlanRow* best = nullptr;
                    for (const auto& r : rows)
                        if (a >= r.start && a < r.end && (!best || r.end - r.start < best->end - best->start)) best = &r;
                    return best ? best->plan : std::string("lift");
                };
                const std::string was = kind(plan, start), now = kind(f.plan, other.moved(start));
                if (was != now && now != "lift" && ++wrong <= 5) std::printf("  plan: %08X (was %08X) is %s, not %s\n", other.moved(start), start, now.c_str(), was.c_str());
            }
            check(!wrong, name + ": a function of the changed main.dol is replaced that shouldn't be");
        }
    }
}

}  // namespace

int main(int raw_argc, char** raw_argv) {
    const qilin::CommandLine line(raw_argc, raw_argv);
    try {
        if (line.count() < 3) rules(), data_rules(), module_names(), description(), link_order();
        else with_discs(line.values()[1], {line.values() + 2, line.values() + line.count()});
    } catch (const Failure& f) {
        check(false, f.message);
    } catch (const std::exception& e) {
        check(false, e.what());
    }
    if (g_failed) std::printf("%d failed\n", g_failed);
    else std::printf("region: all checks passed\n");
    return g_failed ? 1 : 0;
}
