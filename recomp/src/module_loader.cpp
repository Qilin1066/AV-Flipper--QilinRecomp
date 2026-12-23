#include "module_loader.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <memory>

#include "decoder.hpp"
#include "ref.hpp"
#include "rel.hpp"

namespace qilin {
namespace {

// Where the loader goes, and the arena's end under it: main.dol, too, loads it above what is left
// of the arena. (The loader takes its buffers from both ends of the arena.)
constexpr uint32_t kLoaderAt = 0x81780000u, kArenaEnd = kLoaderAt;
constexpr uint32_t kMem1End = kMem1Base + kMem1Size;
// Far more than F-Zero GX's module 1 needs: a loader still running after these is stuck.
constexpr uint64_t kMostInstructions = 2'000'000'000u;
constexpr uint32_t kFileLength = 0x34;  // DVDFileInfo's length

// The console's memory, and its instructions as decoded once.
class Machine {
public:
    Machine() : memory_(kMem1Size), pages_(kMem1Size >> kPageBits) {
        state.mem = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(memory_.data()) - kMem1Base);  // (indexed by guest address)
        state.lo = kMem1Base, state.hi = kMem1End;
    }
    bool holds(uint32_t address, uint64_t size) const { return address >= kMem1Base && address <= kMem1End && size <= kMem1End - address; }
    std::span<uint8_t> at(uint32_t address, uint64_t size) { return std::span(memory_).subspan(address - kMem1Base, static_cast<size_t>(size)); }
    uint32_t word(uint32_t address) { return read_be32(at(address, 4).data()); }
    void put(uint32_t address, uint32_t value) {
        const auto to = at(address, 4);
        for (unsigned i = 0; i < 4; ++i) to[i] = static_cast<uint8_t>(value >> (24 - 8 * i));
    }
    const ppc::Insn& insn(uint32_t pc) {
        auto& page = pages_[(pc - kMem1Base) >> kPageBits];
        if (!page) page = std::make_unique<Page>();
        ppc::Insn& in = (*page)[(pc >> 2) & (kPageInsns - 1)];
        if (const uint32_t now = word(pc); in.word != now || !in.valid()) in = ppc::decode(now);
        return in;
    }

    ref::State state;

private:
    static constexpr unsigned kPageBits = 12, kPageInsns = 1u << (kPageBits - 2);
    using Page = std::array<ppc::Insn, kPageInsns>;
    std::vector<uint8_t> memory_;
    std::vector<std::unique_ptr<Page>> pages_;
};

}  // namespace

