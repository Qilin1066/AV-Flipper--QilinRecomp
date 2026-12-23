// The relocatable module lifted at one placement and run at another (rel.hpp,
// lift.cpp, runtime/src/system.cpp), over a synthetic REL: a text section whose
// lis/addi pairs are relocated into its data, its BSS and the DOL, a call
// inside it and one into the DOL, a data section with a pointer into the text
// and a high half of its own. Checked: the addis instructions RelImage::link
// records; that the lifted code adds qilin::rt::g_rel_delta there and nowhere
// else, and that this gives what linking at the other placement gives; and that
// calls into the moved module reach its lifted functions (rt::link_module). A second
// module's switch, whose jump table holds the linked addresses, takes the distance off.
// Then two modules that import each other (headers of versions 1 and 2), linked at two
// places in turn: cross-module data, calls and branches, what stays open while the other
// isn't linked, an unload and a reload elsewhere, and the stops for stale pointers.
// And a module that a loader makes in memory (module_loader.hpp), with a loader written for the test.
// No game files.
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <print>
#include <set>
#include <string>
#include <vector>

#include "cfg.hpp"
#include "decoder.hpp"
#include "dol.hpp"
#include "lift.hpp"
#include "module_loader.hpp"
#include "qilin/rt/cpu.hpp"
#include "qilin/rt/report.hpp"
#include "qilin/rt/system.hpp"
#include "rel.hpp"

using namespace qilin;
namespace rt = qilin::rt;

namespace {

int failures = 0;
#define CHECK(cond)                                                                     \
    do {                                                                                \
        if (!(cond)) {                                                                  \
            std::println(stderr, "{}:{}: CHECK failed: {}", __FILE__, __LINE__, #cond); \
            ++failures;                                                                 \
        }                                                                               \
    } while (0)

void put_be32(std::vector<uint8_t>& d, size_t o, uint32_t v) {
    d[o] = static_cast<uint8_t>(v >> 24);
    d[o + 1] = static_cast<uint8_t>(v >> 16);
    d[o + 2] = static_cast<uint8_t>(v >> 8);
    d[o + 3] = static_cast<uint8_t>(v);
}
uint32_t sext16(uint32_t v) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v & 0xFFFFu))); }

// A DOL with one function at its entry (blr), the module's callee there.
constexpr uint32_t kDolEntry = 0x80003100u, kDolData = 0x80005678u;
std::vector<uint8_t> dol_bytes() {
    std::vector<uint8_t> bytes(0x200, 0);
    put_be32(bytes, 0x00, 0x100);  // text0: file offset, address, size
    put_be32(bytes, 0x48, kDolEntry);
    put_be32(bytes, 0x90, 0x100);
    put_be32(bytes, 0xD8, 0x80006000u);  // BSS
    put_be32(bytes, 0xDC, 0x1000);
    put_be32(bytes, 0xE0, kDolEntry);
    for (size_t i = 0x100; i < 0x200; i += 4) put_be32(bytes, i, 0x4E800020u);  // blr
    return bytes;
}

// The module (id 7): section 1 text (file 0x80, 0x40 bytes), 2 data (0xC0, 0x20), 3 BSS (0x40).
constexpr uint32_t kText = 0x80, kData = 0xC0, kBssSize = 0x40;
std::vector<uint8_t> rel_bytes() {
    std::vector<uint8_t> b(0x178, 0);
    put_be32(b, 0x00, 7);         // id
    put_be32(b, 0x0C, 4);         // sections
    put_be32(b, 0x10, 0x4C);      // the section table
    put_be32(b, 0x1C, 3);         // version
    put_be32(b, 0x20, kBssSize);
    put_be32(b, 0x28, 0xE0);      // the import table: two entries
    put_be32(b, 0x2C, 16);
    b[0x30] = 1, b[0x31] = 1;     // prolog at text+0, epilog at text+0x30
    b[0x33] = 3;                  // the BSS section
    put_be32(b, 0x38, 0x30);
    put_be32(b, 0x40, 32);        // alignment, BSS alignment
    put_be32(b, 0x44, 32);
    put_be32(b, 0x4C + 8, kText | 1), put_be32(b, 0x4C + 12, 0x40);
    put_be32(b, 0x4C + 16, kData), put_be32(b, 0x4C + 20, 0x20);
    put_be32(b, 0x4C + 28, kBssSize);
    const uint32_t text[16] = {
        0x3C600000u, 0x38630000u,  // +00 lis r3 / addi r3: data+4
        0x3C800000u, 0x38840000u,  // +08 lis r4 / addi r4: BSS+0x10
        0x3CA00000u, 0x38A50000u,  // +10 lis r5 / addi r5: the DOL's data
        0x80C30000u, 0x90C40000u,  // +18 lwz r6,0(r3); stw r6,0(r4)
        0x48000001u, 0x48000001u,  // +20 bl text+0x30; bl the DOL's entry
        0x4E800020u, 0x60000000u,  // +28 blr; nop
        0x3CE00000u, 0x38E70000u,  // +30 lis r7 / addi r7: BSS+0x3C
        0x4E800020u, 0x60000000u,  // +38 blr; nop
    };
    for (uint32_t i = 0; i < 16; ++i) put_be32(b, kText + 4 * i, text[i]);
    put_be32(b, kData + 4, 0x12345678u);
    put_be32(b, 0xE0, 7), put_be32(b, 0xE4, 0xF0);    // this module's relocations
    put_be32(b, 0xE8, 0), put_be32(b, 0xEC, 0x150);   // the DOL's
    size_t at = 0xF0;
    const auto record = [&](uint16_t delta, uint8_t type, uint8_t section, uint32_t addend = 0) {
        put_be32(b, at, (uint32_t{delta} << 16) | (uint32_t{type} << 8) | section);
        put_be32(b, at + 4, addend);
        at += 8;
    };
    constexpr uint8_t addr32 = 1, lo = 4, ha = 6, rel24 = 10, section = 202, end = 203;
    record(0, section, 1);
    record(0x02, ha, 2, 4), record(4, lo, 2, 4);
    record(4, ha, 3, 0x10), record(4, lo, 3, 0x10);
    record(0x12, rel24, 1, 0x30);
    record(0x12, ha, 3, 0x3C), record(4, lo, 3, 0x3C);
    record(0, section, 2);
    record(0, addr32, 1, 0x30);   // a pointer to text+0x30
    record(0x1C, ha, 3, 0);       // a high half in the data: not an instruction
    record(0, end, 0);
    at = 0x150;
    record(0, section, 1);
    record(0x12, ha, 0, kDolData), record(4, lo, 0, kDolData);
    record(0x0E, rel24, 0, kDolEntry);
    record(0, end, 0);
    return b;
}

