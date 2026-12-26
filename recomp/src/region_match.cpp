#include "region_match.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <format>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>

#include "region.hpp"
#include "region_needs.hpp"
#include "sdk_match.hpp"
#include "sha256.hpp"

namespace qilin::region {

namespace {

// Addresses the game's code can form: MEM1, and the lifter's placements of the modules.
bool is_address(uint32_t v) { return (v >= kMem1Base && v < kMem1Base + kMem1Size) || (v >= kModuleBase && v < kModuleLimit); }

uint64_t hash_of(const std::vector<uint32_t>& words) {
    std::vector<uint8_t> bytes;
    bytes.reserve(4 * words.size());
    for (const uint32_t w : words)
        for (const int shift : {24, 16, 8, 0}) bytes.push_back(static_cast<uint8_t>(w >> shift));
    return std::strtoull(sha256_hex(bytes).substr(0, 16).c_str(), nullptr, 16);
}

// One function read from its first instruction to its last: its words with the addresses left out, and
// the addresses, followed through lis and what completes it (or r13 and r2) as sdk::references does.
// `as`: a word read as another instead.
void read_function(const Dol& dol, uint32_t start, uint32_t end, uint32_t r13, uint32_t r2, Function& out, uint32_t (*as)(uint32_t) = nullptr) {
    enum class Kind : uint8_t { none, high, whole };  // a register's value: not known, a lis alone, a whole address
    std::array<uint32_t, 32> value{};
    std::array<Kind, 32> kind{};
    const auto s16 = [](uint32_t imm) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(imm))); };
    std::vector<uint32_t> strict, loose;
    for (uint32_t a = start; a < end; a += 4) {
        const uint32_t w = as ? as(dol.u32(a)) : dol.u32(a), op = w >> 26, d = w >> 21 & 31, ra = w >> 16 & 31, imm = w & 0xFFFFu;
        uint32_t kept = w;
        const bool small = (ra == 13 && kind[13] == Kind::none) || (ra == 2 && kind[2] == Kind::none);
        const uint32_t base = small ? (ra == 13 ? r13 : r2) : value[ra];
        const bool known = small || kind[ra] != Kind::none;
        // An address completed here: its low half goes too, unless it is an offset from a whole one.
        const auto form = [&](uint32_t v, uint32_t low_bits) {
            if (!is_address(v)) return;
            out.refs.push_back(v);
            if (small || kind[ra] == Kind::high) kept = w & ~low_bits;
        };
        if (op == 18) {
            kept = w & 0xFC000003u;
            uint32_t to = w & 0x03FFFFFCu;
            if (to & 0x02000000u) to |= 0xFC000000u;
            if (!(w & 2u)) to += a;
            if ((w & 1u) ? to != a + 4 : to < start || to >= end) out.calls.push_back(to);
            if (w & 1u)
                for (uint32_t r = 0; r <= 12; ++r) kind[r] = Kind::none;  // (a call may change them)
        } else if (op == 15 && ra == 0) {
            value[d] = imm << 16, kind[d] = Kind::high;
            if (is_address(value[d]) || is_address(value[d] - 0x8000u)) kept = w & 0xFFFF0000u;
        } else if (op == 15) {
            value[d] = base + (imm << 16);
            kind[d] = known ? Kind::high : Kind::none;
        } else if (op == 14 && ra != 0 && known) {
            const uint32_t v = base + s16(imm);
            form(v, 0xFFFFu);
            value[d] = v, kind[d] = Kind::whole;
        } else if (op == 14) {
            kind[d] = Kind::none;
        } else if (op == 24) {  // ori rA, rS, imm
            if (kind[d] == Kind::high && is_address(value[d] | imm)) {
                out.refs.push_back(value[d] | imm);
                kept = w & 0xFFFF0000u;
            }
            value[ra] = value[d] | imm;
            kind[ra] = kind[d] == Kind::none ? Kind::none : Kind::whole;
        } else if (op >= 32 && op <= 55) {
            if (known) form(base + s16(imm), 0xFFFFu);
            const bool store = (op >= 36 && op <= 39) || op == 44 || op == 45 || op == 47 || op >= 52;
            const bool update = (op & 1u) != 0 && op != 47;  // (stmw is 47, lmw 46)
            if (!store && op < 48) kind[d] = Kind::none;
            if (op == 46) std::fill(kind.begin() + d, kind.end(), Kind::none);
            if (update) kind[ra] = Kind::none;
        } else if (op == 56 || op == 57 || op == 60 || op == 61) {  // paired singles: 12 bits of offset
            const uint32_t offset = (w & 0x800u) ? (w & 0xFFFu) | 0xFFFFF000u : w & 0xFFFu;
            if (known) form(base + offset, 0xFFFu);
            if (op == 57 || op == 61) kind[ra] = Kind::none;
        } else if (op == 31 && (w >> 1 & 0x3FFu) == 444 && d == (w >> 11 & 31)) {  // mr rA, rS
            value[ra] = value[d], kind[ra] = kind[d];
        } else if (op == 31 || op == 21 || op == 20 || op == 23 || op == 25 || op == 26 || op == 27 || op == 28 || op == 29 || op == 7 || op == 8 ||
                   op == 12 || op == 13) {
            kind[d] = Kind::none, kind[ra] = Kind::none;  // (one of the two is written)
        }
        strict.push_back(kept);
        loose.push_back(sdk::mask_word(w));
    }
    out.address = start;
    out.words = static_cast<uint32_t>(strict.size());
    out.strict = hash_of(strict);
    out.loose = hash_of(loose);
}

// The registers' values __init_registers sets: a lis and an ori of each, close together. Only one place has all three.
bool start_registers(const Dol& dol, Program& out) {
    constexpr uint32_t kReach = 0x90;
    unsigned found = 0;
    for (const DolSection& s : dol.sections) {
        if (!s.text || s.address >= kModuleBase) continue;
        const auto pair = [&](uint32_t a, uint32_t r, uint32_t& v) {
            if (a + 8 > s.end()) return false;
            const uint32_t lis = dol.u32(a), ori = dol.u32(a + 4);
            if (lis >> 16 != (15u << 10 | r << 5) || ori >> 16 != (24u << 10 | r << 5 | r)) return false;
            v = lis << 16 | (ori & 0xFFFFu);
            return true;
        };
        for (uint32_t a = s.address; a + 8 <= s.end(); a += 4) {
            uint32_t r1 = 0, r2 = 0, r13 = 0;
            if (!pair(a, 1, r1)) continue;
            for (uint32_t b = a; b < a + kReach && b < s.end(); b += 4) pair(b, 2, r2), pair(b, 13, r13);
            if (r2 && r13) ++found, out.stack = r1, out.r2 = r2, out.r13 = r13;
        }
    }
    return found == 1;
}

const Shape* shape_at(const Shapes& s, uint32_t address) {
    const auto it = std::lower_bound(s.functions.begin(), s.functions.end(), address, [](const Shape& f, uint32_t a) { return f.address < a; });
    return it != s.functions.end() && it->address == address ? &*it : nullptr;
}
int number_of(const Shapes& s, uint32_t address) {
    const Shape* f = shape_at(s, address);
    return f ? static_cast<int>(f - s.functions.data()) : -1;
}

// The library routines the known builds' tables name, by their code.
using Names = std::map<uint64_t, std::set<std::string_view>>;
Names names_by_code(std::string_view hidden) {
    Names names;
    for (const Build& b : builds()) {
        const Shapes* s = b.disc_id == hidden ? nullptr : shapes_of(b.disc_id);
        if (!s) continue;
        for (const Place& p : b.places)
            if (const Shape* f = p.code && !p.name.starts_with("game_") ? shape_at(*s, p.address) : nullptr) names[f->strict].insert(p.name);
    }
    return names;
}