std::expected<std::vector<uint8_t>, std::string> run_module_loader(const Dol& dol, const Build& build, std::span<const uint8_t> loader,
                                                                   std::string_view path, std::span<const uint8_t> file) {
    const auto fail = [&](const std::string& why) { return std::unexpected(std::format("{}: the game's own loader for it {}", path, why)); };
    struct {
        uint32_t tick, open, read, close, link;
    } const calls{build.address("OSGetTick"), build.address("DVDOpen"), build.address("game_ReadFile"), build.address("DVDClose"),
                  build.address("OSLinkFixed")};
    const uint32_t stack = build.address("_stack_addr"), arena_lo = build.address("__OSArenaLo"), arena_hi = build.address("__OSArenaHi"),
                   arena = build.address("__ArenaLo"), sda = build.address("_SDA_BASE_"), sda2 = build.address("_SDA2_BASE_");
    if (!calls.tick || !calls.open || !calls.read || !calls.close || !calls.link || !stack || !arena_lo || !arena_hi || !arena || !sda || !sda2)
        return fail("can't be run: the build's description lacks a function or a datum it needs");

    Machine m;
    if (!m.holds(dol.base(), dol.image().size())) return fail("can't be run: main.dol isn't in the console's memory");
    std::ranges::copy(dol.image(), m.at(dol.base(), dol.image().size()).begin());
    const auto linked = RelImage::link(loader, kLoaderAt, 0);
    if (!linked) return fail("can't be linked: " + linked.error());
    if (!linked->entries[0]) return fail("has no prolog");
    if (!m.holds(kLoaderAt, linked->file.size())) return fail("is too big");
    std::ranges::copy(linked->file, m.at(kLoaderAt, linked->file.size()).begin());
    if (!m.holds(arena_lo, 4) || !m.holds(arena_hi, 4)) return fail("can't be run: the arena's bounds aren't in the console's memory");
    m.put(arena_lo, arena), m.put(arena_hi, kArenaEnd);

    ref::State& s = m.state;
    s.gpr[1] = stack, s.gpr[2] = sda2, s.gpr[13] = sda;
    uint32_t pc = linked->entries[0];
    bool open = false;
    for (uint64_t n = 0; n < kMostInstructions; ++n) {
        if ((pc & 3u) || !m.holds(pc, 4)) return fail(pc ? std::format("ran off to {:08X}", pc) : std::string("returned without linking a module"));
        if (pc == calls.link) {
            const uint32_t module = s.gpr[3];
            if (!m.holds(module, 4)) return fail(std::format("linked a module at {:08X}, outside memory", module));
            const auto made = m.at(module, kMem1End - module);
            const auto size = rel_extent(made);
            if (!size) return fail("made something that isn't a REL: " + size.error());
            return std::vector<uint8_t>(made.begin(), made.begin() + *size);
        }
        if (pc == calls.tick || pc == calls.open || pc == calls.read || pc == calls.close) {
            const uint32_t info = s.gpr[3];
            uint32_t result = 0;
            if (pc == calls.open) {
                std::string asked;
                for (uint32_t a = info; m.holds(a, 1) && m.at(a, 1)[0] && asked.size() < 256; ++a) asked += static_cast<char>(m.at(a, 1)[0]);
                const std::string_view name = asked.starts_with('/') ? std::string_view(asked).substr(1) : std::string_view(asked);
                // (The name isn't repeated: it may be anything.)
                if (name != path) return fail("asked for another file");
                if (!m.holds(s.gpr[4], kFileLength + 4)) return fail("opened the file outside memory");
                m.put(s.gpr[4] + kFileLength, static_cast<uint32_t>(file.size()));
                open = true, result = 1;
            } else if (pc == calls.read) {  // (info, address, length, offset)
                const uint32_t to = s.gpr[4], length = s.gpr[5], offset = s.gpr[6];
                if (!open) return fail("read the file before it opened it");
                if (!m.holds(to, length) || offset > file.size())
                    return fail(std::format("read {} bytes from {} on to {:08X}, which can't be", length, offset, to));
                const auto from = file.subspan(offset, std::min<size_t>(length, file.size() - offset));
                std::ranges::copy(from, m.at(to, length).begin());
                result = length;
            } else if (pc == calls.close) {
                result = 1;
            }
            s.gpr[3] = result;
            pc = s.lr & ~3u;
            continue;
        }
        const ppc::Insn& in = m.insn(pc);
        switch (in.op) {
        case ppc::Op::b: {
            const uint32_t to = in.branch_target(pc);
            if (in.lk()) s.lr = pc + 4;
            pc = to;
            break;
        }
        case ppc::Op::bc: {
            const bool taken = ref::branch_taken(s, in.rd(), in.ra());
            const uint32_t to = taken ? in.branch_target(pc) : pc + 4;
            if (in.lk()) s.lr = pc + 4;
            pc = to;
            break;
        }
        case ppc::Op::bclr:
        case ppc::Op::bcctr: {
            const uint32_t target = (in.op == ppc::Op::bclr ? s.lr : s.ctr) & ~3u;
            const uint32_t to = ref::branch_taken(s, in.rd(), in.ra()) ? target : pc + 4;
            if (in.lk()) s.lr = pc + 4;
            pc = to;
            break;
        }
        default:
            if (!ref::step(s, in, pc) || s.trapped) return fail(std::format("has an instruction at {:08X} that can't be run here", pc));
            if (s.fault) return fail(std::format("reached {:08X}, outside memory, at {:08X}", s.fault_at, pc));
            pc += 4;
        }
    }
    return fail("didn't finish");
}

}  // namespace qilin