// Lifted for one placement (the low halves of the data's and the BSS's addresses
// past 0x8000, so the high halves carry), run at another.
constexpr uint32_t kLifted = 0x80107F80u, kLiftedBss = 0x80208000u;
constexpr uint32_t kActual = 0x80312340u, kActualBss = 0x80423460u;
constexpr uint32_t kDelta[2] = {kActual - kLifted, kActualBss - kLiftedBss};

void fn_first(rt::Cpu& c) { c.r[3] = 1; }
void fn_second(rt::Cpu& c) { c.r[3] = 2; }

// A second module (id 8, no BSS): a switch over r3 whose jump table is in the module's data,
// so it holds the addresses the module is linked at. Text at file 0x80 (0x40 bytes), the
// table at 0xC0: cases 0, 1 and 2 at text+0x20, +0x28 and +0x38, the default at +0x30.
std::vector<uint8_t> switch_rel_bytes() {
    std::vector<uint8_t> b(0x118, 0);
    put_be32(b, 0x00, 8);
    put_be32(b, 0x0C, 3);
    put_be32(b, 0x10, 0x4C);
    put_be32(b, 0x1C, 3);
    put_be32(b, 0x28, 0xD0);  // one import: this module
    put_be32(b, 0x2C, 8);
    b[0x30] = 1;              // prolog at text+0
    put_be32(b, 0x40, 32);
    put_be32(b, 0x44, 32);
    put_be32(b, 0x4C + 8, kText | 1), put_be32(b, 0x4C + 12, 0x40);
    put_be32(b, 0x4C + 16, kData), put_be32(b, 0x4C + 20, 0x10);
    const uint32_t text[16] = {
        0x28030002u, 0x4181002Cu,  // +00 cmplwi r3,2; bgt the default
        0x3C800000u, 0x5460103Au,  // +08 lis r4 (the table); slwi r0,r3,2
        0x38840000u, 0x7C04002Eu,  // +10 addi r4; lwzx r0,r4,r0
        0x7C0903A6u, 0x4E800420u,  // +18 mtctr r0; bctr
        0x38600000u, 0x4E800020u,  // +20 li r3,0; blr
        0x38600001u, 0x4E800020u,  // +28 li r3,1; blr
        0x3860FFFFu, 0x4E800020u,  // +30 li r3,-1; blr (the default)
        0x38600002u, 0x4E800020u,  // +38 li r3,2; blr
    };
    for (uint32_t i = 0; i < 16; ++i) put_be32(b, kText + 4 * i, text[i]);
    put_be32(b, 0xD0, 8), put_be32(b, 0xD4, 0xD8);
    size_t at = 0xD8;
    const auto record = [&](uint16_t delta, uint8_t type, uint8_t section, uint32_t addend = 0) {
        put_be32(b, at, (uint32_t{delta} << 16) | (uint32_t{type} << 8) | section);
        put_be32(b, at + 4, addend);
        at += 8;
    };
    record(0, 202, 1);
    record(0x0A, 6, 2, 0), record(8, 4, 2, 0);  // the table's address: lis at +08, addi at +10
    record(0, 202, 2);
    record(0, 1, 1, 0x20), record(4, 1, 1, 0x28), record(4, 1, 1, 0x38);
    record(0, 203, 0);
    return b;
}