class Matcher {
public:
    Matcher(const Shapes& known, const Program& here, const SameModule& same, std::string_view hidden)
        : s_(known), p_(here), same_(same), names_(names_by_code(hidden)), name_(known.functions.size()) {
        if (const auto own = std::ranges::find(builds(), known.disc_id, &Build::disc_id); own != builds().end())
            for (const Place& p : own->places)
                if (const int f = p.code && !p.name.starts_with("game_") ? number_of(s_, p.address) : -1; f >= 0) name_[size_t(f)] = p.name;
        m_.to.assign(s_.functions.size(), -1);
        m_.from.assign(p_.functions.size(), -1);
        m_.strict.assign(s_.functions.size(), false);
        for (size_t t = 0; t < p_.functions.size(); ++t) {
            by_loose_[p_.functions[t].loose].push_back(static_cast<int>(t));
            ++strict_count_[p_.functions[t].strict];
        }
        for (size_t f = 0; f < s_.functions.size(); ++f) {
            by_order_[s_.functions[f].order] = static_cast<int>(f);
            const auto calls = calls_of(f);
            for (size_t k = 0; k < calls.size(); ++k)
                if (const int to = number_of(s_, calls[k]); to >= 0) callers_[to].emplace_back(static_cast<int>(f), k);
        }
    }

    Match run() {
        // The same code, found once on both sides, and long enough to be nothing else.
        for (size_t f = 0; f < s_.functions.size(); ++f) {
            const Shape& shape = s_.functions[f];
            if (shape.strict_count != 1 || shape.words < kSure || strict_count_[shape.strict] != 1 || shared(f)) continue;
            for (const int t : by_loose_[shape.loose])
                if (p_.functions[size_t(t)].strict == shape.strict && allowed(f, t)) take(f, t);
        }
        drop_contradicted();
        for (bool more = true; more;) {
            read_data();
            more = false;
            for (size_t f = 0; f < s_.functions.size(); ++f)
                if (m_.to[f] < 0)
                    if (const int t = pick(f); t >= 0) take(f, t), more = true;
        }
        drop_contradicted();
        read_data();
        return std::move(m_);
    }

private:
    static constexpr uint32_t kSure = 8, kSureLoose = 16;  // instructions

    std::span<const uint32_t> calls_of(size_t f) const { return s_.addresses.subspan(s_.functions[f].calls, s_.functions[f].call_count); }
    std::span<const uint32_t> refs_of(size_t f) const { return s_.addresses.subspan(s_.functions[f].refs, s_.functions[f].ref_count); }
    bool allowed(size_t f, int t) const {
        const Function& here = p_.functions[size_t(t)];
        if (same_ && !same_(s_.functions[f].address, here.address)) return false;
        // Other constants than the known one's, and just those of another routine.
        if (name_[f].empty() || here.words < kSure || here.strict == s_.functions[f].strict) return true;
        const auto it = names_.find(here.strict);
        return it == names_.end() || it->second.contains(name_[f]);
    }
    // Whether another routine has the same code but for what it refers to (VISetPre- and VISetPostRetraceCallback):
    // the known program may have the one and this program the other.
    bool shared(size_t f) const {
        if (name_[f].empty()) return false;
        const auto it = names_.find(s_.functions[f].strict);
        return it != names_.end() && it->second.size() > 1;
    }
    void take(size_t f, int t) {
        m_.to[f] = t, m_.from[size_t(t)] = static_cast<int>(f);
        m_.strict[f] = s_.functions[f].strict == p_.functions[size_t(t)].strict;
    }

    // What is known around a pair, for it and against it.
    struct Evidence {
        unsigned with = 0, against = 0, data = 0;  // (`data`: those of `with` that are data)
        bool all = true;  // everything the code refers to is known
    };
    Evidence evidence(size_t f, int t) const {
        Evidence e;
        const Function& here = p_.functions[size_t(t)];
        const auto calls = calls_of(f), refs = refs_of(f);
        if (calls.size() != here.calls.size() || refs.size() != std::min(here.refs.size(), kMostRefs)) {
            e.against = 1;
            return e;
        }
        const auto function = [&](uint32_t known, uint32_t now) {
            if (known == s_.functions[f].address) return void(now == here.address ? 0u : ++e.against);  // (itself)
            const int k = number_of(s_, known), n = p_.at(now);
            if (k >= 0 && m_.to[size_t(k)] >= 0) return void(++(m_.to[size_t(k)] == n ? e.with : e.against));
            e.all = false;
            if (n >= 0 && m_.from[size_t(n)] >= 0) ++e.against;  // (known to be another)
        };
        for (size_t k = 0; k < calls.size(); ++k) function(calls[k], here.calls[k]);
        for (size_t k = 0; k < refs.size(); ++k) {
            if (number_of(s_, refs[k]) >= 0) {
                function(refs[k], here.refs[k]);
            } else if (const auto it = m_.data.find(refs[k]); it != m_.data.end()) {
                if (it->second == here.refs[k]) ++e.with, ++e.data;
                else ++e.against;
            } else {
                e.all = false;
            }
        }
        return e;
    }

    // Data found again: where every matched function that refers to one agrees.
    void read_data() {
        m_.data.clear();
        std::set<uint32_t> disputed;
        for (size_t f = 0; f < s_.functions.size(); ++f) {
            if (m_.to[f] < 0) continue;
            const Function& here = p_.functions[size_t(m_.to[f])];
            const auto refs = refs_of(f);
            if (refs.size() != std::min(here.refs.size(), kMostRefs)) continue;
            for (size_t k = 0; k < refs.size(); ++k)
                if (const auto [it, added] = m_.data.emplace(refs[k], here.refs[k]); !added && it->second != here.refs[k]) disputed.insert(refs[k]);
        }
        for (const uint32_t a : disputed) m_.data.erase(a);
    }

    // Pairs that what they call speaks against more than for.
    void drop_contradicted() {
        read_data();
        std::vector<size_t> bad;
        for (size_t f = 0; f < s_.functions.size(); ++f)
            if (m_.to[f] >= 0)
                if (const Evidence e = evidence(f, m_.to[f]); e.against && e.against >= e.with) bad.push_back(f);
        for (const size_t f : bad) m_.from[size_t(m_.to[f])] = -1, m_.to[f] = -1, m_.strict[f] = false;
    }

    // Between the same two known neighbours, with nothing between them on either side but the same code in the same order.
    bool between(size_t f, int t) const {
        const auto side = [&](int step) {
            for (int k = step; k > -32 && k < 32; k += step) {
                const auto it = by_order_.find(s_.functions[f].order + static_cast<uint32_t>(k));
                const int n = t + k;
                if (it == by_order_.end() || n < 0 || size_t(n) >= p_.functions.size()) return false;
                if (const int to = m_.to[size_t(it->second)]; to >= 0) return to == n;
                if (m_.from[size_t(n)] >= 0 || p_.functions[size_t(n)].strict != s_.functions[size_t(it->second)].strict) return false;
            }
            return false;
        };
        return side(-1) && side(1);
    }

    // The one function of the program this one can be, or -1.
    int pick(size_t f) const {
        const Shape& shape = s_.functions[f];
        const auto same = by_loose_.find(shape.loose);
        if (same == by_loose_.end()) return -1;
        std::vector<std::pair<int, Evidence>> strict, loose;  // those nothing speaks against
        unsigned loose_here = 0;
        for (const int t : same->second) {
            const Function& here = p_.functions[size_t(t)];
            if (here.words != shape.words) continue;
            ++loose_here;
            if (m_.from[size_t(t)] >= 0 || !allowed(f, t)) continue;
            if (const Evidence e = evidence(f, t); !e.against) (here.strict == shape.strict ? strict : loose).emplace_back(t, e);
        }
        // Where the functions that call it call it now.
        std::optional<int> called;
        if (const auto it = callers_.find(static_cast<int>(f)); it != callers_.end())
            for (const auto& [caller, k] : it->second) {
                if (m_.to[size_t(caller)] < 0) continue;
                const Function& here = p_.functions[size_t(m_.to[size_t(caller)])];
                if (here.calls.size() != calls_of(size_t(caller)).size()) continue;
                const int t = p_.at(here.calls[k]);
                if (called && *called != t) return -1;
                called = t;
            }
        if (called) {
            for (const auto& [t, e] : strict)
                if (t == *called) return t;
            for (const auto& [t, e] : loose)
                if (t == *called && shape.words >= kSure && (e.with > 0 || between(f, t))) return t;
            return -1;
        }
        if (!strict.empty()) {
            int sure = -1;
            for (const auto& [t, e] : strict) {
                if (!between(f, t) && !(shape.alone && e.all && e.with)) continue;
                if (sure >= 0) return -1;
                sure = t;
            }
            if (sure >= 0) return sure;
            const auto& [t, e] = strict.front();
            const bool once = strict.size() == 1 && shape.strict_count == 1 && strict_count_.at(shape.strict) == 1;
            const bool whole = !shape.call_count && !shape.ref_count;  // (it refers to nothing: its code is all it is)
            if (shared(f) && !e.data) return -1;
            return once && (shape.words >= kSure || e.with || whole) ? t : -1;
        }
        if (loose.size() != 1 || loose_here != 1 || shape.loose_count != 1) return -1;
        const auto& [t, e] = loose.front();
        return shape.words >= kSureLoose || (shape.words >= kSure && e.with >= 2) ? t : -1;
    }

