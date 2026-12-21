"""Verify the lifted FPSCR NI bit instructions with an original PowerPC DOL."""

from pathlib import Path
import subprocess
import tempfile

from check_msr import fixture_args, run_fixture, write_smoke_dol


def program(instructions: tuple[int, ...]) -> tuple[int, ...]:
    branches = (0x48000001 | (4 * (len(instructions) + 1 + index)) for index in range(len(instructions)))
    bodies = (word for instruction in instructions for word in (instruction, 0x4E800020))
    return (*branches, 0x4E800020, *bodies)


def check_rejected(args) -> None:
    words = program((0xFFA0004D, 0xFFA0008D, 0xFF80004C, 0xFFC0008C))
    with tempfile.TemporaryDirectory(prefix="av-flipper-ni-reject-") as temp:
        work = Path(temp)
        dol, generated = work / "reject.dol", work / "generated"
        write_smoke_dol(dol, words)
        subprocess.run([args.qilin, "lift", dol, "-o", generated, "--l2-timing"], check=True)
        reasons = (generated / "unlifted.txt").read_text(encoding="utf-8")
        if (
            reasons.count("floating-point record form") != 2
            or reasons.count("unsupported FPSCR bit selector (requires NI)") != 2
        ):
            raise ValueError("FPSCR selector and record-form checks did not reject every negative case.")


HARNESS = """\
#include "functions.hpp"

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
    constexpr std::uint32_t unchanged_cr = 0x89ABCDEFu;
    constexpr std::uint32_t seeded_status = 0x80001000u;
    constexpr std::string_view mode = "floating-point mode requires NI with nearest rounding and exceptions disabled";
    rt::Cpu cpu{};
    cpu.hooks = &hooks;
    cpu.cr = unchanged_cr;
    cpu.fpscr = seeded_status | rt::kFpscrNonIeee;
    cpu.ps0[1] = 2;
    cpu.ps0[2] = 3;
    if (gen::kFunctionCount != 4)
        return 1;
    const auto set = [&] { gen::fn_80003110(cpu); };
    const auto clear = [&] { gen::fn_80003118(cpu); };
    const auto add = [&] { gen::fn_80003120(cpu); };

    clear();
    clear();
    if (cpu.fpscr != seeded_status || cpu.cr != unchanged_cr ||
        !traps(add, 0x80003120u, mode) || cpu.ps0[1] != 2)
        return 2;

    cpu.msr |= rt::kMsrProblemState;  // This is an ordinary FP instruction, also in user mode.
    set();
    set();
    if (cpu.fpscr != (seeded_status | rt::kFpscrNonIeee) || cpu.cr != unchanged_cr)
        return 3;
    add();
    if (cpu.ps0[1] != 5)
        return 4;

    constexpr std::uint32_t exception_and_rounding = 0x81u;
    cpu.fpscr = seeded_status | exception_and_rounding;
    set();
    if (cpu.fpscr != (seeded_status | exception_and_rounding | rt::kFpscrNonIeee) ||
        !traps(add, 0x80003120u, mode) || cpu.ps0[1] != 5)
        return 5;
    cpu.msr &= ~rt::kMsrFloatingPoint;
    const auto prior = cpu.fpscr;
    if (!traps(clear, 0x80003118u, "floating-point unavailable") || cpu.fpscr != prior)
        return 6;
    cpu.fpscr &= ~rt::kFpscrNonIeee;
    if (!traps(set, 0x80003110u, "floating-point unavailable") ||
        cpu.fpscr != (prior & ~rt::kFpscrNonIeee) || cpu.cr != unchanged_cr)
        return 7;
    std::cout << "FPSCR NI set/clear, arithmetic mode and MSR[FP] checks passed.\\n";
}
"""


if __name__ == "__main__":
    args = fixture_args(__doc__)
    check_rejected(args)
    # mtfsb1 29; mtfsb0 29; fadd f1,f1,f2.
    words = program((0xFFA0004C, 0xFFA0008C, 0xFC21102A))
    raise SystemExit(run_fixture(args, "ni", words, HARNESS))