// What RelImage::link refuses, one fault at a time in the first module: each with its reason
// (the lifter stops on it rather than lift a module it can't place).
void test_rejections() {
    struct Case {
        const char* what;
        std::function<void(std::vector<uint8_t>&, uint32_t&, uint32_t&)> spoil;
        const char* says;
    };
    // The first module's relocation records (rel_bytes): 0xF0 its own stream, 0x150 the DOL's.
    const auto type_at = [](std::vector<uint8_t>& b, size_t record, uint8_t type) { b[record + 2] = type; };
    const Case cases[] = {
        {"a file shorter than its header", [](auto& b, auto&, auto&) { b.resize(0x40); }, "header or file size"},
        {"version 4", [](auto& b, auto&, auto&) { put_be32(b, 0x1C, 4); }, "unsupported REL version"},
        {"a misaligned section table", [](auto& b, auto&, auto&) { put_be32(b, 0x10, 0x4E); }, "section or import table is outside"},
        {"an import table past the end", [](auto& b, auto&, auto&) { put_be32(b, 0x2C, 0x200); }, "section or import table is outside"},
        {"a placement off the module's alignment", [](auto&, auto& at, auto&) { at += 4; }, "misaligned or outside MEM1"},
        {"a BSS outside MEM1", [](auto&, auto&, auto& bss) { bss = 0x81800000u; }, "misaligned or outside MEM1"},
        {"a BSS over the file", [](auto&, auto& at, auto& bss) { bss = at + 0x20; }, "BSS overlaps the loaded file"},
        {"text not a whole number of words", [](auto& b, auto&, auto&) { put_be32(b, 0x4C + 12, 0x42); }, "invalid file bounds or alignment"},
        {"two sections in the same bytes", [](auto& b, auto&, auto&) { put_be32(b, 0x4C + 16, kText + 0x10); }, "sections overlap"},
        {"a BSS section of another size", [](auto& b, auto&, auto&) { put_be32(b, 0x20, 0x80); }, "unsupported REL BSS layout"},
        {"an epilog past its section", [](auto& b, auto&, auto&) { put_be32(b, 0x38, 0x40); }, "entry point is outside"},
        {"one module's relocations twice", [](auto& b, auto&, auto&) { put_be32(b, 0xE8, 7); }, "missing or repeated"},
        {"a relocation before its section", [&](auto& b, auto&, auto&) { type_at(b, 0xF0, 1); }, "precedes its section"},
        {"a section chosen without file data", [](auto& b, auto&, auto&) { b[0xF3] = 3; }, "without file data"},
        {"a patch past its section", [](auto& b, auto&, auto&) { b[0xF8] = 0x01; }, "outside or misaligned in its section"},
        {"a target past its section", [](auto& b, auto&, auto&) { put_be32(b, 0xFC, 0x100); }, "target is outside its section"},
        {"an unknown relocation type", [&](auto& b, auto&, auto&) { type_at(b, 0x138, 99); }, "unsupported REL relocation type 99 (relocation record at file offset 0x138)"},
        {"REL24 on an instruction that isn't a branch", [](auto& b, auto&, auto&) { put_be32(b, kText + 0x24, 0x60000000u); },
         "does not target a relative branch"},
        {"a stream without its end", [&](auto& b, auto&, auto&) { type_at(b, 0x170, 201); }, "missing its end marker (module 0, from file offset 0x150)"},
    };
    for (const Case& c : cases) {
        std::vector<uint8_t> b = rel_bytes();
        uint32_t at = kLifted, bss = kLiftedBss;
        c.spoil(b, at, bss);
        const auto linked = RelImage::link(b, at, bss);
        const bool refused = !linked && linked.error().find(c.says) != std::string::npos;
        if (!refused) std::println(stderr, "{}: {}", c.what, linked ? "linked" : linked.error());
        CHECK(refused);
    }
}

// The switch module lifted at one placement and linked at another: the switch takes the
// module's distance off the table's address before matching its cases.
void test_jump_table() {
    constexpr uint32_t lifted_at = 0x80600000u, actual_at = 0x80734560u, delta = actual_at - lifted_at;
    const std::vector<uint8_t> rel = switch_rel_bytes();
    const auto lifted = RelImage::link(rel, lifted_at, 0), actual = RelImage::link(rel, actual_at, 0);
    CHECK(lifted && actual);
    if (!lifted || !actual) return;
    const uint32_t text = lifted_at + kText;
    std::map<uint32_t, uint8_t> want;
    want[text + 0x08] = 0;
    CHECK(lifted->ha_relocations == want);
    for (const uint32_t c : {0x20u, 0x28u, 0x38u}) {
        const uint32_t i = c == 0x20u ? 0 : c == 0x28u ? 1 : 2;
        CHECK(read_be32(lifted->file.data() + kData + 4 * i) == text + c);
        CHECK(read_be32(actual->file.data() + kData + 4 * i) - delta == text + c);  // what the switch matches
    }
    auto dol = Dol::parse(dol_bytes());
    CHECK(dol && dol->add_analysis_sections(lifted->sections, lifted->file).has_value());
    if (!dol) return;
    Cfg cfg(*dol);
    const uint32_t entry[] = {lifted->entries[0]};
    cfg.run(entry);
    CHECK(cfg.functions().contains(text));
    if (!cfg.functions().contains(text)) return;
    LiftInput in = lift_input(cfg, cfg.functions().at(text));
    in.rel_ha = [&](uint32_t pc) { return pc == text + 0x08 ? 0 : -1; };
    const Lifted plain = lift(in);
    in.relocatable = true;
    const Lifted moved = lift(in);
    const std::string cases = std::format(" case 0x{:08X}u: goto L_{:08X}; case 0x{:08X}u: goto L_{:08X}; case 0x{:08X}u: goto L_{:08X};",
                                          text + 0x20, text + 0x20, text + 0x28, text + 0x28, text + 0x38, text + 0x38);
    CHECK(moved.ok && moved.code.contains("switch (ctr - ::qilin::rt::g_rel_delta[0]) {" + cases));
    CHECK(plain.ok && plain.code.contains("switch (ctr) {" + cases));  // (not marked relocatable: the table as lifted)
    CHECK(moved.code.contains(std::format(" = 0u + {}u + ::qilin::rt::g_rel_delta[0];", (lifted_at + kData + 0x8000u) & 0xFFFF0000u)));
    if (failures) std::println(stderr, "{}", moved.code);
}

// ---- two modules that import each other