    const Shapes& s_;
    const Program& p_;
    const SameModule& same_;
    Names names_;
    std::vector<std::string_view> name_;  // by the shape's number: the library routine it is, if its table names it
    Match m_;
    std::unordered_map<uint64_t, std::vector<int>> by_loose_;
    std::unordered_map<uint64_t, unsigned> strict_count_;
    std::unordered_map<uint32_t, int> by_order_;
    std::unordered_map<int, std::vector<std::pair<int, size_t>>> callers_;
};

// PAL's SDK has OSGet/SetEuRgb60Mode where NTSC's has OSGet/SetProgressiveMode: the same code for another flag of
// the SRAM, bit 0x40 of the byte at 0x11 for bit 0x80 of the one at 0x13. (F-Zero AX has routines of both: that
// is how it is known.) An instruction of the first as the second has it.
uint32_t as_progressive(uint32_t w) {
    const uint32_t op = w >> 26;
    if ((op == 34 || op == 38) && (w & 0xFFFFu) == 0x11) return w + 2;  // lbz, stb
    if (op != 21) return w;                                            // rlwinm: the flag's place
    uint32_t shift = w >> 11 & 31, first = w >> 6 & 31, last = w >> 1 & 31;
    if (first == 31 && last == 31) shift = (shift + 31) & 31;  // (taken out, to bit 0)
    else first = (first + 31) & 31, last = (last + 31) & 31, shift = shift ? (shift + 1) & 31 : 0;
    return (w & ~0xFFFEu) | shift << 11 | first << 6 | last << 1;
}

// PAL's SDK also has OSGet/SetLanguage, beside the sound mode's (OSRtc.c): each takes the SRAM and gives it back
// with the very calls the sound mode's makes, and of its settings (+0x11 to +0x13) touches the language's byte alone.
bool is_language(const Dol& dol, const Function& f, bool sets, const Program& program, const std::map<std::string_view, uint32_t>& at) {
    const auto place = [&](std::string_view name) {
        const auto it = at.find(name);
        return it == at.end() ? 0u : it->second;
    };
    const int sound = program.at(place("OSGetSoundMode"));
    const uint32_t scb = place("Scb"), off = place("OSDisableInterrupts"), on = place("OSRestoreInterrupts");
    if (sound < 0 || !scb || !off || !on || f.words < 20 || f.words > 48) return false;
    const auto& calls = program.functions[size_t(sound)].calls;
    // (disable, restore where the SRAM is locked already, and the unlock: the setter has one more)
    if (calls.size() != 3 || calls[0] != off || calls[1] != on || f.calls.size() != (sets ? 4u : 3u) || !std::ranges::equal(calls, std::span(f.calls).first(3)) ||
        (sets && f.calls[3] != calls[2]) || std::ranges::find(f.refs, scb) == f.refs.end())
        return false;
    unsigned loads = 0, stores = 0;
    for (uint32_t a = f.address; a < f.address + 4 * f.words; a += 4) {
        const uint32_t w = dol.u32(a), op = w >> 26, ra = w >> 16 & 31, offset = w & 0xFFFFu;
        if ((op != 34 && op != 38) || ra == 1) continue;  // lbz, stb
        if (offset != 0x12) return false;
        ++(op == 34 ? loads : stores);
    }
    return loads > 0 && (stores > 0) == sets;
}

bool runs_without(std::string_view name) { return name == "GXLoadPosMtxImm" || name == "C_MTXLightPerspective"; }

// The game's own places (game_*) by what they are for. The game can't run without the first kind; one
// of the second is of use by itself; those of a further kind only all together.
enum class Use { needed, alone, pool, cameras };
Use use_of(std::string_view name) {
    for (const std::string_view n : {"game_ReadFile", "game_PageTableInit", "game_PageTableWords", "game_MemoryFlags", "game_MapPages", "game_ProtectPages", "game_ConsoleId"})
        if (name == n) return Use::needed;
    for (const std::string_view n : {"game_BootBusyLoop", "game_SoundTimeSpent", "game_MusicRingLook", "game_LoadMatrices", "game_LoadCurrentMatrix"})
        if (name == n) return Use::alone;
    for (const std::string_view n : {"game_DrawLine", "game_ShotLater", "game_ShotLater2", "game_FramePool", "game_FramePoolTake"})
        if (name == n) return Use::pool;
    return Use::cameras;
}

std::string joined(const std::vector<std::string>& names) {
    std::string s;
    for (const std::string& n : names) s += (s.empty() ? "" : " ") + n;
    return s.empty() ? "none" : s;
}

const PlanRow* row_of(const std::vector<PlanRow>& plan, uint32_t address) {
    const PlanRow* best = nullptr;  // the narrowest
    for (const PlanRow& r : plan)
        if (address >= r.start && address < r.end && (!best || r.end - r.start < best->end - best->start)) best = &r;
    return best;
}

}  // namespace

int Program::at(uint32_t address) const {
    const auto it = std::lower_bound(functions.begin(), functions.end(), address, [](const Function& f, uint32_t a) { return f.address < a; });
    return it != functions.end() && it->address == address ? static_cast<int>(it - functions.begin()) : -1;
}

Program read_program(const Dol& dol, const Cfg& cfg, std::string& problem) {
    Program p;
    p.entry = dol.entry;
    problem.clear();
    if (!start_registers(dol, p)) {
        problem = "its start-up code doesn't set the stack and the small-data registers as these games' does";
        return p;
    }
    for (const auto& [start, f] : cfg.functions()) {
        if (f.end <= start || !dol.mapped(start, f.end - start)) continue;
        read_function(dol, start, f.end, p.r13, p.r2, p.functions.emplace_back());
    }
    return p;
}

uint32_t Match::function(const Shapes& known, const Program& program, uint32_t address, bool strictly) const {
    const int f = number_of(known, address);
    if (f < 0 || to[size_t(f)] < 0 || (strictly && !strict[size_t(f)])) return 0;
    return program.functions[size_t(to[size_t(f)])].address;
}

Match match(const Shapes& known, const Program& program, const SameModule& same_module, std::string_view hidden) {
    return Matcher(known, program, same_module, hidden).run();
}

