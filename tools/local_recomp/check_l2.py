"""Run a lifted, timed L2CR polling loop with the unified Gekko cache."""

from pathlib import Path

from check_msr import fixture_args, run_fixture


WORDS = (
    0x7CC802A6,  # mflr r6
    0x4800000D,  # bl poll_init
    0x7CC803A6,  # mtlr r6
    0x4E800020,  # blr
    0x38600000,  # poll_init: li r3,0
    0x60638000,  # ori r3,r3,0x8000 (ICE)
    0x4C00012C,  # isync
    0x7C70FBA6,  # mtspr 1008,r3
    0x38600000,  # li r3,0
    0x7C79FBA6,  # mtspr 1017,r3
    0x7C0004AC,  # sync
    0x3C600020,  # lis r3,0x0020 (L2I)
    0x7C79FBA6,  # mtspr 1017,r3
    0x7C0004AC,  # sync
    0x7C99FAA6,  # poll: mfspr r4,1017
    0x70850001,  # andi. r5,r4,1 (L2IP)
    0x4082FFF8,  # bne poll
    0x38600000,  # li r3,0
    0x7C79FBA6,  # mtspr 1017,r3
    0x7C0004AC,  # sync
    0x3C608000,  # lis r3,0x8000 (L2E)
    0x7C79FBA6,  # mtspr 1017,r3
    0x7C003FAC,  # icbi 0,r7 (same L1-I set as the next instruction)
    0x4E800020,  # blr
)

HARNESS = """\
#include "functions.hpp"
#include "qilin_data_cache.hpp"
#include "qilin_l2_cache.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <vector>

static_assert(QILIN_GENERATED_L2_CACHE == 1);

namespace {

constexpr std::uint32_t words[] = {@WORDS@};

struct Trap {
    std::uint32_t address;
    const char* message;
};

void trap(qilin::rt::Cpu&, std::uint32_t address, const char* message) {
    throw Trap{address, message};
}

const qilin::rt::CpuHooks hooks{.trap = trap};

struct Observed {
    qilin::rt::L2CacheHooks backend;
    std::uint64_t ticks = 0;
    unsigned line_fills = 0;
    unsigned word_reads = 0;
    unsigned control_reads = 0;
    bool busy = false;
};

bool verify_instruction_replacement() {
    qilin::rt::InstructionCache cache;
    unsigned fills = 0;
    const auto fill = [&](std::uint32_t) { ++fills; return true; };
    for (unsigned way = 0; way < 9; ++way) {
        if (!cache.fetch(way * 4096, fill)) return false;
    }
    // The ninth same-set fill replaces the least-recent tree path, initially way 0.
    if (!cache.fetch(0, fill) || fills != 10) return false;
    if (!cache.fetch(4096, fill) || fills != 10) return false;
    cache.invalidate_set(0);
    if (!cache.fetch(0, fill) || !cache.fetch(4096, fill) || fills != 12) return false;
    cache.invalidate_all();
    return cache.fetch(4096, fill) && fills == 13;
}

} // namespace

int main() {
    using namespace qilin;
    constexpr std::uint32_t guest_pc = 0x80003100u;
    if (!verify_instruction_replacement())
        return 1;
    std::vector<std::uint8_t> memory(24u * 1024u * 1024u);
    for (unsigned i = 0; i < std::size(words); ++i) {
        for (unsigned byte = 0; byte < 4; ++byte)
            memory[0x3100u + 4 * i + byte] = static_cast<std::uint8_t>(words[i] >> (24 - 8 * byte));
    }
    av_flipper::GekkoDataCache data{memory};
    av_flipper::GekkoL2Cache l2{memory};
    const auto data_hooks = av_flipper::make_qilin_data_cache_hooks(data);
    av_flipper::QilinL2Context l2_context{l2};
    Observed observed{av_flipper::make_qilin_l2_cache_hooks(l2_context)};
    const rt::L2CacheHooks traced{
        &observed,
        [](void* context, std::uint32_t ticks) {
            auto& t = *static_cast<Observed*>(context);
            t.ticks += ticks;
            return t.backend.tick(t.backend.context, ticks);
        },
        [](void* context, std::uint32_t physical, bool line_fill) {
            auto& t = *static_cast<Observed*>(context);
            ++(line_fill ? t.line_fills : t.word_reads);
            return t.backend.fetch(t.backend.context, physical, line_fill);
        },
        [](void* context, std::uint32_t& value) {
            auto& t = *static_cast<Observed*>(context);
            if (!t.backend.read_control(t.backend.context, value)) return false;
            ++t.control_reads;
            t.busy |= (value & 1u) != 0;
            return true;
        },
        [](void* context, std::uint32_t value) {
            auto& t = *static_cast<Observed*>(context);
            return t.backend.write_control(t.backend.context, value);
        }
    };
    rt::InstructionCache instruction;
    const std::array code{rt::GuestCodeRange{guest_pc, sizeof(words)}};
    rt::Cpu cpu{};
    cpu.hooks = &hooks;
    cpu.immutable_code = true;
    cpu.immutable_text = code;
    cpu.data_cache = &data_hooks;
    cpu.instruction_cache = &instruction;
    try {
        gen::fn_80003100(cpu);
        return 2;
    } catch (const Trap& e) {
        if (e.address != guest_pc || std::string_view(e.message) != "timed instruction fetch rejected")
            return 3;
    }
    if (cpu.modeled_instructions || l2.enabled())
        return 4;
    cpu.l2_cache = &traced;
    cpu.r[7] = 0x80003140u;
    gen::fn_80003100(cpu);
    if (!l2.enabled() || !observed.busy || observed.control_reads != 10923 ||
        cpu.r[4] != 0x00200000u)
        return 5;
    if (cpu.modeled_instructions != 32790 || observed.ticks != cpu.modeled_instructions ||
        observed.line_fills != 4 || observed.word_reads != 6)
        return 6;
    std::cout << "Timed L2CR polling, L1-I replacement and fetch paths passed.\\n";
}
"""


if __name__ == "__main__":
    args = fixture_args(__doc__)
    args.cxx_arg += ["-I", str(Path(__file__).resolve().parent)]
    source = HARNESS.replace("@WORDS@", ", ".join(f"0x{word:08x}u" for word in WORDS))
    raise SystemExit(run_fixture(args, "l2", WORDS, source, lift_args=("--l2-timing",)))
