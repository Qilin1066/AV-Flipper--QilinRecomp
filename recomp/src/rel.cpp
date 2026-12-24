#include "rel.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <set>
#include <string>

namespace qilin {
namespace {
constexpr uint8_t addr32 = 1, addr16_lo = 4, addr16_ha = 6, rel24 = 10;
constexpr uint8_t nop = 201, change_section = 202, end_stream = 203;

bool fits(uint64_t offset, uint64_t bytes, uint64_t size) {
    return offset <= size && bytes <= size - offset;
}

// In the console's memory, or in the range the lifter places modules in.
bool placeable(uint32_t address, uint32_t size) {
    return (address >= kMem1Base && fits(address - kMem1Base, size, kMem1Size)) ||
           (address >= kModuleBase && fits(address - kModuleBase, size, kModuleLimit - kModuleBase));
}

constexpr uint32_t header_size(uint32_t version) { return version == 1 ? 0x40 : version == 2 ? 0x48 : 0x4C; }

// A refusal's text: printf's formats, every number as unsigned long long (%llu, %llX). Not
// std::format: libc++ for iOS before 16.3 (the iPad kit's 16.0) has no floating-point to_chars,
// which its <format> needs.
template <typename... Numbers>
std::string say(const char* format, Numbers... numbers) {
    char text[256];
    std::snprintf(text, sizeof text, format, static_cast<unsigned long long>(numbers)...);
    return text;
}

void put_be(uint8_t* out, uint32_t value, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) out[i] = static_cast<uint8_t>(value >> (8 * (bytes - i - 1)));
}
} // namespace

std::expected<uint32_t, std::string> rel_extent(std::span<const uint8_t> bytes) {
    if (bytes.size() < header_size(3)) return std::unexpected("REL header or file size is invalid");
    const auto word = [&](std::size_t offset) { return read_be32(bytes.data() + offset); };
    const auto version = word(0x1C), section_count = word(0x0C), section_table = word(0x10), imports = word(0x28), imports_size = word(0x2C);
    if (version < 1 || version > 3 || !word(0) || !section_count || section_count > 256)
        return std::unexpected("unsupported REL version, module ID, or section count");
    if (!fits(section_table, section_count * 8, bytes.size()) || imports_size % 8 || !fits(imports, imports_size, bytes.size()))
        return std::unexpected("REL section or import table is outside the file");
    uint32_t end = std::max({header_size(version), section_table + section_count * 8, imports + imports_size});
    for (uint32_t s = section_table; s < section_table + section_count * 8; s += 8) {
        const uint32_t offset = word(s) & ~3u, size = word(s + 4);
        if (!offset) continue;
        if (!fits(offset, size, bytes.size())) return std::unexpected(say("REL section %llu is outside the file", (s - section_table) / 8));
        end = std::max(end, offset + size);
    }
    // The streams lie apart, so they come to no more than the file: a table with more to walk (damaged,
    // many imports naming one stream) took minutes.
    std::size_t left = bytes.size() / 8;
    for (uint32_t i = imports; i < imports + imports_size; i += 8) {
        std::size_t r = word(i + 4);
        for (; fits(r, 8, bytes.size()) && bytes[r + 2] != end_stream; r += 8)
            if (!left--) return std::unexpected(say("REL relocation streams overlap (module %llu)", word(i)));
        if (!fits(r, 8, bytes.size())) return std::unexpected(say("REL relocation stream is missing its end marker (module %llu)", word(i)));
        end = std::max(end, static_cast<uint32_t>(r + 8));
    }
    return end;
}