uint32_t datum(const Shapes& known, const Program& program, const Match& m, std::string_view place) {
    uint32_t found = 0, alike = 0;
    unsigned sure = 0, others = 0;
    bool alike_differ = false;
    // Beside what the function forms: right only where all that lies between moved with it, so something on
    // the place's other side must have moved as far.
    const auto moved_whole = [&](uint32_t was, uint32_t now, int32_t delta) {
        const uint32_t target = was + static_cast<uint32_t>(delta);
        return std::ranges::any_of(m.data, [&](const auto& d) {
            const int64_t beyond = delta < 0 ? int64_t{target} - int64_t{d.first} : int64_t{d.first} - int64_t{target};
            return beyond >= 0 && beyond < 0x400 && d.second - d.first == now - was;
        });
    };
    std::optional<uint32_t> known_address;
    for (const Recipe& r : known.recipes) {
        if (r.place != place) continue;
        const int f = number_of(known, r.function);
        if (f < 0 || m.to[size_t(f)] < 0) continue;
        const Function& here = program.functions[size_t(m.to[size_t(f)])];
        if (r.reference >= here.refs.size()) continue;
        const Shape& shape = known.functions[size_t(f)];
        const uint32_t was = known.addresses[shape.refs + r.reference], at = here.refs[r.reference] + static_cast<uint32_t>(r.delta);
        if (r.delta && (!m.strict[size_t(f)] || !moved_whole(was, here.refs[r.reference], r.delta))) continue;
        known_address = was + static_cast<uint32_t>(r.delta);
        if (m.strict[size_t(f)]) {
            if (sure++ && at != found) return 0;
            found = at;
        } else {
            alike_differ |= others++ && at != alike;
            alike = at;
        }
    }
    // Two that are the same code outweigh one whose code changed; else all must agree, also the functions that aren't
    // its witnesses.
    if (sure >= 2) return found;
    if (alike_differ || (sure && others && alike != found) || (!sure && others < 2)) return 0;
    const uint32_t at = sure ? found : alike;
    if (!known_address) return 0;
    const auto it = m.data.find(*known_address);
    if (it == m.data.end() ? std::ranges::none_of(known.recipes, [&](const Recipe& r) { return r.place == place && r.delta; }) : it->second != at) return 0;
    // One witness alone may load the same things in another order. What lies close together in the known build
    // (one source file's) lies in the same order here.
    if (sure + others == 1) {
        const auto after = m.data.upper_bound(*known_address);
        if (after != m.data.end() && after->first - *known_address < 64 && after->second <= at) return 0;
        const auto before = m.data.lower_bound(*known_address);
        if (before != m.data.begin() && *known_address - std::prev(before)->first < 64 && std::prev(before)->second >= at) return 0;
    }
    return at;
}

uint32_t place_here(const Shapes& known, const Program& program, const Match& m, const Place& p) {
    if (p.name == "_SDA_BASE_") return program.r13;
    if (p.name == "_SDA2_BASE_") return program.r2;
    if (p.name == "_stack_addr") return program.stack;
    const auto own = std::ranges::find(builds(), known.disc_id, &Build::disc_id);
    if (p.name == "__ArenaLo") {
        // As OSInit works it out, with no debugger attached: alike in the four. Not where its code takes another end of the stack.
        const auto it = m.data.find(own == builds().end() ? 0u : own->address("_stack_addr"));
        return it != m.data.end() && it->second != program.stack ? 0 : (program.stack + 31) & ~31u;
    }
    if (p.name == "main" && own != builds().end()) {
        // The game's own, so another region's may be other code. But it is what __start calls, by definition: where
        // __start is the same code, the same one of its calls.
        for (size_t f = 0; f < known.functions.size(); ++f) {
            const Shape& s = known.functions[f];
            const std::span<const uint32_t> calls = known.addresses.subspan(s.calls, s.call_count);
            const auto call = std::ranges::find(calls, p.address);
            if (call == calls.end() || m.to[f] < 0 || !m.strict[f] || std::ranges::count(calls, p.address) != 1 || s.address != own->address("__start")) continue;
            const Function& here = program.functions[size_t(m.to[f])];
            if (here.calls.size() == calls.size()) return here.calls[size_t(call - calls.begin())];
        }
    }
    return p.code ? m.function(known, program, p.address, p.name.starts_with("game_")) : datum(known, program, m, p.name);
}

