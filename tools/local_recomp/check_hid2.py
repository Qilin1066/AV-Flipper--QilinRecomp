"""Verify HID2 paired-single and quantized access modes in an original DOL."""

from check_msr import fixture_args, run_fixture


WORDS = (
    0x48000019,  # bl read_hid2
    0x4800001D,  # bl write_hid2
    0x48000021,  # bl paired_move
    0x48000025,  # bl quantized_x
    0x48000029,  # bl quantized_d
    0x4E800020,  # blr
    0x7C78E2A6,  # read_hid2: mfspr r3,920
    0x4E800020,  # blr
    0x7C78E3A6,  # write_hid2: mtspr 920,r3
    0x4E800020,  # blr
    0x10201090,  # paired_move: ps_mr f1,f2
    0x4E800020,  # blr
    0x1024000C,  # quantized_x: psq_lx f1,r4,r0,0,0
    0x4E800020,  # blr
    0xE0240000,  # quantized_d: psq_l f1,0(r4),0,0
    0x4E800020,  # blr
)

HARNESS = """\
#include "functions.hpp"
#include <cstdint>
#include <initializer_list>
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
    constexpr std::string_view disabled = "HID2 disables this paired-single instruction";
    constexpr std::uint32_t read_pc = 0x80003118u, write_pc = 0x80003120u;
    constexpr std::uint32_t paired_pc = 0x80003128u, indexed_pc = 0x80003130u, direct_pc = 0x80003138u;
    std::uint8_t bytes[] = {0x40, 0, 0, 0, 0x40, 0x80, 0, 0};  // Big-endian float 2.0 and 4.0.
    rt::Cpu cpu{};
    cpu.hooks = &hooks;
    cpu.mem = bytes;

    auto set = [&](std::uint32_t value) {
        cpu.r[3] = value;
        gen::fn_80003120(cpu);
        cpu.r[3] = 0xFFFFFFFFu;
        gen::fn_80003118(cpu);
        return cpu.hid2 == value && cpu.r[3] == value;
    };
    for (std::uint32_t value : {0u, rt::kHid2QuantizedDForm}) {
        if (!set(value) || !traps(gen::fn_80003128, cpu, paired_pc, disabled) ||
            !traps(gen::fn_80003130, cpu, indexed_pc, disabled) ||
            !traps(gen::fn_80003138, cpu, direct_pc, disabled))
            return 1;
    }

    if (!set(rt::kHid2PairedSingle))
        return 2;
    cpu.ps0[2] = 13;
    cpu.ps1[2] = 17;
    gen::fn_80003128(cpu);
    if (cpu.ps0[1] != 13 || cpu.ps1[1] != 17 ||
        !traps(gen::fn_80003138, cpu, direct_pc, disabled) || cpu.ps0[1] != 13)
        return 3;
    gen::fn_80003130(cpu);
    if (cpu.ps0[1] != 2 || cpu.ps1[1] != 4)
        return 4;

    cpu.ps0[1] = 0;
    if (!set(rt::kHid2PairedModes))
        return 5;
    gen::fn_80003138(cpu);
    if (cpu.ps0[1] != 2 || cpu.ps1[1] != 4)
        return 6;

    for (std::uint32_t bit : {0x00000001u, 0x10000000u, 0x40000000u}) {
        cpu.r[3] = rt::kHid2PairedModes | bit;
        if (!traps(gen::fn_80003120, cpu, write_pc, "unsupported HID2 write") ||
            cpu.hid2 != rt::kHid2PairedModes)
            return 7;
    }

    cpu.msr |= rt::kMsrProblemState;
    if (!traps(gen::fn_80003118, cpu, read_pc, "mfspr HID2 requires supervisor mode") ||
        !traps(gen::fn_80003120, cpu, write_pc, "mtspr HID2 requires supervisor mode"))
        return 8;
    std::cout << "HID2 register, PSE and indexed/non-indexed LSQE checks passed.\\n";
}
"""


if __name__ == "__main__":
    raise SystemExit(run_fixture(fixture_args(__doc__), "hid2", WORDS, HARNESS))