std::expected<RelImage, std::string> RelImage::place(std::span<const uint8_t> bytes, uint32_t address, uint32_t bss) {
    if (bytes.size() < header_size(3) || bytes.size() > kMem1Size)
        return std::unexpected("REL header or file size is invalid");
    const auto word = [&](std::size_t offset) { return read_be32(bytes.data() + offset); };
    const auto id = word(0), version = word(0x1C), section_count = word(0x0C), bss_size = word(0x20);
    const auto section_table = word(0x10), imports = word(0x28), imports_size = word(0x2C);
    if (version < 1 || version > 3 || !id || !section_count || section_count > 256)
        return std::unexpected("unsupported REL version, module ID, or section count");
    const uint32_t header = header_size(version);
    if ((section_table & 3u) || imports_size % 8 || section_table < header ||
        !fits(section_table, section_count * 8, bytes.size()) || !fits(imports, imports_size, bytes.size()))
        return std::unexpected("REL section or import table is outside the file");
    // (Version 1 says no alignment; words are what its code needs.)
    const auto alignment = version >= 2 ? word(0x40) : 4u, bss_alignment = version >= 2 ? word(0x44) : 4u;
    if (!std::has_single_bit(alignment) || address % alignment ||
        (bss_size && (!std::has_single_bit(bss_alignment) || bss % bss_alignment || !placeable(bss, bss_size))) ||
        !placeable(address, header))
        return std::unexpected("REL placement is misaligned or outside MEM1 (and the lifter's range for modules)");

    RelImage image;
    image.id = id;
    image.end = header;
    image.file.assign(bytes.begin(), bytes.end());
    image.sections.resize(section_count);
    bool found_bss = false;
    for (unsigned i = 0; i < section_count; ++i) {
        const auto descriptor = word(section_table + i * 8);
        const auto offset = descriptor & ~3u, size = word(section_table + i * 8 + 4);
        const bool text = descriptor & 1u;
        if (!size) continue;
        if ((descriptor & 2u) || (offset && (offset < header || !fits(offset, size, bytes.size()))) ||
            (text && (!offset || size % 4)))
            return std::unexpected(say("REL section %llu has invalid file bounds or alignment (offset 0x%llX, %llu bytes)", i, offset, size));
        if (!offset) {
            image.bss_section = static_cast<uint8_t>(i);
            if (found_bss || (bytes[0x33] && i != bytes[0x33]) || size != bss_size)
                return std::unexpected("unsupported REL BSS layout");
            found_bss = true;
        } else {
            image.end = std::max(image.end, offset + size);
        }
        DolSection section{text, i, offset, offset ? address + offset : bss, size};
        for (const auto& previous : std::span{image.sections}.first(i))
            if (previous.size && section.address < previous.end() && previous.address < section.end())
                return std::unexpected(say("REL sections overlap (section %llu at %08llX)", i, section.address));
        image.sections[i] = section;
    }
    if (bss_size && !found_bss) return std::unexpected("REL BSS section is missing");
    // (Past the last section are the relocations, which OSLinkFixed lets the BSS reuse.)
    if (!placeable(address, image.end)) return std::unexpected("REL placement is misaligned or outside MEM1 (and the lifter's range for modules)");
    if (bss_size && bss < uint64_t{address} + image.end && address < uint64_t{bss} + bss_size)
        return std::unexpected("REL BSS overlaps the loaded file");

    for (unsigned i = 0; i < image.entries.size(); ++i) {
        const auto index = bytes[0x30 + i];
        const auto offset = word(0x34 + i * 4);
        if (!index && !offset) continue;
        if (index >= section_count || !image.sections[index].text || offset % 4 || offset >= image.sections[index].size)
            return std::unexpected(say("REL entry point is outside an executable section (entry %llu: section %llu, offset 0x%llX)", i, index, offset));
        image.entries[i] = image.sections[index].address + offset;
    }
    return image;
}