struct Record {
    uint16_t delta;
    uint8_t type, section;
    uint32_t addend;
};
constexpr uint8_t kAddr32 = 1, kLo = 4, kHa = 6, kRel24 = 10, kSection = 202, kEnd = 203;
constexpr uint32_t kPairText = 0x80, kPairData = 0xC0, kPairBss = 0x20, kPairEnd = 0xD0, kPairImports = 0xD1;

// Text at file 0x80 (0x40 bytes), data at 0xC0 (0x10), a BSS of 0x20 bytes, then the
// imports and relocations, not aligned (as in real files): the same layout, so the same offsets, for both modules.
std::vector<uint8_t> pair_bytes(uint32_t version, uint32_t id, const uint32_t (&text)[16],
                                const std::map<uint32_t, std::vector<Record>>& imports) {
    std::vector<uint8_t> b(kPairImports + 8 * imports.size(), 0);
    const uint32_t table = version == 1 ? 0x40 : 0x48;
    put_be32(b, 0x00, id), put_be32(b, 0x0C, 4), put_be32(b, 0x10, table), put_be32(b, 0x1C, version), put_be32(b, 0x20, kPairBss);
    put_be32(b, 0x28, kPairImports), put_be32(b, 0x2C, static_cast<uint32_t>(8 * imports.size()));
    b[0x30] = 1;
    if (version >= 2) put_be32(b, 0x40, 8), put_be32(b, 0x44, 8);
    put_be32(b, table + 8, kPairText | 1), put_be32(b, table + 12, 0x40);
    put_be32(b, table + 16, kPairData), put_be32(b, table + 20, 0x10);
    put_be32(b, table + 28, kPairBss);
    for (uint32_t i = 0; i < 16; ++i) put_be32(b, kPairText + 4 * i, text[i]);
    uint32_t entry = kPairImports;
    for (const auto& [module, records] : imports) {
        put_be32(b, entry, module), put_be32(b, entry + 4, static_cast<uint32_t>(b.size()));
        entry += 8;
        for (const Record& r : records) {
            const size_t at = b.size();
            b.resize(at + 8);
            put_be32(b, at, (uint32_t{r.delta} << 16) | (uint32_t{r.type} << 8) | r.section);
            put_be32(b, at + 4, r.addend);
        }
    }
    return b;
}
constexpr uint32_t kBlr = 0x4E800020u, kNop = 0x60000000u;
// Module 21: +00 forms module 22's data+4 (r3) and BSS+8 (r4), calls its text+0 and returns; +20 returns.
std::vector<uint8_t> left_bytes() {
    return pair_bytes(2, 21, {0x3C600000u, 0x38630000u, 0x3C800000u, 0x38840000u, 0x48000001u, kBlr, 0, 0,
                              kBlr, kNop, kNop, kNop, kNop, kNop, kNop, kNop},
                      {{22, {{0, kSection, 1, 0}, {2, kHa, 2, 4}, {4, kLo, 2, 4}, {4, kHa, 3, 8}, {4, kLo, 3, 8}, {2, kRel24, 1, 0},
                             {0, kSection, 2, 0}, {4, kAddr32, 1, 0}, {0, kEnd, 0, 0}}},
                       {21, {{0, kSection, 2, 0}, {0, kAddr32, 1, 0x20}, {0, kEnd, 0, 0}}}});
}
// Module 22: +00 forms its own data (r5) and branches to module 21's text+0x20; its data points there too.
std::vector<uint8_t> right_bytes() {
    return pair_bytes(1, 22, {0x3CA00000u, 0x38A50000u, 0x48000000u, kNop, kNop, kNop, kNop, kNop,
                              kNop, kNop, kNop, kNop, kNop, kNop, kNop, kNop},
                      {{21, {{0, kSection, 1, 0}, {8, kRel24, 1, 0x20}, {0, kSection, 2, 0}, {0, kAddr32, 1, 0x20}, {0, kEnd, 0, 0}}},
                       {22, {{0, kSection, 1, 0}, {2, kHa, 2, 0}, {4, kLo, 2, 0}, {0, kEnd, 0, 0}}}});
}

// The lifter's placements, and the numbers 0 and 1.
constexpr RelModule kPair[] = {
    {"left.rel", 21, "-", 0, kModuleBase, kModuleBase + 0x10000},
    {"right.rel", 22, "-", 0, kModuleBase + 0x100, kModuleBase + 0x20000},
};
constexpr uint32_t kLeftText = kModuleBase + kPairText, kRightText = kModuleBase + 0x100 + kPairText;

struct Placed {
    uint32_t address, bss;
};
// Both linked at these places; a module without a place isn't linked.
std::vector<std::optional<RelImage>> link_pair(const std::optional<Placed> (&at)[2]) {
    const std::vector<uint8_t> files[2] = {left_bytes(), right_bytes()};
    std::vector<std::optional<RelImage>> placed(2), out(2);
    for (size_t n = 0; n < 2; ++n)
        if (at[n]) placed[n] = RelImage::place(files[n], at[n]->address, at[n]->bss).value();
    const RelResolver others = [&](uint32_t id, unsigned section, uint32_t offset) -> std::expected<std::optional<RelTarget>, std::string> {
        for (size_t n = 0; n < 2; ++n)
            if (placed[n] && placed[n]->id == id)
                return RelTarget{placed[n]->sections[section].address + offset, static_cast<int>(2 * n + (placed[n]->sections[section].offset ? 0 : 1))};
        return std::optional<RelTarget>{};
    };
    for (size_t n = 0; n < 2; ++n) {
        if (!at[n]) continue;
        auto image = RelImage::link(files[n], at[n]->address, at[n]->bss, static_cast<unsigned>(n), others);
        CHECK(image.has_value());
        if (image) out[n] = std::move(*image);
        else std::println(stderr, "{}: {}", kPair[n].path, image.error());
    }
    return out;
}

