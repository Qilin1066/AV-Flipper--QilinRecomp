"""Check Gekko time-base behavior through an original timed PowerPC DOL."""

from pathlib import Path
import subprocess
import tempfile

from check_msr import fixture_args, run_fixture, write_smoke_dol


def register_instruction(xo: int, register: int, gpr: int) -> int:
    return (
        31 << 26 | gpr << 21 | (register & 31) << 16
        | (register >> 5) << 11 | xo << 1
    )


def program() -> tuple[int, ...]:
    mftb, mfspr, mtspr = 371, 339, 467
    routines = (
        (register_instruction(mftb, 268, 7), *(0x60000000,) * 11,
         register_instruction(mftb, 268, 8)),
        (register_instruction(mftb, 269, 5), register_instruction(mftb, 268, 6),
         register_instruction(mftb, 269, 7), 0x7C053800, 0x4082FFF0),  # cmpw; bne retry
        (register_instruction(mfspr, 268, 3), register_instruction(mfspr, 269, 4)),
        (register_instruction(mtspr, 284, 3),),
        (register_instruction(mtspr, 285, 3),),
    )
    entry = []
    bodies = []
    for index, routine in enumerate(routines):
        entry.append(0x48000001 | (4 * (len(routines) + 1 + len(bodies) - index)))
        bodies.extend((*routine, 0x4E800020))
    return (*entry, 0x4E800020, *bodies)


def check_untimed(args, words: tuple[int, ...]) -> None:
    with tempfile.TemporaryDirectory(prefix="av-flipper-timebase-untimed-") as temp:
        work = Path(temp)
        dol = work / "timebase.dol"
        generated = work / "generated"
        write_smoke_dol(dol, words)
        subprocess.run([args.qilin, "lift", dol, "-o", generated], check=True)
        if "QILIN_GENERATED_TIME_BASE" in (generated / "functions.hpp").read_text(encoding="utf-8"):
            raise ValueError("An untimed lift must not advertise a time base.")
        reasons = (generated / "unlifted.txt").read_text(encoding="utf-8")
        if reasons.count("time base requires --l2-timing") != 5:
            raise ValueError("An untimed lift must reject all five time-base functions.")


HARNESS = """\
#include "functions.hpp"
#include "qilin_data_cache.hpp"
#include "qilin_l2_cache.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>

static_assert(QILIN_GENERATED_TIME_BASE == 1);

namespace {

constexpr std::uint32_t words[] = {@WORDS@};
constexpr std::uint32_t guest_base = 0x80003100u;
constexpr std::uint32_t maximum = 0xFFFFFFFFu;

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

bool check_core() {
    using qilin::rt::GekkoTimeBase;
    GekkoTimeBase counter;
    counter.advance(11);
    if (counter.lower() || counter.upper()) return false;
    counter.write_upper(maximum);
    counter.write_lower(maximum);
    counter.advance(1);  // Both 32-bit halves wrap with the original tick phase.
    if (counter.lower() || counter.upper()) return false;
    constexpr auto big = std::numeric_limits<std::uint64_t>::max();
    constexpr auto period = GekkoTimeBase::core_ticks_per_increment;
    counter.advance(big);
    const auto value = [&] { return std::uint64_t{counter.upper()} << 32 | counter.lower(); };
    if (value() != big / period) return false;
    counter.advance(period - (big % period));
    return value() == big / period + 1;
}

} // namespace

int main() {
    using namespace qilin;
    if (!check_core() || gen::kFunctionCount != 6)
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
    const auto call = [&](unsigned index) { gen::kFunctions[index].fn(cpu); };
    const auto pc = [&](unsigned index) { return gen::kFunctions[index].address; };

    if (!traps([&] { call(1); }, pc(1), "timed instruction fetch rejected") ||
        cpu.modeled_instructions || cpu.time_base.lower())
        return 2;
    cpu.l2_cache = &l2_hooks;
    call(1);
    if (cpu.r[7] != 0 || cpu.r[8] != 1 || cpu.modeled_instructions != 14)
        return 3;

    cpu.time_base = {};
    cpu.modeled_instructions = 0;
    cpu.time_base.write_upper(0x12345678u);
    cpu.time_base.write_lower(maximum);
    cpu.time_base.advance(10);
    call(2);
    if (cpu.r[5] != 0x12345679u || cpu.r[6] != 0 || cpu.r[7] != 0x12345679u ||
        cpu.modeled_instructions != 11)
        return 4;

    cpu.time_base = {};
    cpu.time_base.write_upper(0xAABBCCDDu);
    cpu.r[3] = 0x10203040u;
    call(4);
    if (cpu.time_base.lower() != 0x10203040u || cpu.time_base.upper() != 0xAABBCCDDu)
        return 5;
    cpu.r[3] = 0x50607080u;
    call(5);
    if (cpu.time_base.lower() != 0x10203040u || cpu.time_base.upper() != 0x50607080u)
        return 6;

    cpu.msr |= rt::kMsrProblemState;
    call(3);
    if (cpu.r[3] != 0x10203040u || cpu.r[4] != 0x50607080u)
        return 7;
    cpu.r[3] = 0xDEADBEEFu;
    if (!traps([&] { call(4); }, pc(4), "time base write requires supervisor mode") ||
        !traps([&] { call(5); }, pc(5), "time base write requires supervisor mode") ||
        cpu.time_base.lower() != 0x10203040u || cpu.time_base.upper() != 0x50607080u)
        return 8;
    std::cout << "Time-base ratio, paired read retry, aliases, privilege and wrap passed.\\n";
}
"""


if __name__ == "__main__":
    args = fixture_args(__doc__)
    args.cxx_arg += ["-I", str(Path(__file__).resolve().parent)]
    words = program()
    check_untimed(args, words)
    source = HARNESS.replace("@WORDS@", ", ".join(f"0x{word:08x}u" for word in words))
    raise SystemExit(run_fixture(args, "timebase", words, source, lift_args=("--l2-timing",)))
