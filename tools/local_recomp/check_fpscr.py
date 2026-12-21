"""Verify masked, control-only mtfsf support with an original DOL."""

from check_msr import fixture_args, run_fixture


WORDS = (
    0x4800001D,  # bl set_all
    0x48000021,  # bl set_field_7
    0x48000025,  # bl set_no_fields
    0x48000029,  # bl add
    0x4800002D,  # bl copy_fpr
    0x48000031,  # bl load_fpr
    0x4E800020,  # blr
    0xFDFE058E,  # set_all: mtfsf 255,f0
    0x4E800020,  # blr
    0xFC02058E,  # set_field_7: mtfsf 1,f0
    0x4E800020,  # blr
    0xFC00058E,  # set_no_fields: mtfsf 0,f0
    0x4E800020,  # blr
    0xFC21102A,  # add: fadd f1,f1,f2
    0x4E800020,  # blr
    0xFC201090,  # copy_fpr: fmr f1,f2
    0x4E800020,  # blr
    0xC8040000,  # load_fpr: lfd f0,0(r4)
    0x4E800020,  # blr
)

HARNESS = """\
#include "functions.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <iostream>
#include <string_view>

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
bool traps(Fn action, std::uint32_t address, std::string_view message) {
    try {
        action();
    } catch (const Trap& error) {
        return error.address == address && error.message == message;
    }
    return false;
}

} // namespace

int main() {
    using namespace qilin;
    constexpr std::uint32_t full_pc = 0x8000311Cu;
    constexpr std::uint32_t arithmetic_pc = 0x80003134u;
    const auto bits = [](std::uint64_t value) { return std::bit_cast<double>(value); };
    rt::Cpu cpu{};
    cpu.hooks = &hooks;
    const auto full = [&] { gen::fn_8000311C(cpu); };
    const auto add = [&] { gen::fn_80003134(cpu); };
    if (cpu.fpscr != 4)
        return 1;

    cpu.ps0[0] = bits(0xFFFFFFFF00000000ull);
    full();
    if (cpu.fpscr != 0)
        return 2;

    cpu.ps0[1] = 2;
    cpu.ps0[2] = 3;
    if (!traps(add, arithmetic_pc, "floating-point mode requires NI with nearest rounding and exceptions disabled") ||
        cpu.ps0[1] != 2)
        return 3;

    const std::uint64_t raw = 0x7FF0000000000021ull;
    std::array<std::uint8_t, 8> memory{0x7F, 0xF0, 0, 0, 0, 0, 0, 0x21};
    cpu.mem = memory.data();
    cpu.ps0[2] = bits(raw);
    gen::fn_8000313C(cpu);
    gen::fn_80003144(cpu);
    if (std::bit_cast<std::uint64_t>(cpu.ps0[0]) != raw ||
        std::bit_cast<std::uint64_t>(cpu.ps0[1]) != raw)
        return 4;

    cpu.ps0[0] = bits(0xFFFFFFFFu);
    gen::fn_8000312C(cpu);
    if (cpu.fpscr != 0)
        return 5;
    cpu.ps0[0] = bits(0xFFFFFFF4u);
    gen::fn_80003124(cpu);
    if (cpu.fpscr != 4)
        return 6;

    cpu.ps0[0] = bits(0x60000004u);  // FEX and VX are derived, never written from the source.
    full();
    if (cpu.fpscr != 4)
        return 7;
    cpu.ps0[1] = 2;
    cpu.ps0[2] = 3;
    add();
    if (cpu.ps0[1] != 5)
        return 8;

    for (const auto value : {1u, 8u, 0x80u, 0x10000000u, 0x80000000u}) {
        cpu.ps0[0] = bits(value);
        if (!traps(full, full_pc, "unsupported mtfsf rounding, exception enables or status write") ||
            cpu.fpscr != 4)
            return 9;
    }
    cpu.ps0[0] = bits(0);
    cpu.msr &= ~rt::kMsrFloatingPoint;
    if (!traps(full, full_pc, "floating-point unavailable") || cpu.fpscr != 4)
        return 10;
    std::cout << "Masked mtfsf, raw transfers, and guarded FP mode checks passed.\\n";
}
"""


if __name__ == "__main__":
    raise SystemExit(run_fixture(fixture_args(__doc__), "fpscr", WORDS, HARNESS))