std::map<std::string_view, Where> find_places(const Shapes& known, const std::vector<PlanRow>& known_plan, const Dol& dol, const Program& program,
                                              const Match& m, std::string_view hidden) {
    std::map<std::string_view, Where> at;
    const Build& own = *std::ranges::find(builds(), known.disc_id, &Build::disc_id);
    for (const Place& p : own.places) {
        const uint32_t address = place_here(known, program, m, p);
        const bool alike = p.code && address && p.name != "main" && !m.function(known, program, p.address, true);
        at[p.name] = {address, !address ? How::missing : alike ? How::alike : How::same};
    }
    std::map<uint32_t, std::string_view> taken;  // the functions that are a place already
    for (const Place& p : own.places)
        if (p.code && at[p.name].address) taken.emplace(at[p.name].address, p.name);
    const auto set = [&](const Place& p, uint32_t address, How how) {
        at[p.name] = {address, how};
        if (p.code) taken.emplace(address, p.name);
    };
    const auto free_function = [&](uint32_t address) {
        const int n = program.at(address);
        return n >= 0 && address < kModuleBase && m.from[size_t(n)] < 0 && !taken.contains(address);
    };

    // ---- the other games' ----
    const SameModule program_only = [](uint32_t was, uint32_t now) { return was < kModuleBase && now < kModuleBase; };
    struct Other {
        const Build* build;
        const Shapes* shapes;
        Match match;
    };
    std::vector<Other> others;
    for (const Build& b : builds())
        if (const Shapes* s = shapes_of(b.disc_id); s && b.disc_id != known.disc_id && b.disc_id != hidden)
            others.push_back({&b, s, match(*s, program, program_only, hidden)});
    for (const bool code : {true, false})
        for (const Place& p : own.places) {
            if (p.code != code || at[p.name].address || p.name.starts_with("game_") || p.name == "main" || p.name == "__ArenaLo") continue;
            uint32_t one = 0;
            bool differ = false;
            for (const Other& o : others) {
                const Place* q = o.build->place(p.name);
                if (!q || q->code != p.code) continue;
                const uint32_t a = p.code ? o.match.function(*o.shapes, program, q->address, true) : datum(*o.shapes, program, o.match, p.name);
                if (!a) continue;
                differ |= one && a != one;
                one = a;
            }
            if (one && !differ && (!p.code || free_function(one))) set(p, one, How::other_game);
        }

    // Data the known program hasn't and this one may (a newer SDK's): by all of them alike, or not at all.
    for (const std::string_view name : own.not_linked) {
        uint32_t one = 0;
        bool differ = false;
        for (const Other& o : others) {
            const Place* q = o.build->place(name);
            const uint32_t a = q && !q->code && !name.starts_with("game_") ? datum(*o.shapes, program, o.match, name) : 0;
            if (!a) continue;
            differ |= one && a != one;
            one = a;
        }
        if (one && !differ) at[name] = {one, How::other_game};
    }

    // ---- the start ----
    const Place *start = own.place("__start"), *main = own.place("main");
    if (start && !at["__start"].address && free_function(program.entry)) set(*start, program.entry, How::start);
    if (main && !at["main"].address)
        if (const int n = program.at(at["__start"].address); n >= 0) {
            const auto& calls = program.functions[size_t(n)].calls;
            const uint32_t init = at["__init_user"].address, exit = at["exit"].address;
            for (size_t k = 0; init && exit && k + 2 < calls.size(); ++k)
                if (calls[k] == init && calls[k + 2] == exit && program.at(calls[k + 1]) >= 0) {
                    set(*main, calls[k + 1], How::start);
                    break;
                }
        }

    // ---- a replaced routine whose code changed ----
    const Names names = names_by_code(hidden);
    std::map<uint64_t, std::set<std::string_view>> loose_names;
    for (const Build& b : builds())
        if (const Shapes* s = b.disc_id == hidden ? nullptr : shapes_of(b.disc_id))
            for (const Place& p : b.places)
                if (const Shape* f = p.code ? shape_at(*s, p.address) : nullptr) loose_names[f->loose].insert(p.name);
    const auto another = [&](const auto& list, uint64_t hash, std::string_view name) {
        const auto it = list.find(hash);
        return it != list.end() && !it->second.contains(name);
    };
    std::vector<std::pair<const Place*, uint32_t>> changed;
    for (const Place& p : own.places) {
        const PlanRow* row = row_of(known_plan, p.address);
        const int f = number_of(known, p.address);
        if (!p.code || at[p.name].address || p.name.starts_with("game_") || runs_without(p.name) || f < 0 || !row || row->plan != "replace") continue;
        const Shape& shape = known.functions[size_t(f)];
        uint32_t to = 0;
        unsigned callers = 0;
        bool differ = false;
        for (size_t c = 0; c < known.functions.size(); ++c) {
            if (m.to[c] < 0 || !m.strict[c]) continue;
            const Shape& by = known.functions[c];
            const auto calls = known.addresses.subspan(by.calls, by.call_count);
            const auto& here = program.functions[size_t(m.to[c])].calls;
            bool calls_it = false;
            for (size_t k = 0; k < calls.size() && calls.size() == here.size(); ++k)
                if (calls[k] == p.address) differ |= to && here[k] != to, to = here[k], calls_it = true;
            callers += calls_it;
        }
        if (callers < 2 || differ || !free_function(to)) continue;
        const int n = program.at(to);
        const Function& here = program.functions[size_t(n)];
        const auto neighbour = [&](int step) {
            const int k = f + step;
            return k >= 0 && size_t(k) < known.functions.size() && known.functions[size_t(k)].order == shape.order + static_cast<uint32_t>(step) &&
                   m.to[size_t(k)] >= 0 && m.to[size_t(k)] == n + step;
        };
        if (!neighbour(-1) && !neighbour(1)) continue;
        if (here.words > 2 * shape.words + 8 || shape.words > 2 * here.words + 8) continue;
        // Another routine called in its place: known by its code, or by its instructions alone.
        if (another(names, here.strict, p.name) || another(loose_names, here.loose, p.name)) continue;
        Function read;
        read_function(dol, to, to + 4 * here.words, program.r13, program.r2, read, as_progressive);
        if (read.strict == shape.strict) continue;
        changed.emplace_back(&p, to);
    }
    for (const auto& [p, to] : changed)
        if (std::ranges::count(changed, to, &std::pair<const Place*, uint32_t>::second) == 1) set(*p, to, How::calls);

    // ---- by the order a library is linked in ----
    // The linker keeps an object file's functions in their order, so where a routine's neighbours are is where it is.
    // Not a function that another routine's code or instructions are known to be.
    const auto can_be = [&](const Place& p, const Shape& shape, uint32_t address) {
        if (!free_function(address)) return false;
        const Function& here = program.functions[size_t(program.at(address))];
        return here.words <= 2 * shape.words + 8 && shape.words <= 2 * here.words + 8 && !another(names, here.strict, p.name) && !another(loose_names, here.loose, p.name);
    };
    const auto replaced = [&](const Place& p) {
        const PlanRow* row = row_of(known_plan, p.address);
        return p.code && !at[p.name].address && !p.name.starts_with("game_") && !runs_without(p.name) && row && row->plan == "replace";
    };
    // OSInit: what __start calls next after DBInit, beside a neighbour it has in the known build.
    if (const Place* init = own.place("OSInit"); init && replaced(*init))
        if (const int n = program.at(at["__start"].address), f = number_of(known, init->address); n >= 0 && f >= 0 && at["DBInit"].address) {
            const auto& calls = program.functions[size_t(n)].calls;
            const auto db = std::ranges::find(calls, at["DBInit"].address);
            const auto user = std::ranges::find(calls, at["__init_user"].address);
            if (db != calls.end() && user != calls.end() && user - db > 1 && can_be(*init, known.functions[size_t(f)], db[1])) {
                const int here = program.at(db[1]);
                const auto beside = [&](int step) {
                    const int k = f + step;
                    return k >= 0 && size_t(k) < known.functions.size() && known.functions[size_t(k)].order == known.functions[size_t(f)].order + static_cast<uint32_t>(step) &&
                           m.to[size_t(k)] == here + step;
                };
                if (beside(-1) || beside(1)) set(*init, db[1], How::calls);
            }
        }
    // The one function between two that lie around the routine in a known build, by all of them alike.
    std::vector<std::pair<const Place*, uint32_t>> between;
    for (const Place& p : own.places) {
        if (!replaced(p)) continue;
        uint32_t one = 0;
        bool differ = false;
        const auto look = [&](const Shapes& s, const Match& by, uint32_t address) {
            const int f = number_of(s, address);
            if (f < 1 || size_t(f) + 1 >= s.functions.size()) return;
            const Shape &before = s.functions[size_t(f) - 1], &shape = s.functions[size_t(f)], &after = s.functions[size_t(f) + 1];
            const int from = by.to[size_t(f) - 1], to = by.to[size_t(f) + 1];
            if (before.order + 1 != shape.order || shape.order + 1 != after.order || from < 0 || to != from + 2 || !by.strict[size_t(f) - 1] || !by.strict[size_t(f) + 1]) return;
            const uint32_t a = program.functions[size_t(from) + 1].address;
            if (!can_be(p, shape, a)) return;
            differ |= one && a != one;
            one = a;
        };
        look(known, m, p.address);
        for (const Other& o : others)
            if (const Place* q = o.build->place(p.name)) look(*o.shapes, o.match, q->address);
        if (one && !differ) between.emplace_back(&p, one);
    }
    for (const auto& [p, to] : between)
        if (std::ranges::count(between, to, &std::pair<const Place*, uint32_t>::second) == 1) set(*p, to, How::calls);
    // As many functions between the nearest two that are known as there: each is the one in its turn, if it calls
    // what that one calls. And a routine with no room left for it was not linked: every function there is another.
    std::map<uint32_t, int> placed;  // the known build's places, by address: the function here
    for (const Place& p : own.places)
        if (p.code && at[p.name].address) placed[p.address] = program.at(at[p.name].address);
    const auto here_of = [&](size_t f) {
        const auto it = placed.find(known.functions[f].address);
        return it != placed.end() ? it->second : m.to[f];
    };
    std::vector<std::pair<const Place*, uint32_t>> in_turn;
    for (const Place& p : own.places) {
        const int number = number_of(known, p.address);
        if (!replaced(p) || number < 0) continue;
        const size_t f = static_cast<size_t>(number);
        constexpr size_t kMost = 6;
        const auto anchor = [&](int step) -> std::optional<size_t> {
            for (size_t k = f, steps = 0; steps < kMost; ++steps) {
                if (step < 0 ? k == 0 : k + 1 >= known.functions.size()) return std::nullopt;
                const size_t next = step < 0 ? k - 1 : k + 1;
                if (known.functions[next].order != known.functions[k].order + static_cast<uint32_t>(step)) return std::nullopt;
                if (here_of(next) >= 0) return next;
                k = next;
            }
            return std::nullopt;
        };
        const auto before = anchor(-1), after = anchor(1);
        if (!before || !after) continue;
        const int from = here_of(*before), to = here_of(*after);
        if (to <= from || to - from > static_cast<int>(2 * kMost)) continue;
        // Known to be another: a function of a game that hasn't the routine, the same code.
        const auto another_here = [&](int n) {
            if (m.from[size_t(n)] >= 0 || taken.contains(program.functions[size_t(n)].address)) return true;
            return std::ranges::any_of(others, [&](const Other& o) {
                const int g = o.match.from[size_t(n)];
                return g >= 0 && o.match.strict[size_t(g)] && std::ranges::find(o.build->not_linked, p.name) != o.build->not_linked.end();
            });
        };
        bool all_others = true;
        for (int n = from + 1; n < to; ++n) all_others = all_others && another_here(n);
        if (all_others) {
            // (Not if something that is the same code still calls a function where that one called it.)
            bool called = false;
            for (size_t c = 0; c < known.functions.size(); ++c) {
                const auto calls = known.addresses.subspan(known.functions[c].calls, known.functions[c].call_count);
                called |= m.to[c] >= 0 && m.strict[c] && std::ranges::find(calls, p.address) != calls.end();
            }
            if (!called) at[p.name].how = How::left_out;
            continue;
        }
        if (static_cast<size_t>(to - from) != *after - *before) continue;
        const int n = from + static_cast<int>(f - *before);
        const Function& here = program.functions[size_t(n)];
        const Shape& shape = known.functions[f];
        if (another_here(n) || !can_be(p, shape, here.address) || here.calls.size() != shape.call_count) continue;
        const auto calls = known.addresses.subspan(shape.calls, shape.call_count);
        unsigned with = 0;
        bool against = false;
        for (size_t k = 0; k < calls.size(); ++k) {
            const int callee = number_of(known, calls[k]);
            const int now = callee < 0 ? -1 : here_of(size_t(callee));
            if (now < 0) continue;
            against |= program.functions[size_t(now)].address != here.calls[k];
            ++with;
        }
        if (with >= 2 && !against) in_turn.emplace_back(&p, here.address);
    }
    for (const auto& [p, to] : in_turn)
        if (std::ranges::count(in_turn, to, &std::pair<const Place*, uint32_t>::second) == 1) set(*p, to, How::calls);

    // Two data that are one here: a witness was read wrongly.
    for (const Place& p : own.places)
        for (const Place& q : own.places)
            if (!p.code && !q.code && p.address < q.address && at[p.name].address && at[p.name].address == at[q.name].address && q.name != "__ArenaLo" &&
                p.name != "__ArenaLo")
                at[p.name] = at[q.name] = {};
    return at;
}

