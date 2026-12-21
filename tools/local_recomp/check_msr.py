"""Build and run a synthetic MSR fixture with the patched local Qilin lifter."""

import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from aot import write_smoke_dol


WORDS = (
    0x48000011,  # bl read_modify_write
    0x48000021,  # bl write_msr
    0x48000025,  # bl add_floats
    0x4E800020,  # blr
    0x7C8000A6,  # read_modify_write: mfmsr r4
    0x60852000,  # ori r5,r4,0x2000
    0x7CA00124,  # mtmsr r5
    0x7C6000A6,  # mfmsr r3
    0x4E800020,  # blr
    0x7C600124,  # write_msr: mtmsr r3
    0x4E800020,  # blr
    0xFC21102A,  # add_floats: fadd f1,f1,f2
    0x4E800020,  # blr
)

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

bool traps(qilin::rt::GuestFn fn, qilin::rt::Cpu& cpu, std::uint32_t address, std::string_view message) {
    try {
        fn(cpu);
    } catch (const Trap& error) {
        return error.address == address && error.message == message;
    }
    return false;
}

} // namespace

int main() {
    using namespace qilin;
    constexpr std::uint32_t baseline = 0x30u;
    rt::Cpu cpu{};
    cpu.hooks = &hooks;
    cpu.msr = baseline;
    rt::Cpu other = cpu;

    gen::fn_80003110(cpu);
    if (cpu.r[4] != baseline || cpu.msr != (baseline | rt::kMsrFloatingPoint) ||
        cpu.r[3] != cpu.msr || other.msr != baseline)
        return 1;

    cpu.ps0[1] = 2;
    cpu.ps0[2] = 3;
    gen::fn_8000312C(cpu);
    if (cpu.ps0[1] != 5)
        return 2;
    cpu.r[3] = baseline;
    gen::fn_80003124(cpu);
    if (cpu.msr != baseline ||
        !traps(gen::fn_8000312C, cpu, 0x8000312Cu, "floating-point unavailable") ||
        cpu.ps0[1] != 5)
        return 3;

    for (std::uint32_t bit : {1u, 0x10u, 0x4000u, 0x8000u}) {
        cpu.r[3] = baseline ^ bit;
        if (!traps(gen::fn_80003124, cpu, 0x80003124u, "unsupported machine state transition") ||
            cpu.msr != baseline)
            return 4;
    }

    cpu.msr = baseline | rt::kMsrProblemState;
    cpu.r[4] = 99;
    cpu.r[3] = baseline;
    if (!traps(gen::fn_80003110, cpu, 0x80003110u, "mfmsr requires supervisor mode") ||
        cpu.r[4] != 99 ||
        !traps(gen::fn_80003124, cpu, 0x80003124u, "mtmsr requires supervisor mode") ||
        cpu.msr != (baseline | rt::kMsrProblemState))
        return 5;
    std::cout << "Synthetic MSR, privilege and FP availability checks passed.\\n";
}
"""


def fixture_args(description: str):
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--qilin", required=True)
    parser.add_argument("--runtime-include", type=Path, required=True)
    parser.add_argument("--cxx", default="c++")
    parser.add_argument("--cxx-arg", action="append", default=[])
    return parser.parse_args()


def run_fixture(args, name: str, words: tuple[int, ...], harness: str, *,
                lift_args: tuple[str, ...] = ()) -> int:
    with tempfile.TemporaryDirectory(prefix=f"av-flipper-{name}-") as temp:
        work = Path(temp)
        dol, generated = work / f"{name}.dol", work / "generated"
        write_smoke_dol(dol, words)
        subprocess.run([args.qilin, "lift", dol, "-o", generated, *lift_args], check=True)
        if (generated / "unlifted.txt").read_text(encoding="utf-8").strip():
            raise ValueError(f"The synthetic {name} fixture contains unlifted functions.")
        source = work / "check.cpp"
        source.write_text(harness, encoding="utf-8")
        executable = work / ("check.exe" if sys.platform == "win32" else "check")
        subprocess.run([
            args.cxx, *args.cxx_arg, "-std=c++23", "-O2",
            "-I", args.runtime_include, "-I", generated,
            source, *sorted(generated.glob("*.cpp")), "-o", executable,
        ], check=True)
        subprocess.run([executable], check=True, timeout=10)
    return 0


if __name__ == "__main__":
    sys.exit(run_fixture(fixture_args(__doc__), "msr", WORDS, HARNESS))