std::expected<RelImage, std::string> RelImage::link(std::span<const uint8_t> bytes, uint32_t address, uint32_t bss, unsigned number,
                                                    const RelResolver& others) {
    auto placed = place(bytes, address, bss);
    if (!placed) return std::unexpected(placed.error());
    RelImage image = std::move(*placed);
    const auto word = [&](std::size_t offset) { return read_be32(bytes.data() + offset); };
    const auto id = image.id, section_count = word(0x0C), imports = word(0x28), imports_size = word(0x2C);

    std::set<uint32_t> seen_modules;
    for (uint32_t imp = imports; imp < imports + imports_size; imp += 8) {
        const auto module = word(imp);
        const bool foreign = module && module != id;
        if ((foreign && !others) || !seen_modules.insert(module).second)
            return std::unexpected(say("REL import module is missing or repeated (module %llu at file offset 0x%llX)", module, imp));
        const auto start = word(imp + 4);
        if (start < header_size(1))  // (at any byte: the imports and relocations follow the last section unaligned)
            return std::unexpected(say("REL relocation stream starts at an invalid offset (0x%llX)", start));
        const DolSection* patch_section = nullptr;
        uint64_t offset = 0;
        bool ended = false;
        for (std::size_t r = start; fits(r, 8, bytes.size()); r += 8) {
            const uint8_t type = bytes[r + 2], index = bytes[r + 3];
            // (Each refusal names the record, by its offset in the file.)
            const auto bad = [r](std::string_view why) { return std::unexpected(std::string(why) + say(" (relocation record at file offset 0x%llX)", r)); };
            if (type == end_stream) {
                ended = true;
                break;
            }
            if (type == change_section) {
                if (index >= section_count || !image.sections[index].offset)
                    return bad("REL relocation selects a section without file data");
                patch_section = &image.sections[index];
                offset = 0;
                continue;
            }
            if (!patch_section) return bad("REL relocation precedes its section");
            offset += (uint32_t{bytes[r]} << 8) | bytes[r + 1];
            if (type == nop || type == 0) continue;
            const unsigned width = type == addr16_lo || type == addr16_ha ? 2 : 4;
            if (!fits(offset, width, patch_section->size) || offset % width)
                return bad("REL relocation patch is outside or misaligned in its section");

            uint32_t target = word(r + 4);
            int slot = -1;  // the delta the target moves by, if it's in a module
            if (foreign) {
                const auto at = others(module, index, target);
                if (!at) return bad(at.error());
                if (!*at) {  // not linked now
                    image.open.insert((patch_section->offset + static_cast<uint32_t>(offset)) & ~3u);
                    continue;
                }
                target = (*at)->address, slot = (*at)->slot;
            } else if (module) {
                if (index >= section_count || !image.sections[index].size || target > image.sections[index].size)
                    return bad("REL relocation target is outside its section");
                target += image.sections[index].address;
                slot = static_cast<int>(2 * number + (image.sections[index].offset ? 0 : 1));
            }
            auto* out = image.file.data() + patch_section->offset + offset;
            switch (type) {
            case addr32: put_be(out, target, 4); break;
            case addr16_lo:
                // The low half is added to a register the high half's addis set. Alone (li), or
                // or-ed in, it would need the distance itself.
                if (slot >= 0 && patch_section->text) {
                    const auto insn = read_be32(image.file.data() + patch_section->offset + (offset & ~uint64_t{3}));
                    if (!(insn >> 16 & 31u) || insn >> 26 == 24)
                        return bad("REL low-half relocation into a module isn't added to a register");
                }
                put_be(out, target, 2);
                break;
            case addr16_ha:
                put_be(out, (target + 0x8000u) >> 16, 2);
                if (slot >= 0 && patch_section->text)
                    image.ha_relocations[(patch_section->address + static_cast<uint32_t>(offset)) & ~3u] = static_cast<uint8_t>(slot);
                break;
            case rel24: {
                const auto delta = int64_t{target} - (int64_t{patch_section->address} + static_cast<int64_t>(offset));
                const auto insn = read_be32(out);
                if (delta < -0x02000000 || delta > 0x01FFFFFC || delta % 4 || (insn & 0xFC000002u) != 0x48000000u)
                    return bad("REL24 relocation is out of range or does not target a relative branch");
                put_be(out, (insn & 0xFC000003u) | (static_cast<uint32_t>(delta) & 0x03FFFFFCu), 4);
                break;
            }
            default: return bad("unsupported REL relocation type " + std::to_string(type));
            }
        }
        if (!ended) return std::unexpected(say("REL relocation stream is missing its end marker (module %llu, from file offset 0x%llX)", module, start));
    }
    return image;
}

} // namespace qilin