Found describe(const Build& known, const Shapes& shapes, const std::vector<PlanRow>& known_plan, const Dol& dol, const Program& program,
               const Match& m, const std::map<std::string_view, Where>& found, std::string_view disc_id, unsigned revision,
               std::vector<RelModule> modules) {
    Found out;
    FoundRegion& r = out.region;
    describe_header(r, known, disc_id, revision, dol.sha256);
    r.modules = std::move(modules);
    for (RelModule& mod : r.modules) mod.path = r.keep(mod.path), mod.sha256 = r.keep(mod.sha256), mod.loader = r.keep(mod.loader);

    // ---- the places ----
    std::map<std::string_view, uint32_t> at;  // 0: not found
    std::vector<std::string> off, left_out, alike, by_others, by_calls;
    for (const auto& [name, where] : found) {
        at[name] = where.address;
        if (where.how == How::alike) alike.emplace_back(name);
        if (where.how == How::other_game) by_others.emplace_back(name);
        if (where.how == How::calls || where.how == How::start) by_calls.emplace_back(name);
    }
    std::map<uint32_t, uint32_t> sites;
    bool all_sites = true;
    for (const Site& s : shapes.sites) {
        const uint32_t f = m.function(shapes, program, s.function, !s.needed);
        if (f) sites[s.address] = f + (s.address - s.function);
        else if (s.needed) out.needed.push_back(std::format("the known build's function at {:08X}", s.function));
        else all_sites = false;
    }
    // The numbers of the game's modes and scenes, which flipper/games has: taken to be the known build's only where
    // every function its table's shapes know them by is the same code. A mode more or less is another number there.
    bool numbers = true;
    for (const Recipe& recipe : shapes.recipes)
        if (recipe.place == "game_Mode" || recipe.place == "game_Submode" || recipe.place == "game_Scene")
            numbers = numbers && m.function(shapes, program, recipe.function, true) != 0;
    bool pool = true, cameras = all_sites && numbers;
    for (const auto& [name, address] : at)
        if (!address && name.starts_with("game_")) {
            if (use_of(name) == Use::pool) pool = false;
            if (use_of(name) == Use::cameras) cameras = false;
        }
    // A library routine the linker left out here: its neighbours follow one another with nothing between.
    const auto linker_left_out = [&](const Place& p) {
        if (found.at(p.name).how == How::left_out) return true;
        const Shape* s = shape_at(shapes, p.address);
        if (!p.code || !s) return false;
        // (Not if something that is the same code still calls a function where that one called it.)
        for (size_t c = 0; c < shapes.functions.size(); ++c) {
            const auto calls = shapes.addresses.subspan(shapes.functions[c].calls, shapes.functions[c].call_count);
            if (m.to[c] >= 0 && m.strict[c] && std::ranges::find(calls, p.address) != calls.end()) return false;
        }
        const Shape *before = nullptr, *after = nullptr;
        for (const Shape* k = s; k != shapes.functions.data() && !before;) {
            --k;
            if (k->order + static_cast<uint32_t>(s - k) != s->order) break;  // (a function between isn't in the list)
            if (m.to[size_t(k - shapes.functions.data())] >= 0) before = k;
        }
        for (const Shape* k = s + 1; k != shapes.functions.data() + shapes.functions.size() && !after; ++k)
            if (k->order != s->order + static_cast<uint32_t>(k - s)) break;
            else if (m.to[size_t(k - shapes.functions.data())] >= 0) after = k;
        return before && after &&
               m.to[size_t(before - shapes.functions.data())] + 1 == m.to[size_t(after - shapes.functions.data())];
    };
    // One that wasn't found and can be done without (region_needs.hpp), but for what is lifted anyway: every function
    // that can be it is made to stop the program by its name. Those are what a function that is the same code calls
    // where that one called it, and the unknown ones beside its nearest neighbours that are known. If there are
    // none, a call of it couldn't be told, and it is needed.
    std::map<uint32_t, std::vector<std::string_view>> can_be;
    const auto could_be = [&](uint32_t address, std::string_view name) {
        const int n = program.at(address);
        if (n < 0 || address >= kModuleBase || m.from[size_t(n)] >= 0) return false;
        for (const auto& [other, where] : found)
            if (where.address == address) return false;
        auto& names = can_be[address];
        if (std::ranges::find(names, name) == names.end()) names.push_back(name);
        return true;
    };
    const auto goes_without = [&](const Place& p) {
        const MayMiss* may = may_miss(p.name, known.disc_id);
        if (!may) return false;
        bool any = may->then == Unfound::Then::lifted;
        if (const Shape* s = p.code && !any ? shape_at(shapes, p.address) : nullptr) {
            for (size_t c = 0; c < shapes.functions.size(); ++c) {
                if (m.to[c] < 0 || !m.strict[c]) continue;
                const auto calls = shapes.addresses.subspan(shapes.functions[c].calls, shapes.functions[c].call_count);
                const auto& here = program.functions[size_t(m.to[c])].calls;
                for (size_t k = 0; k < calls.size() && calls.size() == here.size(); ++k)
                    if (calls[k] == p.address && could_be(here[k], p.name)) any = true;
            }
            constexpr int kMost = 64;  // functions of its own between two known ones: more is another program there
            const int at_known = static_cast<int>(s - shapes.functions.data());
            for (const int step : {-1, 1}) {
                int k = at_known + step;
                const auto next_to = [&] {  // (a function between isn't in the list)
                    return k >= 0 && size_t(k) < shapes.functions.size() && shapes.functions[size_t(k)].order == s->order + static_cast<uint32_t>(k - at_known);
                };
                while (next_to() && m.to[size_t(k)] < 0) k += step;
                if (!next_to()) continue;
                const int from = m.to[size_t(k)];
                int to = from - step;
                const auto own = [&](int n) { return n >= 0 && size_t(n) < program.functions.size() && m.from[size_t(n)] < 0; };
                while (own(to) && std::abs(to - from) <= kMost) to -= step;
                if (std::abs(to - from) > kMost) continue;
                for (int n = from - step; n != to; n -= step)
                    if (could_be(program.functions[size_t(n)].address, p.name)) any = true;
            }
        }
        if (any) r.unfound.push_back({r.keep(p.name), may->then});
        return any;
    };
    std::set<std::string_view> without(known.not_linked.begin(), known.not_linked.end());
    for (const Place& p : known.places) {
        const uint32_t address = at[p.name];
        const bool game = p.name.starts_with("game_");
        const Use use = game ? use_of(p.name) : Use::needed;
        const bool wanted = !game || use == Use::needed || use == Use::alone || (use == Use::pool ? pool : cameras);
        if (address && wanted) {
            // (A witness whose own code changed needn't form the address any more; nor one that only gave it here.)
            const auto how = [&](std::string_view name) { return found.at(name).how; };
            const bool witness = !p.witness.empty() && at[p.witness] != 0 && how(p.witness) != How::calls && (p.code || how(p.name) != How::other_game);
            r.places.push_back({r.keep(p.name), address, p.code, witness ? r.keep(p.witness) : std::string_view{}});
            ++out.places_right;
        } else if ((game && use != Use::needed) || runs_without(p.name)) {
            off.emplace_back(p.name);
        } else if (linker_left_out(p)) {
            without.insert(p.name), left_out.emplace_back(p.name);
        } else if (!goes_without(p)) {
            out.needed.emplace_back(p.name);
        }
    }
    for (const std::string_view name : known.not_linked)
        if (const auto it = found.find(name); it != found.end() && it->second.address) {
            without.erase(name);
            r.places.push_back({r.keep(name), it->second.address, false});
        }
    if (cameras)
        for (const auto& s : sites) r.sites.push_back(s);
    else
        for (const Site& s : shapes.sites)
            if (s.needed && sites.contains(s.address)) r.sites.emplace_back(s.address, sites[s.address]);

    // ---- routines the known build's program hasn't, and this one may: by the other games' shapes ----
    std::map<uint32_t, std::string_view> added;
    for (const std::string_view name : known.not_linked) {
        if (name.empty()) continue;
        std::set<uint32_t> here;
        const auto candidate = [&](uint32_t address) {
            const int n = program.at(address);
            if (n >= 0 && m.from[size_t(n)] < 0 && program.functions[size_t(n)].words >= 8) here.insert(address);
        };
        if (name == "OSGetLanguage" || name == "OSSetLanguage")
            for (const Function& f : program.functions)
                if (is_language(dol, f, name == "OSSetLanguage", program, at)) candidate(f.address);
        if (const std::string_view ntsc = name == "OSGetEuRgb60Mode" ? "OSGetProgressiveMode" : name == "OSSetEuRgb60Mode" ? "OSSetProgressiveMode" : ""; !ntsc.empty())
            for (const Build& other : builds()) {
                const Place* p = other.place(ntsc);
                const Shape* s = p ? shape_at(*shapes_of(other.disc_id), p->address) : nullptr;
                for (size_t n = 0; s && n < program.functions.size(); ++n) {
                    const Function& f = program.functions[n];
                    if (f.words != s->words || m.from[n] >= 0 || f.address >= kModuleBase) continue;
                    Function read;
                    read_function(dol, f.address, f.address + 4 * f.words, program.r13, program.r2, read, as_progressive);
                    if (read.strict == s->strict && f.strict != s->strict) candidate(f.address);
                }
            }
        for (const Build& other : builds()) {
            const Place* p = other.place(name);
            const Shapes* theirs = p && other.disc_id != known.disc_id ? shapes_of(other.disc_id) : nullptr;
            const Shape* s = theirs ? shape_at(*theirs, p->address) : nullptr;
            if (!s || s->words < 8 || s->strict_count != 1) continue;
            // What it calls and refers to must be that too, by name.
            const auto agrees = [&](const Function& f) {
                unsigned with = 0;
                const auto pair = [&](uint32_t was, uint32_t now) {
                    for (const Place& q : other.places)
                        if (q.address == was)
                            if (const auto it = at.find(q.name); it != at.end() && it->second) return it->second == now ? (++with, true) : false;
                    return true;
                };
                const auto calls = theirs->addresses.subspan(s->calls, s->call_count), refs = theirs->addresses.subspan(s->refs, s->ref_count);
                if (f.calls.size() != calls.size() || f.refs.size() != refs.size()) return false;
                for (size_t k = 0; k < calls.size(); ++k)
                    if (!pair(calls[k], f.calls[k])) return false;
                for (size_t k = 0; k < refs.size(); ++k)
                    if (!pair(refs[k], f.refs[k])) return false;
                return with > 0 || f.words >= 24;
            };
            uint32_t one = 0;
            unsigned times = 0;
            for (const Function& f : program.functions)
                if (f.strict == s->strict && agrees(f)) one = f.address, ++times;
            if (times == 1) candidate(one);
        }
        if (here.empty()) continue;
        if (here.size() > 1 || added.contains(*here.begin())) {
            if (const MayMiss* may = may_miss(name, known.disc_id); may && may->then != Unfound::Then::lifted) {
                bool all = true;
                for (const uint32_t address : here) all = could_be(address, name) && all;
                if (all) {
                    without.erase(name), r.unfound.push_back({r.keep(name), may->then});
                    continue;
                }
            }
            out.needed.push_back(std::string(name) + " (the known build hasn't it, and here it could be more than one function)");
            continue;
        }
        added[*here.begin()] = name;
        without.erase(name);
        r.places.push_back({r.keep(name), *here.begin(), true});
    }
    // Its counterpart there: this program has the other standard's.
    for (const auto& [address, name] : added) {
        const std::string_view ntsc = name == "OSGetEuRgb60Mode" ? "OSGetProgressiveMode" : name == "OSSetEuRgb60Mode" ? "OSSetProgressiveMode" : "";
        if (!ntsc.empty() && std::erase(out.needed, std::string(ntsc))) without.insert(ntsc), left_out.emplace_back(ntsc);
    }
    for (const std::string_view n : without) r.not_linked.push_back(r.keep(n));

    // ---- the plan, function by function ----
    out.plan.push_back({kMem1Base, kMem1Base + kMem1Size, "lift", "GameCube MEM1"});
    const auto& fns = program.functions;
    const auto known_row = [&](size_t n) -> const PlanRow* {
        const int f = m.from[n];
        const PlanRow* row = f < 0 ? nullptr : row_of(known_plan, shapes.functions[size_t(f)].address);
        return row && row->plan != "lift" ? row : nullptr;
    };
    // The places found otherwise than by their own shapes, planned as in the known build.
    std::map<uint32_t, const PlanRow*> elsewhere;
    for (const Place& p : known.places)
        if (const Where w = found.at(p.name); p.code && (w.how == How::other_game || w.how == How::start || w.how == How::calls))
            if (const PlanRow* row = row_of(known_plan, p.address); row && row->plan != "lift" && !runs_without(p.name)) elsewhere[w.address] = row;
    std::set<uint32_t> hooked;  // the game's own places that are used here
    for (const Place& p : r.places) hooked.insert(p.address);
    unsigned own_code = 0;
    std::vector<const PlanRow*> rows(fns.size());
    for (size_t n = 0; n < fns.size(); ++n) {
        rows[n] = known_row(n);
        if (const auto it = elsewhere.find(fns[n].address); it != elsewhere.end()) rows[n] = it->second;
        // An enhancement's that is off: lifted plainly, as nothing stands in for it.
        if (rows[n] && !hooked.contains(fns[n].address))
            if (const uint32_t was = shapes.functions[size_t(m.from[n])].address; std::ranges::any_of(known.places, [&](const Place& p) {
                    return p.address == was && (p.name.starts_with("game_") || runs_without(p.name));
                }))
                rows[n] = nullptr;
    }
    // One that isn't the known build's is lifted, as all that isn't in a plan: nothing stands in for it. But one that
    // lies in a replaced library and uses data only that library's replaced code uses would work on what the runtime
    // no longer keeps there: it is replaced too, by nothing, so that the program stops by name if it is called.
    std::set<uint32_t> replaced_data;
    for (const bool replaced : {true, false})
        for (size_t n = 0; n < fns.size(); ++n)
            if ((rows[n] && rows[n]->plan == "replace") == replaced && (replaced || m.from[n] >= 0 || fns[n].address >= kModuleBase))
                for (const uint32_t a : fns[n].refs) replaced ? void(replaced_data.insert(a)) : void(replaced_data.erase(a));
    std::map<uint32_t, std::string> stops;  // a function's library, and why there is nothing for it
    for (const auto& [address, names] : can_be) {
        if (added.contains(address)) continue;
        std::string text;
        for (const std::string_view name : names) text += (text.empty() ? "" : " or ") + std::string(name);
        stops[address] = "perhaps " + text + ", which was not found for certain in this release";
    }
    for (size_t n = 1; n + 1 < fns.size(); ++n) {
        if (m.from[n] >= 0 || fns[n].address >= kModuleBase || added.contains(fns[n].address)) continue;
        size_t before = n, after = n;
        while (before > 0 && m.from[before] < 0) --before;
        while (after + 1 < fns.size() && m.from[after] < 0) ++after;
        if (!rows[before] || rows[before] != rows[after] || rows[before]->plan != "replace" || rows[n]) continue;
        ++own_code;
        if (std::ranges::any_of(fns[n].refs, [&](uint32_t a) { return replaced_data.contains(a); }))
            stops.try_emplace(fns[n].address, rows[before]->library + ": not in the known build; nothing stands in for it");
    }
    for (size_t n = 0; n < fns.size(); ++n) {
        const uint32_t start = fns[n].address, end = start + 4 * fns[n].words;
        if (const auto it = added.find(start); it != added.end()) {
            out.plan.push_back({start, end, "replace", "a library's: " + std::string(it->second)});
        } else if (const auto stop = stops.find(start); stop != stops.end()) {
            out.plan.push_back({start, end, "replace", stop->second});
        } else if (rows[n]) {
            const bool on = rows[n]->plan != "wrap" && n > 0 && rows[n - 1] == rows[n] && !added.contains(fns[n - 1].address) && !stops.contains(fns[n - 1].address) && out.plan.size() > 1;
            if (on) out.plan.back().end = end;
            else out.plan.push_back({start, end, rows[n]->plan, rows[n]->library});
        }
    }
    r.finish();

    size_t matched_functions = 0, same_code = 0;
    for (size_t f = 0; f < shapes.functions.size(); ++f) matched_functions += m.to[f] >= 0, same_code += m.strict[f];
    std::vector<std::string> new_names, unfound;
    for (const Unfound& u : r.unfound) unfound.emplace_back(u.name);
    for (const auto& [address, name] : added) new_names.emplace_back(name);
    out.report = std::format("AV-Flipper: disc {} revision {}, main.dol {}, {} modules, {} functions; like {}: {} of {} places, {} of {} functions "
                             "({} the same code); needed and not found: {}; not found and done without: {}; off: {}; not in this program: {}; only in this one: {}; not the same code: {}; "
                             "by another game's code: {}; by what calls them: {}; the modes' numbers: {}; {} functions of its own in replaced libraries, {} of them "
                             "stop the program if called",
                             disc_id, revision, dol.sha256, r.modules.size(), fns.size(), known.disc_id, out.places_right, known.places.size(), matched_functions,
                             shapes.functions.size(), same_code, joined(out.needed), joined(unfound), joined(off), joined(left_out), joined(new_names), joined(alike), joined(by_others), joined(by_calls), numbers ? "as known" : "not certain", own_code, stops.size());
    return out;
}

