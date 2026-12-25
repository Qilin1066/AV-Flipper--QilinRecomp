#include "region.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <iterator>
#include <system_error>

namespace qilin {

namespace {

constexpr std::string_view kFirstLine = "avflipper region 1";

std::string hex8(uint32_t v) {
    char s[16];
    std::snprintf(s, sizeof s, "%08X", static_cast<unsigned>(v));
    return s;
}

// The words between tabs.
std::vector<std::string_view> cells(std::string_view line) {
    std::vector<std::string_view> out;
    for (;;) {
        const size_t tab = line.find('\t');
        out.push_back(line.substr(0, tab));
        if (tab == std::string_view::npos) return out;
        line.remove_prefix(tab + 1);
    }
}

bool number(std::string_view text, int base, uint32_t& out) {
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out, base);
    return ec == std::errc{} && end == text.data() + text.size() && !text.empty();
}

std::string_view region_word(char letter) {
    switch (letter) {
    case 'E': return "USA";
    case 'J': return "Japan";
    case 'K': return "Korea";
    default: return "Europe";
    }
}

constexpr std::string_view kThen[] = {"stops", "before_save", "lifted"};  // (Unfound::Then's)

std::string& added_text() {
    static std::string text;  // (made at the first call: before main)
    return text;
}

}  // namespace

void FoundRegion::finish() {
    build.places = places;
    build.not_linked = not_linked;
    build.unfound = unfound;
    build.modules = modules;
    build.sites = sites;
}

const Build* known_like(std::string_view disc_id, unsigned revision, bool same_header) {
    if (disc_id.size() != 6) return nullptr;
    const Build* like = nullptr;
    for (const Build& b : builds()) {
        if (b.disc_id == disc_id && b.revision == revision && !(same_header && b.triforce())) return nullptr;
        if (b.disc_id.substr(0, 3) == disc_id.substr(0, 3) && b.disc_id.substr(4) == disc_id.substr(4)) like = &b;
    }
    return like;
}

void describe_header(FoundRegion& found, const Build& known, std::string_view disc_id, unsigned revision, std::string_view sha256) {
    Build& b = found.build;
    b = known;  // (the console, its memory, the EABI routines: each is checked by its bytes as it is lifted)
    b.like = known.disc_id;
    b.disc_id = found.keep(disc_id);
    b.revision = revision;
    b.sha256 = found.keep(sha256);
    b.source = "found by its code's likeness to the known build's; not officially supported";
    const char letter = disc_id[3];
    std::string title(known.title.substr(0, known.title.find(" (")));
    title += " (" + std::string(region_word(letter));
    if (revision) title += ", revision " + std::to_string(revision);
    else if (disc_id == known.disc_id) title += ", another revision";
    b.title = found.keep(title + ")");
    const bool ntsc = letter == 'E' || letter == 'J' || letter == 'K';
    b.video = ntsc ? Video::Ntsc : Video::Pal;
    b.japanese = letter == 'J';
    // A European console says any of the OS's languages, and the game takes those it has.
    b.languages = b.video == Video::Pal ? uint8_t{(1u << kLanguageCount) - 1} : uint8_t{1};
    b.default_language = 0;
    // The saves are the disc's own region's alone, as on a console's card. (F-Zero AX also looks for F-Zero GX's.)
    std::string codes(disc_id.substr(0, 4));
    if (known.triforce())
        for (size_t at = 0; at + 4 <= known.card_game_codes.size(); at += 5)
            if (const auto code = known.card_game_codes.substr(at, 4); code != codes) codes += " " + std::string(code);
    b.card_game_codes = found.keep(codes);
}

std::vector<std::string> unfound_lines(const Build& build) {
    std::string by[std::size(kThen)];
    for (const Unfound& u : build.unfound) by[static_cast<size_t>(u.then)] += " " + std::string(u.name);
    std::vector<std::string> out;
    if (!by[0].empty()) out.push_back("not found in this release; the program stops, by name, if the game calls one of them:" + by[0]);
    if (!by[1].empty())
        out.push_back("not found in this release, of the memory card's; the program stops before the game changes a card, so NOTHING CAN BE SAVED:" + by[1]);
    if (!by[2].empty()) out.push_back("not found in this release; not needed, the game's own code does it:" + by[2]);
    return out;
}

