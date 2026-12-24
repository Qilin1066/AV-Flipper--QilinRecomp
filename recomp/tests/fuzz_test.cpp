// The programs on a disc, main.dol and the .rel modules, damaged and made up (fuzz.hpp): read, placed
// and linked, or refused in words. No game files: the two they all come from are made here.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <optional>
#include <string>

#include "dol.hpp"
#include "fuzz.hpp"
#include "rel.hpp"

using namespace qilin;
using fuzz::Bytes;

namespace {

int failures = 0;
void check(bool ok, const char* what, const std::string& detail = {}) {
    if (ok) return;
    ++failures;
    std::fprintf(stderr, "FAIL: %s%s%s\n", what, detail.empty() ? "" : ": ", detail.c_str());
}
void put(Bytes& b, size_t at, uint32_t v) {
    for (size_t i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
}

// One text and one data section, and a BSS past them.
Bytes make_dol() {
    Bytes b(0x180, 0);
    put(b, 0x00, 0x100), put(b, 0x48, 0x80003100), put(b, 0x90, 0x40);
    put(b, 0x1C, 0x140), put(b, 0x64, 0x80004000), put(b, 0xAC, 0x40);
    put(b, 0xD8, 0x80005000), put(b, 0xDC, 0x100), put(b, 0xE0, 0x80003100);
    for (size_t i = 0x100; i < 0x140; i += 4) put(b, i, 0x4E800020);
    return b;
}

// Module 7: text, data and BSS; relocations of its own, main.dol's and module 9's.
Bytes make_rel() {
    Bytes b(0x160, 0);
    put(b, 0x00, 7), put(b, 0x0C, 4), put(b, 0x10, 0x4C), put(b, 0x1C, 3), put(b, 0x20, 0x40);
    put(b, 0x28, 0xD0), put(b, 0x2C, 24);
    b[0x30] = 1, b[0x33] = 3;
    put(b, 0x40, 32), put(b, 0x44, 32);
    put(b, 0x54, 0x80 | 1), put(b, 0x58, 0x20), put(b, 0x5C, 0xA0), put(b, 0x60, 0x20), put(b, 0x68, 0x40);
    const uint32_t text[] = {0x3C600000, 0x38630000, 0x3C800000, 0x38840000, 0x48000001, 0x4E800020, 0x60000000, 0x60000000};
    for (size_t i = 0; i < 8; ++i) put(b, 0x80 + 4 * i, text[i]);
    put(b, 0xD0, 7), put(b, 0xD4, 0xE8), put(b, 0xD8, 0), put(b, 0xDC, 0x118), put(b, 0xE0, 9), put(b, 0xE4, 0x138);
    size_t at = 0xE8;
    const auto record = [&](uint32_t delta, uint32_t type, uint32_t section, uint32_t addend) {
        put(b, at, delta << 16 | type << 8 | section), put(b, at + 4, addend);
        at += 8;
    };
    record(0, 202, 1, 0), record(2, 6, 2, 4), record(4, 4, 2, 4), record(4, 6, 3, 8), record(4, 4, 3, 8), record(0, 203, 0, 0);
    record(0, 202, 1, 0), record(0x10, 10, 0, 0x80003100), record(0, 203, 0, 0);
    at = 0x138;
    record(0, 202, 2, 0), record(8, 1, 1, 0x10), record(0, 203, 0, 0);
    return b;
}

}  // namespace

int main() {
    fuzz::Random random(0x50524F47);
    const Bytes dol = make_dol(), rel = make_rel();
    check(Dol::parse(dol).has_value(), "the main.dol they are all made from reads");
    int read = 0;
    for (int i = 0; i < 2000; ++i) {
        const auto parsed = Dol::parse(fuzz::altered(dol, 0x100, random));
        check(parsed || !parsed.error().empty(), "a refusal says why");
        if (!parsed) continue;
        ++read;
        for (const DolSection& s : parsed->sections) check(parsed->mapped(s.address, s.size), "a section lies in the image");
        check(parsed->text_section_at(parsed->entry) != nullptr, "the entry point is code");
    }
    std::printf("main.dol: %d of 2000 altered ones read\n", read);

    const RelResolver others = [](uint32_t module, unsigned, uint32_t offset) -> std::expected<std::optional<RelTarget>, std::string> {
        if (module != 9) return std::unexpected("no such module");
        if (offset % 32 == 0) return std::nullopt;
        return RelTarget{0x80400000u + offset % 0x10000, 2};
    };
    constexpr uint32_t kAt = 0x80100000, kBss = 0x80200000;
    {
        const auto linked = RelImage::link(rel, kAt, kBss, 0, others);
        check(linked.has_value(), "the module they are all made from links", linked ? "" : linked.error());
        check(rel_extent(rel) == static_cast<uint32_t>(0x150), "and is as long as it says");
    }
    read = 0;
    for (int i = 0; i < 4000; ++i) {
        const Bytes b = fuzz::altered(rel, 0x70, random);
        const auto extent = rel_extent(b);
        check(extent ? *extent <= b.size() : !extent.error().empty(), "a module's length lies within its bytes, or a refusal says why");
        const auto linked = RelImage::link(b, kAt, kBss, 0, others);
        check(linked || !linked.error().empty(), "a refusal says why");
        read += linked.has_value();
    }
    std::printf("modules: %d of 4000 altered ones link\n", read);

    // Two hundred thousand imports, all of one long stream: hours, walked each by itself.
    Bytes many = rel;
    constexpr uint32_t kImports = 200'000, kTable = 0x160, kStream = kTable + 8 * kImports;
    many.resize(kStream + 8 * size_t{kImports} + 8, 0);
    put(many, 0x28, kTable), put(many, 0x2C, 8 * kImports);
    for (uint32_t i = 0; i < kImports; ++i) put(many, kTable + 8 * i, i), put(many, kTable + 8 * i + 4, kStream);
    many[many.size() - 6] = 203;
    const auto extent = rel_extent(many);
    check(!extent && extent.error().find("overlap") != std::string::npos, "a table of imports that share a stream is refused");

    check(fuzz::memory_stayed_under(400), "no program made it take gigabytes");
    std::printf("%s\n", failures ? "FAILED" : "program fuzz test: all passed");
    return failures ? 1 : 0;
}