std::string write_shapes(const Build& known, const Program& program, const std::vector<PlanRow>& plan, std::vector<Site> sites) {
    const auto& fns = program.functions;
    std::unordered_map<uint64_t, unsigned> strict_count;
    std::unordered_map<uint64_t, std::vector<size_t>> by_loose;
    std::vector<std::vector<size_t>> callers(fns.size());
    for (size_t n = 0; n < fns.size(); ++n) {
        ++strict_count[fns[n].strict];
        by_loose[fns[n].loose].push_back(n);
        for (const uint32_t to : fns[n].calls)
            if (const int k = program.at(to); k >= 0 && (callers[size_t(k)].empty() || callers[size_t(k)].back() != n)) callers[size_t(k)].push_back(n);
    }
    // Good to know others by: found by its hash alone, and not so long that any change is in it.
    const auto telling = [&](size_t n) { return strict_count[fns[n].strict] == 1 && fns[n].words >= 8 && fns[n].words <= 600; };

    std::set<size_t> core;
    const auto add = [&](uint32_t address, std::string_view what) {
        const int n = program.at(address);
        if (n < 0) throw DolError(std::format("{} ({:08X}) is no function", what, address));
        core.insert(static_cast<size_t>(n));
    };
    for (const Place& p : known.places)
        if (p.code) add(p.address, p.name);
    for (size_t n = 0; n < fns.size(); ++n)
        if (const PlanRow* row = row_of(plan, fns[n].address); row && row->plan != "lift") core.insert(n);
    for (Site& s : sites) {
        const auto next = std::upper_bound(fns.begin(), fns.end(), s.address, [](uint32_t a, const Function& f) { return a < f.address; });
        if (next == fns.begin() || s.address >= std::prev(next)->address + 4 * std::prev(next)->words)
            throw DolError(std::format("the runtime names {:08X}, which is in no function", s.address));
        s.function = std::prev(next)->address;
        add(s.function, "a site");
    }
    // The data: from up to six functions each that form the very address, else from its witness.
    std::vector<Recipe> recipes;
    std::map<uint32_t, std::vector<std::pair<size_t, uint32_t>>> formed;
    for (size_t n = 0; n < fns.size(); ++n)
        for (size_t k = 0; k < std::min(fns[n].refs.size(), kMostRefs); ++k)
            if (auto& by = formed[fns[n].refs[k]]; by.empty() || by.back().first != n) by.emplace_back(n, static_cast<uint32_t>(k));
    for (const Place& p : known.places) {
        if (p.code || p.name == "_SDA_BASE_" || p.name == "_SDA2_BASE_" || p.name == "_stack_addr" || p.name == "__ArenaLo") continue;
        const size_t before = recipes.size();
        for (const bool sure : {true, false})
            for (const auto& [n, k] : formed[p.address])
                if (telling(n) == sure && recipes.size() - before < 6 && (sure || recipes.size() == before)) recipes.push_back({p.name, fns[n].address, k, 0});
        if (const int w = p.witness.empty() ? -1 : program.at(known.address(p.witness)); w >= 0) {
            std::optional<uint32_t> best;
            const auto& refs = fns[size_t(w)].refs;
            const auto far = [&](size_t k) { return std::abs(int64_t{p.address} - int64_t{refs[k]}); };
            for (size_t k = 0; k < std::min(refs.size(), kMostRefs); ++k)
                if (far(k) < 256 && (!best || far(k) < far(*best))) best = static_cast<uint32_t>(k);
            if (best) recipes.push_back({p.name, fns[size_t(w)].address, *best, static_cast<int32_t>(int64_t{p.address} - int64_t{refs[*best]})});
        }
        if (recipes.size() == before) throw DolError(std::format("{} ({:08X}): no function forms its address", p.name, p.address));
        for (size_t k = before; k < recipes.size(); ++k) add(recipes[k].function, "a witness");
    }
    // And around them: who calls them, whom they call, their neighbours.
    std::set<size_t> all = core;
    for (const size_t n : core) {
        unsigned kept = 0;
        for (const size_t c : callers[n])
            if (telling(c) && kept < 4) all.insert(c), ++kept;
        for (const uint32_t to : fns[n].calls)
            if (const int k = program.at(to); k >= 0) all.insert(static_cast<size_t>(k));
        for (size_t k = n >= 2 ? n - 2 : 0; k <= n + 2 && k < fns.size(); ++k) all.insert(k);
    }

    std::string addresses, functions;
    uint32_t used = 0;
    const auto list = [&](std::span<const uint32_t> values) {
        for (const uint32_t v : values) addresses += std::format("{}0x{:08X},", used++ % 12 ? " " : "\n    ", v);
    };
    for (const size_t n : all) {
        const Function& f = fns[n];
        const auto& same = by_loose[f.loose];
        const bool alone = std::ranges::none_of(same, [&](size_t k) { return k != n && fns[k].calls == f.calls && fns[k].refs == f.refs; });
        const std::span<const uint32_t> refs = std::span(f.refs).first(std::min(f.refs.size(), kMostRefs));
        functions += std::format("    {{0x{:08X}, {}, 0x{:016X}ull, 0x{:016X}ull, {}, {}, {}, {}, {}, {}, {}, {}}},\n", f.address, f.words, f.strict, f.loose, n,
                                 std::min(strict_count[f.strict], 60000u), std::min<size_t>(same.size(), 60000), alone, used, f.calls.size(),
                                 used + f.calls.size(), refs.size());
        list(f.calls);
        list(refs);
    }
    std::string text = std::format("// Written by `qilin shapes` from {}'s disc (region_match.hpp): do not edit. What its functions around the places of\n"
                                   "// its table and in the ranges of its plan look like, for another region's or revision's: hashes, lengths, and the\n"
                                   "// addresses they call and refer to.\n",
                                   known.disc_id);
    text += "constexpr uint32_t kAddresses[] = {" + addresses + "\n};\nconstexpr Shape kFunctions[] = {\n" + functions + "};\nconstexpr Recipe kRecipes[] = {\n";
    for (const Recipe& r : recipes) text += std::format("    {{\"{}\", 0x{:08X}, {}, {}}},\n", r.place, r.function, r.reference, r.delta);
    text += "};\nconstexpr Site kSites[] = {\n";
    for (const Site& s : sites) text += std::format("    {{0x{:08X}, 0x{:08X}, {}}},\n", s.address, s.function, s.needed);
    return text + "};\n";
}

}  // namespace qilin::region
