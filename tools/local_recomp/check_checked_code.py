"""Exercise timed AOT against actual instruction-cache visibility."""

from pathlib import Path

from check_msr import fixture_args, run_fixture


def program() -> tuple[int, ...]:
    # Every routine is a real linked target. The first of the seven is the
    # instruction-test function, whose conditional branch reaches the word we edit.
    routines = [
        (0x2C090000, 0x41820008, 0x60000000, 0x38E70001, 0x4E800020),  # target
        (0x90640000, 0x4E800020),  # stw r3,0(r4); blr
        (0x7C70FBA6, 0x4E800020),  # mtspr HID0,r3; blr
        (0x7C0020AC, 0x7C0004AC, 0x4E800020),  # dcbf 0,r4; sync; blr
        (0x7C0027AC, 0x4C00012C, 0x4E800020),  # icbi 0,r4; isync; blr
        (0x7CC802A6, 0, 0x7CC803A6, 0x4E800020),  # mflr r6; bl target; mtlr r6; blr
        (0x7C8903A6, 0x7D0802A6, 0x4E800421, 0x7D0803A6, 0x4E800020),  # indirect call via r4
    ]
    root_size = len(routines) + 1
    starts = [root_size]
    for routine in routines[:-1]:
        starts.append(starts[-1] + len(routine))
    direct_call = 0x48000001 | (4 * (starts[0] - (starts[5] + 1)) & 0x03FFFFFC)
    routines[5] = (routines[5][0], direct_call, *routines[5][2:])
    root_branches = (0x48000001 | (4 * (start - index)) for index, start in enumerate(starts))
    body = (word for routine in routines for word in routine)
    return (*root_branches, 0x4E800020, *body)


HARNESS = """\
#include "functions.hpp"
#include "qilin_data_cache.hpp"
#include "qilin_l2_cache.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <vector>

static_assert(QILIN_GENERATED_CHECKED_CODE == 1);

namespace {

constexpr std::uint32_t words[] = {@WORDS@};
constexpr std::uint32_t text = 0x80003100u;
constexpr std::uint32_t original = 0x38E70001u;
constexpr std::uint32_t modified = 0x38E70002u;

struct Trap {
    std::uint32_t address;
    const char* message;
};

void trap(qilin::rt::Cpu&, std::uint32_t address, const char* message) {
    throw Trap{address, message};
}

void dispatch(qilin::rt::Cpu& cpu, std::uint32_t target) {
    for (unsigned index = 0; index < qilin::gen::kFunctionCount; ++index) {
        const auto& entry = qilin::gen::kFunctions[index];
        if (entry.address == target) {
            entry.fn(cpu);
            return;
        }
    }
    trap(cpu, target, "indirect target absent from the function catalog");
}

const qilin::rt::CpuHooks hooks{.call = dispatch, .trap = trap};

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
    constexpr std::string_view mismatch = "fetched instruction differs from translated word";
    if (gen::kFunctionCount != 8)
        return 1;
    std::vector<std::uint8_t> memory(24u * 1024u * 1024u);
    for (unsigned i = 0; i < std::size(words); ++i)
        for (unsigned byte = 0; byte < 4; ++byte)
            memory[0x3100u + 4 * i + byte] = static_cast<std::uint8_t>(words[i] >> (24 - 8 * byte));
    const auto target = gen::kFunctions[1].address;
    const auto patched = target + 12;
    const auto uncached = patched + 0x40000000u;

    av_flipper::GekkoL2Cache l2{memory};
    av_flipper::GekkoDataCache data{memory, &l2};
    const auto data_hooks = av_flipper::make_qilin_data_cache_hooks(data);
    av_flipper::QilinL2Context l2_context{l2};
    const auto l2_hooks = av_flipper::make_qilin_l2_cache_hooks(l2_context);
    rt::InstructionCache instruction;
    const std::array code{rt::GuestCodeRange{text, sizeof(words)}, rt::GuestCodeRange{uncached, 4}};
    rt::Cpu cpu{};
    cpu.hooks = &hooks;
    cpu.checked_code = true;
    cpu.immutable_text = code;
    cpu.data_cache = &data_hooks;
    cpu.instruction_cache = &instruction;
    const auto call = [&](unsigned index) { gen::kFunctions[index].fn(cpu); };

    auto no_bytes = l2_hooks;
    no_bytes.fetch_bytes = nullptr;
    cpu.l2_cache = &no_bytes;
    if (!traps([&] { call(1); }, target, "timed instruction fetch rejected"))
        return 2;
    cpu.l2_cache = &l2_hooks;
    const auto store = [&](std::uint32_t word) {
        cpu.r[3] = word;
        cpu.r[4] = patched;
        call(2);
    };

    // Checked mode allows a source template to be edited, used as data, and restored
    // as long as execution never encounters the modified word.
    store(modified);
    if (rt::read32(cpu, uncached) != modified || cpu.r[7] != 0)
        return 3;
    store(original);
    call(6);
    if (cpu.r[7] != 1)
        return 4;

    store(modified);
    if (!traps([&] { call(6); }, patched, mismatch) || cpu.r[7] != 1)
        return 5;
    if (rt::instruction_step(cpu, uncached, original) != rt::InstructionStepResult::changed)
        return 6;
    cpu.r[4] = target;
    if (!traps([&] { call(7); }, patched, mismatch) || cpu.r[7] != 1)
        return 7;
    cpu.r[4] = patched;
    if (!traps([&] { call(7); }, patched, "indirect target absent from the function catalog"))
        return 8;
    store(original);

    // Cache visibility is independent of the backing image. D-cache writes can
    // be published while an already-filled I-cache sector still contains old bytes.
    cpu.r[3] = rt::kHid0InstructionEnable | rt::kHid0DataEnable;
    call(3);
    call(1);
    store(modified);
    if (rt::read32(cpu, patched) != modified || rt::read32(cpu, uncached) != original)
        return 9;
    call(4);
    if (rt::read32(cpu, uncached) != modified)
        return 10;
    call(1);
    if (cpu.r[7] != 3)
        return 11;
    call(5);
    if (!traps([&] { call(1); }, patched, mismatch) || cpu.r[7] != 3)
        return 12;
    store(original);
    call(4);
    call(5);
    call(1);
    if (cpu.r[7] != 4)
        return 13;

    cpu.checked_code = false;
    cpu.immutable_code = true;
    if (!traps([&] { store(modified); }, patched, "store overlaps immutable guest code") ||
        rt::read32(cpu, patched) != original)
        return 14;
    std::cout << "Checked AOT byte comparison, cache visibility, and immutable fallback checks passed.\\n";
}
"""


if __name__ == "__main__":
    args = fixture_args(__doc__)
    args.cxx_arg += ["-I", str(Path(__file__).resolve().parent)]
    words = program()
    source = HARNESS.replace("@WORDS@", ", ".join(f"0x{word:08x}u" for word in words))
    raise SystemExit(run_fixture(args, "checked-code", words, source, lift_args=("--l2-timing",)))
