"""Check the Gekko supervisor context registers with an original PowerPC DOL."""

from pathlib import Path
import subprocess
import tempfile

from check_msr import fixture_args, run_fixture, write_smoke_dol
from check_timebase import register_instruction


BASE = 0x80003100
REGISTERS = (272, 273, 274, 275, 26, 27)
MFSPR, MTSPR = 339, 467


def program(*routines: int) -> tuple[int, ...]:
    calls = tuple(0x48000001 | (4 * (len(routines) + 1 + i)) for i in range(len(routines)))
    bodies = tuple(word for instruction in routines for word in (instruction, 0x4E800020))
    return (*calls, 0x4E800020, *bodies)


HARNESS = """\
#include "functions.hpp"
#include <cstdint>
#include <iostream>
#include <string_view>

namespace {

struct Trap {
    uint32_t address;
    const char* reason;
};

void trap(qilin::rt::Cpu&, uint32_t address, const char* reason) {
    throw Trap{address, reason};
}

const qilin::rt::CpuHooks hooks{.trap = trap};

bool traps(qilin::rt::GuestFn fn, qilin::rt::Cpu& cpu, uint32_t address, std::string_view reason) {
    try {
        fn(cpu);
    } catch (const Trap& error) {
        return error.address == address && error.reason == reason;
    }
    return false;
}

} // namespace

int main() {
    using namespace qilin;
    constexpr rt::GuestFn reads[] = {@READS@};
    constexpr rt::GuestFn writes[] = {@WRITES@};
    constexpr uint32_t first = @FIRST@u;
    const uint32_t values[] = {0x13579BDFu, 0xFEDCBA98u, 0x80000000u, 0xFFFFFFFFu, 0x80001000u, 0x0000A030u};
    rt::Cpu cpu{};
    rt::Cpu other{};
    cpu.hooks = &hooks;
    cpu.cr = 0x87654321u;
    cpu.lr = 0x80001110u;
    uint32_t* const stored[] = {&cpu.sprg[0], &cpu.sprg[1], &cpu.sprg[2], &cpu.sprg[3], &cpu.srr0, &cpu.srr1};
    for (unsigned i = 0; i < 6; ++i) {
        cpu.r[3] = values[i];
        writes[i](cpu);
        reads[i](other);
        if (*stored[i] != values[i] || other.r[4] != 0) return 1;
    }
    for (unsigned i = 0; i < 6; ++i) {
        reads[i](cpu);
        if (cpu.r[4] != values[i]) return 2;
    }
    if (cpu.cr != 0x87654321u || cpu.lr != 0x80001110u || cpu.msr != rt::kMsrFloatingPoint) return 3;

    cpu.msr |= rt::kMsrProblemState;
    for (unsigned i = 0; i < 6; ++i) {
        cpu.r[3] = 0;
        cpu.r[4] = 99;
        const uint32_t write_address = first + 16u * i;
        if (!traps(writes[i], cpu, write_address, "exception register write requires supervisor mode") ||
            !traps(reads[i], cpu, write_address + 8u, "exception register read requires supervisor mode") ||
            cpu.r[4] != 99 || *stored[i] != values[i]) return 4;
    }
    std::cout << "Synthetic SPRG0–3/SRR0–1 state and supervisor checks passed.\\n";
}
"""


def check_unsupported(args) -> None:
    with tempfile.TemporaryDirectory(prefix="av-flipper-context-encoding-") as temp:
        work = Path(temp)
        dol, generated = work / "invalid.dol", work / "generated"
        write_smoke_dol(dol, program(
            register_instruction(MFSPR, 276, 4),
            register_instruction(MTSPR, 273, 3) | 1,
            register_instruction(371, 273, 4),
            0x44000002,  # sc
            0x4C000064,  # rfi
        ))
        subprocess.run([args.qilin, "lift", dol, "-o", generated], check=True)
        reasons = (generated / "unlifted.txt").read_text(encoding="utf-8")
        for reason in ("special-purpose register 276", "invalid word",
                       "unsupported time base register", "system call", "privileged (rfi)"):
            if reason not in reasons:
                raise ValueError(f"Expected {reason!r} in unlifted.txt, got: {reasons}")


if __name__ == "__main__":
    args = fixture_args(__doc__)
    instructions = tuple(
        register_instruction(op, reg, gpr)
        for reg in REGISTERS
        for op, gpr in ((MTSPR, 3), (MFSPR, 4))
    )
    first = BASE + 4 * (len(instructions) + 1)
    reads = ", ".join(f"gen::fn_{first + 8 + 16 * i:08X}" for i in range(len(REGISTERS)))
    writes = ", ".join(f"gen::fn_{first + 16 * i:08X}" for i in range(len(REGISTERS)))
    harness = HARNESS.replace("@READS@", reads).replace("@WRITES@", writes).replace("@FIRST@", hex(first))
    run_fixture(args, "context-registers", program(*instructions), harness)
    check_unsupported(args)
