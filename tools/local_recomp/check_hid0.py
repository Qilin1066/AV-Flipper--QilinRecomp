"""Verify guarded HID0 behavior and exact immutable-code store checks."""

from check_msr import fixture_args, run_fixture


WORDS = (
    0x48000015,  # bl read_hid0
    0x48000019,  # bl write_hid0
    0x4800001D,  # bl store
    0x48000021,  # bl store_group
    0x4E800020,  # blr
    0x7C70FAA6,  # read_hid0: mfspr r3,1008
    0x4E800020,  # blr
    0x7C70FBA6,  # write_hid0: mtspr 1008,r3
    0x4E800020,  # blr
    0x90640000,  # store: stw r3,0(r4)
    0x4E800020,  # blr
    0xBFC40000,  # store_group: stmw r30,0(r4)
    0x4E800020,  # blr
)

HARNESS = """\
#include "functions.hpp"
#include "qilin/rt/native_memory.hpp"

static_assert(QILIN_GENERATED_IMMUTABLE_TEXT == 1);

#include <array>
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

template<class Fn>
bool traps(Fn action, std::uint32_t address, std::string_view message) {
    try {
        action();
    } catch (const Trap& error) {
        return error.address == address && error.message == message;
    }
    return false;
}

int check_hid0() {
    using namespace qilin;
    constexpr auto enable = rt::kHid0InstructionEnable;
    constexpr auto invalidate = rt::kHid0InstructionInvalidate;
    rt::Cpu cpu{};
    cpu.hooks = &hooks;
    const auto read = [&] { gen::fn_80003114(cpu); };
    const auto write = [&] { gen::fn_8000311C(cpu); };
    cpu.r[3] = 1;
    read();
    if (cpu.r[3] != 0 || cpu.hid0 != 0)
        return 1;

    cpu.r[3] = invalidate;
    if (!traps(write, 0x8000311Cu, "HID0 instruction-cache mode requires immutable guest code") || cpu.hid0)
        return 2;

    // This fixture's register functions cannot store to guest memory.
    cpu.immutable_code = true;
    auto state = [&](std::uint32_t requested, std::uint32_t expected) {
        cpu.r[3] = requested;
        write();
        cpu.r[3] = 0xFFFFFFFFu;
        read();
        return cpu.hid0 == expected && cpu.r[3] == expected;
    };
    if (!state(invalidate, invalidate) || !state(enable | invalidate, enable) ||
        !state(enable | invalidate, enable) || !state(0, 0))
        return 3;

    for (std::uint32_t bit : {0x04u, 0x40u, 0x2000u, 0x4000u}) {
        cpu.r[3] = enable | bit;
        if (!traps(write, 0x8000311Cu, "unsupported HID0 write") || cpu.hid0)
            return 4;
    }

    cpu.msr |= rt::kMsrProblemState;
    if (!traps(read, 0x80003114u, "mfspr HID0 requires supervisor mode") ||
        !traps(write, 0x8000311Cu, "mtspr HID0 requires supervisor mode"))
        return 5;
    return 0;
}

int check_stores() {
    using namespace qilin;
    constexpr std::string_view blocked = "store overlaps immutable guest code";
    std::array<std::uint8_t, 24> bytes{};
    bytes.fill(0xCC);
    const std::array ranges{rt::GuestCodeRange{8, 4}, rt::GuestCodeRange{0x80000000u, 4},
                            rt::GuestCodeRange{0x80003100u, 4}};
    rt::Cpu cpu{};
    cpu.hooks = &hooks;
    cpu.mem = bytes.data();
    cpu.immutable_text = ranges;
    cpu.immutable_code = true;
    const rt::Mem mem{cpu.mem, cpu};
    const auto store = [&] { gen::fn_80003124(cpu); };
    const auto group = [&] { gen::fn_8000312C(cpu); };

    cpu.r[3] = 0xAABBCCDDu;
    cpu.r[4] = 4;
    store();
    cpu.r[4] = 12;
    store();
    if (bytes[4] != 0xAA || bytes[7] != 0xDD || bytes[8] != 0xCC ||
        bytes[11] != 0xCC || bytes[12] != 0xAA)
        return 6;
    const auto before = bytes;

    cpu.r[4] = 6;
    if (!traps(store, 6, blocked) || bytes != before)
        return 7;
    cpu.r[4] = 4;
    cpu.r[30] = 0x12345678u;
    cpu.r[31] = 0x76543210u;
    if (!traps(group, 4, blocked) || bytes != before)
        return 8;
    if (!traps([&] { rt::write64(mem, 0xC00030FCu, 0); }, 0xC00030FCu, blocked) ||
        !traps([&] { rt::write32(mem, 0xBFFFFFFEu, 0); }, 0xBFFFFFFEu, blocked) ||
        !traps([&] { rt::write8_stack(mem, 9, 0); }, 9, blocked) ||
        !traps([&] { rt::zero_block(mem, 2); }, 0, blocked) ||
        !traps([&] { rt::zero_block(mem, 0x40u); }, 0x40u, "dcbz requires a modeled data cache") ||
        bytes != before)
        return 9;
    cpu.gqr[1] = 4;
    if (!traps([&] { rt::psq_store_quantized(cpu, 7, 1, false, 0, 0); }, 7, blocked) ||
        !traps([&] { rt::psq_store_quantized_s(cpu, 7, 1, false, 0, 0); }, 7, blocked) ||
        !traps([&] { rt::psq_store_ints<std::uint8_t>(mem, 7, 1, false, 0, 0); }, 7, blocked) ||
        !traps([&] { rt::psq_store_ints_v<std::uint8_t>(mem, 7, 1, false, rt::ps::zero()); }, 7, blocked) ||
        bytes != before)
        return 10;

    cpu.r[3] = 0x800030F8u;
    cpu.r[4] = 0x80004000u;
    cpu.r[5] = 32;
    if (!traps([&] { rt::try_native_memcpy_2007(cpu); }, 0x800030F8u, blocked) ||
        !traps([&] { rt::try_native_fill_mem(cpu); }, 0x800030F8u, blocked) ||
        cpu.r[3] != 0x800030F8u || cpu.r[5] != 32)
        return 11;
    if (!traps([&] { rt::write32(mem, 0xFFFFFFFFu, 0); }, 0xFFFFFFFFu,
               "store wraps the guest address space"))
        return 12;
    return 0;
}

} // namespace

int main() {
    if (const int result = check_hid0()) return result;
    if (const int result = check_stores()) return result;
    std::cout << "Guarded HID0 state and immutable guest stores passed.\\n";
}
"""


if __name__ == "__main__":
    raise SystemExit(run_fixture(fixture_args(__doc__), "hid0", WORDS, HARNESS))
