"""Verify serial HID0 SPD and quiescent Gekko PMU register behavior."""

from pathlib import Path
import subprocess
import tempfile

from check_msr import fixture_args, run_fixture, write_smoke_dol
from check_timebase import register_instruction


REGISTERS = (1008, 952, 956, 953, 954, 957, 958)


def program() -> tuple[int, ...]:
    routines = tuple(
        register_instruction(xo, register, 3)
        for register in REGISTERS
        for xo in (467, 339)  # mtspr, mfspr
    )
    entry = [
        0x48000001 | (4 * (len(routines) + 1 + 2 * index - index))
        for index in range(len(routines))
    ]
    bodies = [word for instruction in routines for word in (instruction, 0x4E800020)]
    return (*entry, 0x4E800020, *bodies)


def check_untimed(args, words: tuple[int, ...]) -> None:
    with tempfile.TemporaryDirectory(prefix="av-flipper-pmu-untimed-") as temp:
        work = Path(temp)
        dol, generated = work / "serial.dol", work / "generated"
        write_smoke_dol(dol, words)
        subprocess.run([args.qilin, "lift", dol, "-o", generated], check=True)
        header = (generated / "functions.hpp").read_text(encoding="utf-8")
        reasons = (generated / "unlifted.txt").read_text(encoding="utf-8")
        if "QILIN_GENERATED_SERIAL_CONTROL" in header or reasons.count("performance monitor requires --l2-timing") != 12:
            raise ValueError("An untimed lift must not expose the serial PMU.")
        if any("kHid0NoSpeculation" in part.read_text(encoding="utf-8") for part in generated.glob("lifted_*.cpp")):
            raise ValueError("An untimed lift must reject use of HID0 SPD.")


HARNESS = """\
#include "functions.hpp"
#include "qilin_data_cache.hpp"
#include "qilin_l2_cache.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <vector>

static_assert(QILIN_GENERATED_SERIAL_CONTROL == 1);

namespace {

constexpr std::uint32_t words[] = {@WORDS@};
constexpr std::uint32_t guest_base = 0x80003100u;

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
    if (gen::kFunctionCount != 15)
        return 1;
    std::vector<std::uint8_t> memory(24u * 1024u * 1024u);
    for (unsigned i = 0; i < std::size(words); ++i)
        for (unsigned byte = 0; byte < 4; ++byte)
            memory[0x3100u + 4 * i + byte] = static_cast<std::uint8_t>(words[i] >> (24 - 8 * byte));

    av_flipper::GekkoDataCache data{memory};
    av_flipper::GekkoL2Cache l2{memory};
    const auto data_hooks = av_flipper::make_qilin_data_cache_hooks(data);
    av_flipper::QilinL2Context l2_context{l2};
    const auto l2_hooks = av_flipper::make_qilin_l2_cache_hooks(l2_context);
    rt::InstructionCache instruction;
    const std::array code{rt::GuestCodeRange{guest_base, sizeof(words)}};
    rt::Cpu cpu{};
    cpu.hooks = &hooks;
    cpu.immutable_code = true;
    cpu.immutable_text = code;
    cpu.data_cache = &data_hooks;
    cpu.instruction_cache = &instruction;
    const auto pc = [](unsigned index) { return gen::kFunctions[index].address; };
    const auto call = [&](unsigned index) { gen::kFunctions[index].fn(cpu); };
    const auto write = [&](unsigned slot, std::uint32_t value) {
        cpu.r[3] = value;
        call(1 + 2 * slot);
    };
    const auto read = [&](unsigned slot) {
        cpu.r[3] = 0xFFFFFFFFu;
        call(2 + 2 * slot);
        return cpu.r[3];
    };

    constexpr auto spd = rt::kHid0NoSpeculation;
    constexpr auto cache_bits = rt::kHid0InstructionEnable | rt::kHid0DataEnable;
    if (!traps([&] { write(0, cache_bits | spd); }, pc(1), "timed instruction fetch rejected") ||
        cpu.hid0 || data.enabled())
        return 2;
    cpu.l2_cache = &l2_hooks;
    write(0, cache_bits | spd);
    if (read(0) != (cache_bits | spd) || !data.enabled())
        return 3;
    write(0, cache_bits);
    if (read(0) != cache_bits || !data.enabled() ||
        !traps([&] { write(0, cache_bits | 0x1000u); }, pc(1), "unsupported HID0 write") ||
        read(0) != cache_bits)
        return 4;

    if (read(1) || read(2))
        return 5;
    constexpr std::array counts{0x01234567u, 0x89ABCDEFu, 0x80000000u, 0xFFFFFFFFu};
    for (unsigned counter = 0; counter < counts.size(); ++counter)
        write(3 + counter, counts[counter]);

    write(1, 0);
    write(2, 0);
    const auto original_ticks = cpu.modeled_instructions;
    for (unsigned i = 0; i < 32; ++i) {
        if (read(1) || read(2))
            return 6;
        for (unsigned counter = 0; counter < counts.size(); ++counter)
            if (read(3 + counter) != counts[counter]) return 7;
    }
    if (cpu.modeled_instructions <= original_ticks)
        return 8;
    constexpr std::string_view active = "active or unsupported performance monitor control";
    if (!traps([&] { write(1, 0x04000000u); }, pc(3), active) ||
        !traps([&] { write(1, 1); }, pc(3), active) ||
        !traps([&] { write(2, 0x08000000u); }, pc(5), active) || read(1) || read(2))
        return 9;

    cpu.msr |= rt::kMsrProblemState;
    if (!traps([&] { write(1, 0); }, pc(3), "performance monitor write requires supervisor mode") ||
        !traps([&] { write(3, 0); }, pc(7), "performance monitor write requires supervisor mode") ||
        !traps([&] { read(1); }, pc(4), "performance monitor read requires supervisor mode") ||
        !traps([&] { read(3); }, pc(8), "performance monitor read requires supervisor mode"))
        return 10;
    cpu.msr &= ~rt::kMsrProblemState;
    if (read(3) != counts[0])
        return 11;
    write(3, 0);
    if (read(3))
        return 12;
    std::cout << "Timed HID0 SPD and quiescent PMU state, privilege and rejection checks passed.\\n";
}
"""


if __name__ == "__main__":
    args = fixture_args(__doc__)
    args.cxx_arg += ["-I", str(Path(__file__).resolve().parent)]
    words = program()
    check_untimed(args, words)
    source = HARNESS.replace("@WORDS@", ", ".join(f"0x{word:08x}u" for word in words))
    raise SystemExit(run_fixture(args, "serial", words, source, lift_args=("--l2-timing",)))
