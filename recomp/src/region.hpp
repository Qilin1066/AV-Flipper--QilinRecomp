// The description of a build this port doesn't know, made at the player's build from the known one of
// the same game (region_match.hpp) and carried by the program it was made for: as text, which `qilin
// lift` writes beside the lifted code (region.txt) and into it (table.cpp), and the runtime reads back.
// A program lifted from a build the port knows has none.
//
// Runtime code: no std::format.
#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "builds.hpp"

namespace qilin {

// A description with the storage it needs.
struct FoundRegion {
    Build build{};
    std::deque<std::string> text;  // what its names are kept in
    std::vector<Place> places;
    std::vector<std::string_view> not_linked;
    std::vector<Unfound> unfound;
    std::vector<RelModule> modules;
    std::vector<std::pair<uint32_t, uint32_t>> sites;  // by the known build's address

    FoundRegion() = default;
    FoundRegion(FoundRegion&&) = default;
    FoundRegion& operator=(FoundRegion&&) = default;
    FoundRegion(const FoundRegion&) = delete;
    FoundRegion& operator=(const FoundRegion&) = delete;

    std::string_view keep(std::string_view s) { return text.emplace_back(s); }
    void finish();  // the build's lists, from the vectors above
};

// The known build another region's or revision's disc is described from: the same three-letter game
// and the same maker (F-Zero GX and AX share GFZ, not the maker); nullptr if there is none, or if the
// disc is one the port knows. The known disc's own ID and revision with another main.dol is a changed
// or damaged image, but for F-Zero AX, whose header doesn't say its revision: `same_header` allows it.
const Build* known_like(std::string_view disc_id, unsigned revision, bool same_header = false);

// What the disc ID says of the build, and what is the known build's: everything but its places,
// modules and sites.
void describe_header(FoundRegion& found, const Build& known, std::string_view disc_id, unsigned revision, std::string_view sha256);

// What happens for each place that wasn't found, in words, a line each: said as it is built and as it starts.
std::vector<std::string> unfound_lines(const Build& build);

std::string write_region(const FoundRegion& found, std::string_view report);
// An error in words if it isn't one.
std::string read_region(std::string_view text, FoundRegion& found, std::string& report);

// Called by the program's own table.cpp before main: the lines of its region.txt.
bool add_region(const char* const* lines, unsigned count);
// The build this program was lifted from, if the port doesn't know it (else nullptr), and its report.
// `problem` is set if there is a description and it can't be read.
const Build* added_region(std::string& report, std::string& problem);

}  // namespace qilin