// What the lifted code of the pair does, by hand: data across modules through the deltas, a call
// and a branch across modules behind the tests that they are linked.
uint32_t g_formed[3];
void fn_left_leaf(rt::Cpu& c) { c.r[6] = 21; }
void fn_right(rt::Cpu& c) {
    g_formed[2] = kPair[1].address + kPairData + rt::g_rel_delta[2];
    if (!rt::g_rel_linked[0]) return c.hooks->trap(c, kRightText + 8, "call into left.rel, which isn't linked");
    fn_left_leaf(c);
}
void fn_left(rt::Cpu& c) {
    g_formed[0] = kPair[1].address + kPairData + 4 + rt::g_rel_delta[2];
    g_formed[1] = kPair[1].bss + 8 + rt::g_rel_delta[3];
    if (!rt::g_rel_linked[1]) return c.hooks->trap(c, kLeftText + 0x10, "call into right.rel, which isn't linked");
    fn_right(c);
}
constexpr rt::FunctionEntry kPairFunctions[] = {{kLeftText, fn_left}, {kLeftText + 0x20, fn_left_leaf}, {kRightText, fn_right}};

struct Stopped {
    std::string message;
};
[[noreturn]] void stop(const char* message) { throw Stopped{message}; }

void test_pair(rt::Cpu& c) {
    // ---- at the lifter's placement
    const auto lifted = link_pair({Placed{kPair[0].address, kPair[0].bss}, Placed{kPair[1].address, kPair[1].bss}});
    if (!lifted[0] || !lifted[1]) return;
    std::map<uint32_t, uint8_t> left_ha, right_ha;
    left_ha[kLeftText] = 2, left_ha[kLeftText + 8] = 3, right_ha[kRightText] = 2;
    CHECK(lifted[0]->ha_relocations == left_ha && lifted[1]->ha_relocations == right_ha);
    CHECK(lifted[0]->open.empty() && lifted[1]->open.empty() && lifted[0]->end == kPairEnd && lifted[1]->id == 22);
    CHECK(read_be32(lifted[0]->file.data() + kPairText + 0x10) == (0x48000001u | (kRightText - (kLeftText + 0x10))));

    // ---- the lifted code: functions apart, each delta its module's, and the tests before leaving it
    auto dol = Dol::parse(dol_bytes());
    CHECK(dol && dol->add_analysis_sections(lifted[0]->sections, lifted[0]->file) && dol->add_analysis_sections(lifted[1]->sections, lifted[1]->file));
    if (!dol) return;
    Cfg cfg(*dol);
    const uint32_t entries[] = {lifted[0]->entries[0], lifted[1]->entries[0]};
    cfg.run(entries);
    CHECK(cfg.functions().contains(kLeftText) && cfg.functions().contains(kLeftText + 0x20) && cfg.functions().contains(kRightText));
    if (!cfg.functions().contains(kLeftText) || !cfg.functions().contains(kRightText)) return;
    const auto lift_in = [&](uint32_t start, unsigned number, bool other_lifted) {
        LiftInput in = lift_input(cfg, cfg.functions().at(start));
        in.relocatable = true, in.module = number;
        in.rel_ha = [&, number](uint32_t pc) {
            const auto& ha = lifted[number]->ha_relocations;
            const auto it = ha.find(pc);
            return it == ha.end() ? -1 : int{it->second};
        };
        in.cross_module = [number, other_lifted](uint32_t to) -> LiftInput::CrossModule {
            const unsigned there = to >= kPair[1].address ? 1 : 0;
            if (to < kModuleBase || there == number) return {};
            return {static_cast<int>(there), other_lifted, std::string(kPair[there].path)};
        };
        return lift(in);
    };
    const Lifted left = lift_in(kLeftText, 0, true), right = lift_in(kRightText, 1, true), closed = lift_in(kLeftText, 0, false);
    CHECK(left.ok && right.ok && closed.ok);
    CHECK(left.code.contains("g_rel_delta[2]") && left.code.contains("g_rel_delta[3]") && !left.code.contains("g_rel_delta[0]"));
    const size_t test = left.code.find("if (!::qilin::rt::g_rel_linked[1])"), went = left.code.find(std::format("fn_{:08X}(c);", kRightText));
    CHECK(test != std::string::npos && went != std::string::npos && test < went && left.code.contains("call into right.rel, which isn't linked"));
    CHECK(right.code.contains("if (!::qilin::rt::g_rel_linked[0])") && right.code.contains(std::format("fn_{:08X}(c); return;", kLeftText + 0x20)));
    CHECK(closed.code.contains("call into right.rel, which isn't lifted") && !closed.code.contains(std::format("fn_{:08X}(c)", kRightText)));
    if (failures) std::println(stderr, "{}{}{}", left.code, right.code, closed.code);

    // ---- linked by the game at two places in turn, and called
    rt::on_fatal(stop);
    const auto stops = [&](uint32_t address, const char* says) {
        try {
            rt::call(c, address);
        } catch (const Stopped& s) {
            if (s.message.contains(says)) return true;
            std::println(stderr, "stopped with: {}", s.message);
        }
        return false;
    };
    const auto place = [&](unsigned n, const Placed& p) {
        rt::link_module(n, {kPair[n].path.data(), kPairEnd, kPair[n].address, kPair[n].bss, p.address, p.bss});
    };
    const Placed left_at{0x80700000u, 0x80710000u}, rights[] = {{0x80720008u, 0x80730010u}, {0x80500008u, 0x80510000u}};
    place(0, left_at);
    CHECK(stops(left_at.address + kPairText, "call into right.rel, which isn't linked"));
    const auto alone = link_pair({left_at, std::nullopt});  // the other isn't linked: its words stay open
    const std::set<uint32_t> open{kPairText, kPairText + 4, kPairText + 8, kPairText + 0xC, kPairText + 0x10, kPairData + 4};
    CHECK(alone[0] && alone[0]->open == open && alone[0]->ha_relocations.empty());
    for (const Placed& right_at : rights) {
        const auto actual = link_pair({left_at, right_at});
        if (!actual[0] || !actual[1]) return;
        place(1, right_at);
        c.r[6] = 0;
        rt::call(c, left_at.address + kPairText);
        CHECK(c.r[6] == 21);
        const auto formed = [&](const RelImage& image, uint32_t at) {
            return ((read_be32(image.file.data() + at) & 0xFFFFu) << 16) + sext16(read_be32(image.file.data() + at + 4));
        };
        CHECK(g_formed[0] == right_at.address + kPairData + 4 && g_formed[0] == formed(*actual[0], kPairText));
        CHECK(g_formed[1] == right_at.bss + 8 && g_formed[1] == formed(*actual[0], kPairText + 8));
        CHECK(g_formed[2] == right_at.address + kPairData && g_formed[2] == formed(*actual[1], kPairText));
        c.r[6] = 0;
        rt::call(c, read_be32(actual[0]->file.data() + kPairData + 4));  // the pointers the game's link left in each other's data
        CHECK(c.r[6] == 21);
        c.r[6] = 0;
        rt::call(c, read_be32(actual[1]->file.data() + kPairData));
        CHECK(c.r[6] == 21);
        CHECK(rt::function_containing(right_at.address + kPairText + 4) == right_at.address + kPairText);
        CHECK(stops(right_at.address + kPairText + 4, "in right.rel"));
        CHECK(stops(kRightText, "an address the lifter gave"));
        rt::unlink_module(1);
        CHECK(stops(right_at.address + kPairText, "until the game unlinked it: a stale pointer"));
        // As on the console, its code still runs while nothing has been written over it.
        rt::set_stale_code_check([](unsigned n) { return n == 1; });
        rt::call(c, right_at.address + kPairText);
        rt::set_stale_code_check([](unsigned) { return false; });
        CHECK(stops(right_at.address + kPairText, "until the game unlinked it: a stale pointer"));
        rt::set_stale_code_check(nullptr);
        CHECK(stops(left_at.address + kPairText, "call into right.rel, which isn't linked"));
    }
    // The left module where the right one was; then faults of the game's own.
    rt::unlink_module(0);
    place(0, rights[1]);
    c.r[6] = 0;
    rt::call(c, rights[1].address + kPairText + 0x20);
    CHECK(c.r[6] == 21);
    const auto refuses = [&](unsigned n, const Placed& p, const char* says) {
        try {
            place(n, p);
        } catch (const Stopped& s) {
            return s.message.contains(says);
        }
        return false;
    };
    CHECK(refuses(1, rights[1], "over left.rel, which is still linked"));
    CHECK(refuses(0, rights[0], "while it is still linked"));
    rt::unlink_module(0);
    rt::on_fatal(nullptr);
}

