"""Lift an original DOL and test its serialized Gekko data-cache backend."""

from pathlib import Path

from check_msr import fixture_args, run_fixture


# Entry calls each routine to give the lifter a real control-flow edge. The
# harness invokes individual entries to inspect the state between instructions.
ROUTINES = (
    (0x7C70FBA6,),              # mtspr 1008,r3
    (0x90640000, 0x80E40000),   # stw r3,0(r4); lwz r7,0(r4)
    (0x90610000, 0x80C10000),   # stw r3,0(r1); lwz r6,0(r1)
    (0xBFC40000, 0xBBC40000),   # stmw r30,0(r4); lmw r30,0(r4)
    (0x7C0027EC,),              # dcbz r0,r4
    (0x7C00206C,),              # dcbst r0,r4
    (0x7C0023AC,),              # dcbi r0,r4
    (0x7C0020AC,),              # dcbf r0,r4
    (0xF0441000, 0xE0641000),   # psq_st f2,0(r4),0,1; psq_l f3,0(r4),0,1
    (0xD8440000, 0xC8640000),   # stfd f2,0(r4); lfd f3,0(r4)
)


def program() -> tuple[int, ...]:
    start = len(ROUTINES) + 1
    entry = []
    bodies = []
    for index, routine in enumerate(ROUTINES):
        displacement = 4 * (start + len(bodies) - index)
        entry.append(0x48000001 | displacement)
        bodies.extend((*routine, 0x4E800020))
    return (*entry, 0x4E800020, *bodies)


HARNESS = """\
#include "functions.hpp"
#include "qilin_data_cache.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <vector>

static_assert(QILIN_GENERATED_DATA_CACHE == 1);
static_assert(QILIN_GENERATED_IMMUTABLE_TEXT == 1);

namespace {

struct Trap {
    std::uint32_t address;
    const char* message;
};

void trap(qilin::rt::Cpu&, std::uint32_t address, const char* message) {
    throw Trap{address, message};
}

const qilin::rt::CpuHooks hooks{.trap = trap};

template<class Fn>
bool traps(Fn action, std::string_view message) {
    try {
        action();
    } catch (const Trap& error) {
        return error.message == message;
    }
    return false;
}

} // namespace

int main() {
    using namespace qilin;
    constexpr std::uint32_t cached = 0x80001000u, uncached = 0xC0001000u;
    constexpr auto dce = rt::kHid0DataEnable, dcfi = rt::kHid0DataInvalidate;
    std::vector<std::uint8_t> bytes(24u * 1024u * 1024u);
    av_flipper::GekkoDataCache cache{bytes};
    auto cache_hooks = av_flipper::make_qilin_data_cache_hooks(cache);
    rt::Cpu cpu{};
    cpu.hooks = &hooks;
    cpu.data_cache = &cache_hooks; // Deliberately leave c.mem null to detect direct bypasses.
    const std::array code{rt::GuestCodeRange{0x80003000u, 4}};
    cpu.immutable_text = code;
    cpu.immutable_code = true;

    if (gen::kFunctionCount != 11 || cache.enabled())
        return 1;
    const auto call = [&](unsigned index) { gen::kFunctions[index].fn(cpu); };
    const auto mode = [&](std::uint32_t value) { cpu.r[3] = value; call(1); };
    const auto scalar = [&](std::uint32_t address, std::uint32_t value) {
        cpu.r[3] = value;
        cpu.r[4] = address;
        call(2);
        return cpu.r[7];
    };
    if (scalar(cached, 0x11223344u) != 0x11223344u ||
        rt::read32(cpu, uncached) != 0x11223344u)
        return 2;

    mode(dce);
    if (!cache.enabled() || cpu.hid0 != dce ||
        scalar(cached, 0x55667788u) != 0x55667788u ||
        rt::read32(cpu, uncached) != 0x11223344u)
        return 3;
    if (scalar(uncached, 0x99AABBCCu) != 0x99AABBCCu ||
        rt::read32(cpu, cached) != 0x55667788u)
        return 4;
    if (!traps([&] { mode(0); }, "data-cache HID0 transition rejected") ||
        !cache.enabled() || cpu.hid0 != dce)
        return 5;

    cpu.r[4] = cached;
    call(6); // dcbst copies the modified line back and preserves its cache entry.
    if (rt::read32(cpu, uncached) != 0x55667788u)
        return 6;
    scalar(cached, 0x01020304u);
    call(7); // dcbi drops the modified line and exposes old backing bytes again.
    if (rt::read32(cpu, cached) != 0x55667788u)
        return 7;
    cpu.msr |= rt::kMsrProblemState;
    if (!traps([&] { call(7); }, "dcbi requires supervisor mode"))
        return 8;
    cpu.msr &= ~rt::kMsrProblemState;

    cpu.r[1] = cached + 32;
    cpu.r[3] = 0xDEADBEEFu;
    call(3);
    cpu.r[4] = cached + 36;
    cpu.r[30] = 0xA0A1A2A3u;
    cpu.r[31] = 0xA4A5A6A7u;
    call(4);
    if (cpu.r[6] != 0xDEADBEEFu || cpu.r[30] != 0xA0A1A2A3u ||
        cpu.r[31] != 0xA4A5A6A7u || rt::read32(cpu, uncached + 36) != 0)
        return 9;

    cpu.r[4] = cached + 64;
    cpu.gqr[1] = 0x00040004u;
    cpu.ps0[2] = 22;
    cpu.ps1[2] = 41;
    call(9);
    if (cpu.ps0[3] != 22 || cpu.ps1[3] != 41 ||
        rt::read16(cpu, cached + 64) != 0x1629u || rt::read16(cpu, uncached + 64) != 0)
        return 10;
    cpu.r[4] = cached + 94; // Wide access straddles a 32-byte cache-line boundary.
    constexpr auto raw = std::uint64_t{0x7FF0000000000123u};
    cpu.ps0[2] = std::bit_cast<double>(raw);
    call(10);
    if (std::bit_cast<std::uint64_t>(cpu.ps0[3]) != raw || rt::read64(cpu, cached + 94) != raw ||
        rt::read64(cpu, uncached + 94) != 0)
        return 11;

    cpu.r[4] = cached + 35;
    call(5);
    if (rt::read64(cpu, cached + 32) != 0)
        return 12;
    call(8);
    if (rt::read64(cpu, uncached + 32) != 0)
        return 13;
    if (!traps([&] { scalar(0xC0003000u, 1); }, "store overlaps immutable guest code") ||
        !traps([&] { scalar(0xCC008000u, 1); }, "access outside the serialized data-cache MEM1 backend") ||
        !traps([&] { cpu.r[4] = 0x817FFFFCu; call(4); }, "access outside the serialized data-cache MEM1 backend") ||
        !traps([&] { cpu.r[4] = cached + 3; call(4); }, "unaligned data-cache multiple-word access"))
        return 14;

    mode(dce | dcfi); // Flash invalidation discards dirty lines and self-clears.
    if (cpu.hid0 != dce || rt::read64(cpu, cached + 94) != 0)
        return 15;
    mode(0);
    cpu.r[4] = cached;
    if (cache.enabled() || cpu.hid0 || !traps([&] { call(5); }, "data-cache block operation rejected"))
        return 16;
    std::cout << "Lifted Gekko data-cache access, coherence, and fail-closed guard checks passed.\\n";
}
"""


if __name__ == "__main__":
    args = fixture_args(__doc__)
    args.cxx_arg += ["-I", str(Path(__file__).resolve().parent)]
    raise SystemExit(run_fixture(args, "dcache", program(), HARNESS))