std::string write_region(const FoundRegion& found, std::string_view report) {
    const Build& b = found.build;
    std::string t(kFirstLine);
    t += "\ndisc\t" + std::string(b.disc_id) + "\t" + std::to_string(b.revision) + "\t" + std::string(b.like) + "\t" + std::string(b.sha256);
    t += "\nreport\t" + std::string(report) + "\n";
    for (const RelModule& m : found.modules)
        t += "module\t" + std::string(m.path) + "\t" + std::to_string(m.id) + "\t" + std::string(m.sha256) + "\t" + std::to_string(m.size) + "\t" +
             hex8(m.address) + "\t" + hex8(m.bss) + "\t" + std::string(m.loader) + "\n";
    for (const Place& p : found.places)
        t += "place\t" + std::string(p.name) + "\t" + hex8(p.address) + "\t" + (p.code ? "code" : "data") + "\t" + std::string(p.witness) + "\n";
    for (const std::string_view n : found.not_linked)
        if (!n.empty()) t += "without\t" + std::string(n) + "\n";
    for (const Unfound& u : found.unfound) t += "unfound\t" + std::string(u.name) + "\t" + std::string(kThen[static_cast<size_t>(u.then)]) + "\n";
    for (const auto& [known, here] : found.sites) t += "site\t" + hex8(known) + "\t" + hex8(here) + "\n";
    return t + "end\n";
}

std::string read_region(std::string_view text, FoundRegion& found, std::string& report) {
    const auto wrong = [](unsigned line) { return "line " + std::to_string(line) + " can't be read"; };
    bool header = false, ended = false;
    for (unsigned n = 1; !text.empty(); ++n) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (n == 1) {
            if (line != kFirstLine) return "it isn't a description this version reads";
            continue;
        }
        if (ended) return wrong(n);
        const auto c = cells(line);
        uint32_t a = 0, b = 0, id = 0, size = 0;
        if (c[0] == "disc" && c.size() == 5 && !header) {
            const Build* known = nullptr;
            for (const Build& k : builds())
                if (k.disc_id == c[3]) known = &k;
            if (!known || c[1].size() != 6 || c[4].size() != 64 || !number(c[2], 10, a)) return wrong(n);
            describe_header(found, *known, c[1], a, c[4]);
            header = true;
        } else if (!header) {
            return wrong(n);
        } else if (c[0] == "report" && c.size() == 2) {
            report = c[1];
        } else if (c[0] == "module" && c.size() == 8 && number(c[2], 10, id) && number(c[4], 10, size) && number(c[5], 16, a) && number(c[6], 16, b)) {
            found.modules.push_back({found.keep(c[1]), id, found.keep(c[3]), size, a, b, found.keep(c[7])});
        } else if (c[0] == "place" && c.size() == 5 && number(c[2], 16, a) && (c[3] == "code" || c[3] == "data")) {
            found.places.push_back({found.keep(c[1]), a, c[3] == "code", found.keep(c[4])});
        } else if (c[0] == "without" && c.size() == 2) {
            found.not_linked.push_back(found.keep(c[1]));
        } else if (const auto then = std::find(std::begin(kThen), std::end(kThen), c.back());
                   c[0] == "unfound" && c.size() == 3 && then != std::end(kThen)) {
            found.unfound.push_back({found.keep(c[1]), static_cast<Unfound::Then>(then - std::begin(kThen))});
        } else if (c[0] == "site" && c.size() == 3 && number(c[1], 16, a) && number(c[2], 16, b)) {
            found.sites.emplace_back(a, b);
        } else if (c[0] == "end" && c.size() == 1) {
            ended = true;
        } else {
            return wrong(n);
        }
    }
    if (!ended) return "it is cut short";
    found.finish();
    return "";
}

bool add_region(const char* const* lines, unsigned count) {
    for (unsigned i = 0; i < count; ++i) (added_text() += lines[i]) += '\n';
    return true;
}

const Build* added_region(std::string& report, std::string& problem) {
    struct Added {
        FoundRegion found;
        std::string report, problem;
    };
    static const Added added = [] {
        Added a;
        if (!added_text().empty()) a.problem = read_region(added_text(), a.found, a.report);
        return a;
    }();
    report = added.report, problem = added.problem;
    return added_text().empty() || !problem.empty() ? nullptr : &added.found.build;
}

}  // namespace qilin