// A loader made up here: it opens "made/module.bin", reads it to 80400000, flips some bits of every
// byte and hands the result to OSLinkFixed. Nothing of it is any game's.
constexpr uint32_t kOpen = 0x80003110u, kRead = 0x80003120u, kClose = 0x80003130u, kLink = 0x80003140u, kTick = 0x80003150u, kName = 0x80003180u;
constexpr std::string_view kMadePath = "made/module.bin";
constexpr uint8_t kFlip = 0x5A;
std::vector<uint8_t> loader_bytes() {
    std::vector<uint32_t> text;
    const auto li32 = [&](uint32_t reg, uint32_t value) {
        text.push_back(0x3C000000u | reg << 21 | value >> 16);                  // lis
        text.push_back(0x60000000u | reg << 21 | reg << 16 | (value & 0xFFFFu));  // ori
    };
    const auto call = [&](uint32_t to) { li32(12, to), text.push_back(0x7D8903A6u), text.push_back(0x4E800421u); };  // mtctr r12; bctrl
    li32(31, 0x80400000u);
    li32(3, kName), li32(4, 0x80500000u), call(kOpen);
    li32(3, 0x80500000u), text.push_back(0x7FE4FB78u);  // mr r4,r31
    text.push_back(0x80A30034u), text.push_back(0x38C00000u), call(kRead);  // lwz r5,0x34(r3); li r6,0
    li32(3, 0x80500000u), text.push_back(0x80A30034u), text.push_back(0x7CA903A6u);  // lwz r5,0x34(r3); mtctr r5
    text.push_back(0x389FFFFFu);                               // addi r4,r31,-1
    text.push_back(0x8C040001u);                               // lbzu r0,1(r4)
    text.push_back(0x68000000u | kFlip);                       // xori r0,r0,kFlip
    text.push_back(0x98040000u), text.push_back(0x4200FFF4u);  // stb r0,0(r4); bdnz to the lbzu
    text.push_back(0x7FE3FB78u), text.push_back(0x38800000u), call(kLink);  // mr r3,r31; li r4,0
    std::vector<uint8_t> b(kText + 4 * text.size(), 0);
    put_be32(b, 0x00, 9);
    put_be32(b, 0x0C, 2);
    put_be32(b, 0x10, 0x4C);
    put_be32(b, 0x1C, 3);
    b[0x30] = 1;  // prolog at text+0
    put_be32(b, 0x40, 32), put_be32(b, 0x44, 32);
    put_be32(b, 0x4C + 8, kText | 1), put_be32(b, 0x4C + 12, static_cast<uint32_t>(4 * text.size()));
    for (size_t i = 0; i < text.size(); ++i) put_be32(b, kText + 4 * i, text[i]);
    return b;
}

void test_loader() {
    std::vector<uint8_t> program = dol_bytes();
    for (size_t i = 0; i < kMadePath.size(); ++i) program[0x100 + (kName - kDolEntry) + i] = static_cast<uint8_t>(kMadePath[i]);
    program[0x100 + (kName - kDolEntry) + kMadePath.size()] = 0;
    const auto dol = Dol::parse(program);
    CHECK(dol.has_value());
    if (!dol) return;
    const Place places[] = {{"DVDOpen", kOpen, true},           {"game_ReadFile", kRead, true},      {"DVDClose", kClose, true},
                            {"OSLinkFixed", kLink, true},       {"OSGetTick", kTick, true},          {"_stack_addr", 0x80010000u, false},
                            {"__OSArenaLo", 0x80006000u, false}, {"__OSArenaHi", 0x80006004u, false}, {"__ArenaLo", 0x80020000u, false},
                            {"_SDA_BASE_", 0x80008000u, false}, {"_SDA2_BASE_", 0x80009000u, false}};
    Build build = pinned_build();
    build.places = places;
    const std::vector<uint8_t> loader = loader_bytes(), module = rel_bytes();
    std::vector<uint8_t> file = module;
    for (uint8_t& b : file) b ^= kFlip;

    const auto made = run_module_loader(*dol, build, loader, kMadePath, file);
    if (!made) std::println(stderr, "{}", made.error());
    CHECK(made && *made == module);
    // Its size, with anything after it in memory.
    std::vector<uint8_t> longer = module;
    longer.resize(longer.size() + 100, 0xEE);
    CHECK(rel_extent(longer) == static_cast<uint32_t>(module.size()));

    const auto refused = [&](const std::vector<uint8_t>& code, const std::vector<uint8_t>& bytes, std::string_view path, const Build& with, std::string_view says) {
        const auto got = run_module_loader(*dol, with, code, path, bytes);
        const bool as_said = !got && got.error().starts_with(path) && got.error().contains(says);
        if (!as_said) std::println(stderr, "wanted \"{}\": {}", says, got ? "made" : got.error());
        CHECK(as_said);
    };
    const auto with_word = [&](size_t at, uint32_t word) {
        std::vector<uint8_t> b = loader;
        put_be32(b, kText + at, word);
        return b;
    };
    refused(loader, module, kMadePath, build, "isn't a REL");                                         // a file the loader isn't for
    refused(loader, std::vector<uint8_t>(file.begin(), file.begin() + 0x160), kMadePath, build, "isn't a REL");  // cut short
    refused(loader, file, "made/other.bin", build, "asked for another file");
    refused(with_word(0, 0x4E800020u), file, kMadePath, build, "returned without linking");           // blr
    refused(with_word(0, 0x3FE04040u), file, kMadePath, build, "which can't be");                     // reads to 40400000
    refused(with_word(8, 0x80600000u), file, kMadePath, build, "outside memory");                     // lwz r3,0(0)
    refused(with_word(8, 0x00000000u), file, kMadePath, build, "can't be run here");
    refused(std::vector<uint8_t>(16, 0), file, kMadePath, build, "can't be linked");
    Build without = build;
    without.places = std::span(places).subspan(1);
    refused(loader, file, kMadePath, without, "the build's description lacks");
}

}  // namespace

int main() {
    const std::vector<uint8_t> rel = rel_bytes();
    const auto lifted = RelImage::link(rel, kLifted, kLiftedBss);
    const auto actual = RelImage::link(rel, kActual, kActualBss);
    CHECK(lifted && actual);
    if (!lifted || !actual) {
        std::println(stderr, "the synthetic module doesn't link: {}", lifted ? actual.error() : lifted.error());
        return 1;
    }
    const uint32_t text = kLifted + kText;

    // ---- the addis instructions recorded: those reaching into the module (0) and its BSS (1)
    std::map<uint32_t, uint8_t> want;
    want[text] = 0, want[text + 0x08] = 1, want[text + 0x30] = 1;
    CHECK(lifted->ha_relocations == want);
    CHECK(lifted->bss_section == 3 && lifted->entries[0] == text && lifted->entries[1] == text + 0x30);
    CHECK(read_be32(lifted->file.data() + kText) == 0x3C608011u);      // lis r3,0x8011 (data+4 is 0x80108044)
    CHECK(read_be32(lifted->file.data() + kText + 4) == 0x38638044u);  // addi r3,r3,-0x7FBC
    CHECK(read_be32(lifted->file.data() + kText + 0x10) == 0x3CA08000u && read_be32(lifted->file.data() + kText + 0x14) == 0x38A55678u);

    // ---- what the lifted code forms, plus the deltas, is what the module linked elsewhere holds
    const auto formed = [](const RelImage& image, uint32_t offset, uint32_t add) {
        const uint32_t high = read_be32(image.file.data() + kText + offset) & 0xFFFFu, low = read_be32(image.file.data() + kText + offset + 4);
        return (high << 16) + add + sext16(low);
    };
    for (const uint32_t offset : {0x00u, 0x08u, 0x10u, 0x30u}) {
        const auto it = lifted->ha_relocations.find(text + offset);
        const uint32_t add = it == lifted->ha_relocations.end() ? 0 : kDelta[it->second];
        CHECK(formed(*lifted, offset, add) == formed(*actual, offset, 0));
    }
    CHECK(formed(*actual, 0x00, 0) == kActual + kData + 4 && formed(*actual, 0x08, 0) == kActualBss + 0x10 &&
          formed(*actual, 0x10, 0) == kDolData && formed(*actual, 0x30, 0) == kActualBss + 0x3C);
    CHECK(read_be32(actual->file.data() + kData) == kActual + kText + 0x30);  // the data's pointer, as the game links it

    // ---- the lifted code: the delta at each recorded addis and nowhere else
    auto dol = Dol::parse(dol_bytes());
    CHECK(dol.has_value());
    if (!dol) return 1;
    CHECK(dol->add_analysis_sections(lifted->sections, lifted->file).has_value());
    Cfg cfg(*dol);
    cfg.run(lifted->entries);
    const auto rel_ha = [&](uint32_t pc) {
        const auto it = lifted->ha_relocations.find(pc);
        return it == lifted->ha_relocations.end() ? -1 : int{it->second};
    };
    const auto lift_at = [&](uint32_t start, std::function<int(uint32_t)> ha) {
        LiftInput in = lift_input(cfg, cfg.functions().at(start));
        in.rel_ha = std::move(ha);
        return lift(in);
    };
    CHECK(cfg.functions().contains(text) && cfg.functions().contains(text + 0x30) && cfg.functions().contains(kDolEntry));
    if (!cfg.functions().contains(text) || !cfg.functions().contains(text + 0x30)) return 1;
    const Lifted first = lift_at(text, rel_ha), second = lift_at(text + 0x30, rel_ha);
    CHECK(first.ok && second.ok);
    const auto count = [](const std::string& s, const std::string& what) {
        size_t n = 0;
        for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) ++n;
        return n;
    };
    CHECK(first.code.contains(std::format(" = 0u + {}u + ::qilin::rt::g_rel_delta[0];", 0x80110000u)));
    CHECK(first.code.contains(std::format(" = 0u + {}u + ::qilin::rt::g_rel_delta[1];", 0x80210000u)));
    CHECK(count(first.code, "g_rel_delta") == 2 && count(second.code, "g_rel_delta[1]") == 1 && count(second.code, "g_rel_delta") == 1);
    CHECK(first.code.contains(std::format("fn_{:08X}(c);", text + 0x30)) && first.code.contains(std::format("fn_{:08X}(c);", kDolEntry)));
    const Lifted plain = lift_at(text, {});
    CHECK(plain.ok && !plain.code.contains("g_rel_delta"));  // a DOL's own code: no relocations, no deltas
    // A high-half relocation on anything but addis is a mistake the lifted code stops on.
    const Lifted wrong = lift_at(text, [&](uint32_t pc) { return pc == text + 4 ? 0 : rel_ha(pc); });
    CHECK(wrong.ok && wrong.code.contains("a REL high-half relocation on an instruction other than addis"));
    if (failures) std::println(stderr, "{}", first.code);

    // ---- calls into the module where the game linked it reach the functions lifted for the other placement
    const rt::FunctionEntry functions[] = {{kDolEntry, fn_first}, {text, fn_first}, {text + 0x30, fn_second}};
    std::vector<rt::FunctionEntry> program(std::begin(functions), std::end(functions));
    program.insert(program.end(), std::begin(kPairFunctions), std::end(kPairFunctions));
    rt::init({program, {}});
    rt::Cpu c = rt::new_cpu();
    const auto size = static_cast<uint32_t>(rel.size());
    rt::link_module(0, {"first.rel", size, kLifted, kLiftedBss, kActual, kActualBss});
    CHECK(rt::g_rel_delta[0] == kDelta[0] && rt::g_rel_delta[1] == kDelta[1] && rt::g_rel_linked[0]);
    const auto call = [&](uint32_t address) {
        c.r[3] = 0;
        rt::call(c, address);
        return c.r[3];
    };
    CHECK(call(kActual + kText) == 1 && call(kActual + kText + 0x30) == 2);
    CHECK(call(read_be32(actual->file.data() + kData)) == 2);  // through the module's own pointer, as linked
    CHECK(call(kActual + kText + 0x30) == 2);                  // again: from the call cache
    CHECK(call(text + 0x30) == 2 && call(kDolEntry) == 1);     // the lifted addresses, and the DOL, as ever
    // Unlinked and linked again elsewhere: the old placement's cached calls are gone.
    constexpr uint32_t kAgain = 0x80500000u;
    rt::unlink_module(0);
    rt::link_module(0, {"first.rel", size, kLifted, kLiftedBss, kAgain, kActualBss});
    CHECK(call(kAgain + kText + 0x30) == 2 && call(kAgain + kText) == 1);
    rt::unlink_module(0);
    CHECK(!rt::g_rel_linked[0] && call(text) == 1);

    test_jump_table();
    test_rejections();
    test_pair(c);
    test_loader();

    if (failures) {
        std::println(stderr, "{} check(s) failed", failures);
        return 1;
    }
    std::println("all tests passed");
    return 0;
}
