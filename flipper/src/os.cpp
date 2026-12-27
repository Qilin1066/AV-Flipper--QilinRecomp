// The OS library's replacements (dolphin/os, base, db, and the debug UART of
// exi): start-up, arenas, interrupts, caches, time, SRAM, reset. Arguments
// arrive in r3..., results go in r3 (and r4 for 64-bit values), as the EABI
// passes them.
#include "os.hpp"
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "audio.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <thread>
#include <cstring>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <string>
#include <vector>

#include "boot.hpp"
#include "build.hpp"
#include "card.hpp"
#include "guest_clock.hpp"
#include "held.hpp"
#include "priority.hpp"
#include "qilin/rt/pause.hpp"
#include "qilin/rt/report.hpp"
#include "qilin/rt/thread.hpp"
#include "texture.hpp"

namespace avf {
namespace rt = qilin::rt;
using rt::Cpu;

// The ROM font's bytes (ipl_font.cpp, generated at configure time).
extern const uint8_t kWesternFont[];
extern const size_t kWesternFontSize;
extern const uint8_t kJapaneseFont[];
extern const size_t kJapaneseFontSize;

namespace {

// ---- low memory the OS keeps, found in the code named.
constexpr uint32_t kCurrentContextPhysical = 0x800000C0u, kCurrentContext = 0x800000D4u;  // OSSetCurrentContext
constexpr uint32_t kFpuContext = 0x800000D8u;                                             // OSClearContext
constexpr uint32_t kUserMask = 0x800000C4u, kOsMask = 0x800000C8u;                        // __OSMaskInterrupts
constexpr uint32_t kInterruptTable = 0x80003040u;                                         // __OSInterruptInit: 32 handlers
constexpr uint32_t kSystemTimeOffset = 0x800030D8u;                                       // __OSGetSystemTime: 64 bits

void nothing(Cpu&) {}
void returns_zero(Cpu& c) { c.r[3] = 0; }
void returns_one(Cpu& c) { c.r[3] = 1; }

// ---- SRAM (OSRtc.c): the console's settings, kept where the SDK keeps its
// copy (the build's Scb), so a lock hands out the pointer it always did.
// The copy is filled from the port's settings instead of the clock chip's SRAM
// over EXI. Layout (UnlockSram and the accessors after it, alike in the four games):
// checksum +0, its inverse +2, counter bias +0xC, display flags +0x11 (bit 6 EuRGB60, PAL's
// 60 Hz: F-Zero AX's 8018C7B4), language +0x12, flags +0x13 (bits 0-1 video mode, bit 2
// stereo, bit 7 progressive), then the extended part at +0x14 (wireless pad IDs +0x30).
unsigned g_language = 0;
bool g_stereo = true, g_progressive = false, g_eurgb60 = false;
uint8_t g_committed_flags = 0, g_committed_display = 0;  // what the settings file has heard of
// Scb's place in the running build (OSRtc.c's static: 64 bytes of SRAM, then
// offset +0x40, enabled +0x44, locked +0x48, sync +0x4C).
uint32_t g_sram = 0;
uint32_t sram_at(uint32_t offset) {
    if (!g_sram) g_sram = build::at("Scb");
    return g_sram + offset;
}
#define kSram sram_at(0)
#define kSramFlags sram_at(0x13)
#define kSramDisplay sram_at(0x11)
#define kSramEnabled sram_at(0x44)
#define kSramLocked sram_at(0x48)
#define kSramSync sram_at(0x4C)

void sram_checksum() {  // over the four 16-bit words from +0xC, as UnlockSram does
    uint16_t sum = 0, inverse = 0;
    for (uint32_t a = kSram + 0x0C; a < kSram + 0x14; a += 2) {
        sum = static_cast<uint16_t>(sum + rt::peek16(a));
        inverse = static_cast<uint16_t>(inverse + static_cast<uint16_t>(~rt::peek16(a)));
    }
    rt::poke16(kSram, sum);
    rt::poke16(kSram + 2, inverse);
}
void init_sram() {  // __OSInitSram
    std::memset(rt::guest_ptr(kSram), 0, 0x50);
    rt::poke8(kSram + 0x12, static_cast<uint8_t>(g_language));
    const bool pal = build::current().video == qilin::Video::Pal;
    g_committed_flags = static_cast<uint8_t>((pal ? 1 : 0) | (g_stereo ? 0x04 : 0) | (g_progressive ? 0x80 : 0));
    g_committed_display = g_eurgb60 ? 0x40 : 0;
    rt::poke8(kSramDisplay, g_committed_display);
    rt::poke8(kSramFlags, g_committed_flags);
    sram_checksum();
    rt::poke32(kSram + 0x40, 64);  // offset: nothing waits to be written
    rt::poke32(kSramSync, 1);
}
// The settings part was written: its checksum, and what the player's settings file keeps of
// it, whether the game used the accessors or wrote the locked copy itself.
void commit_settings() {
    const uint8_t flags = *rt::guest_ptr(kSramFlags), display = *rt::guest_ptr(kSramDisplay);
    if ((flags & 3) == 3) rt::poke8(kSramFlags, flags & 0xFCu);
    sram_checksum();
    if ((flags ^ g_committed_flags) & 0x04) g_game_set_stereo.store((flags >> 2) & 1, std::memory_order_relaxed);
    if (build::current().video == qilin::Video::Pal && ((display ^ g_committed_display) & 0x40))
        g_game_set_eurgb60.store((display >> 6) & 1, std::memory_order_relaxed);
    g_committed_flags = flags;
    g_committed_display = display;
}
void lock_sram(Cpu& c, uint32_t part) {  // -> the SRAM, or NULL while it's locked; interrupts stay off until the unlock
    if (rt::peek32(kSramLocked)) {
        c.r[3] = 0;
        return;
    }
    rt::poke32(kSramEnabled, interrupts_enabled());
    set_interrupts_enabled(false);
    rt::poke32(kSramLocked, 1);
    c.r[3] = kSram + part;
}
void unlock_sram(Cpu& c, bool commit, uint32_t part) {  // -> written (always: there's no chip to wait for)
    if (commit && part == 0) commit_settings();
    rt::poke32(kSramLocked, 0);
    set_interrupts_enabled(rt::peek32(kSramEnabled) != 0);
    deliver_interrupts(c);
    c.r[3] = 1;
}
// OSFont reads Yay0 images from the boot ROM. Use Dolphin's replacement images and zero-fill
// the space between each image and the end of its ROM window.
void __OSReadROM(Cpu& c) {
    constexpr uint32_t kJapaneseStart = 0x1AFF00u, kWesternStart = 0x1FCF00u, kWesternEnd = 0x1FFF00u;
    const uint32_t buffer = c.r[3], length = c.r[4], offset = c.r[5];
    const bool japanese = offset < kWesternStart;
    const uint32_t start = japanese ? kJapaneseStart : kWesternStart;
    const uint32_t end = japanese ? kWesternStart : kWesternEnd;
    if (offset < start || offset > end || length > end - offset)
        rt::fatal(&c, "__OSReadROM(%u bytes at %06X): the range is outside a font window", length, offset);
    const uint8_t* font = japanese ? kJapaneseFont : kWesternFont;
    const size_t size = japanese ? kJapaneseFontSize : kWesternFontSize;
    for (uint32_t i = 0; i < length; ++i) {
        const uint32_t at = offset - start + i;
        rt::poke8(buffer + i, at < size ? font[at] : 0);
    }
    c.r[3] = 1;
}
void __OSLockSram(Cpu& c) { lock_sram(c, 0); }
void __OSLockSramEx(Cpu& c) { lock_sram(c, 0x14); }
void __OSUnlockSram(Cpu& c) { unlock_sram(c, c.r[3] != 0, 0); }
void __OSUnlockSramEx(Cpu& c) { unlock_sram(c, c.r[3] != 0, 0x14); }
void __OSSyncSram(Cpu& c) { c.r[3] = 1; }
uint8_t sram_flags() { return *rt::guest_ptr(kSramFlags); }
void set_sram_flag(uint32_t address, uint8_t bit, bool on) {
    const uint8_t was = *rt::guest_ptr(address);
    const uint8_t now = static_cast<uint8_t>((was & ~bit) | (on ? bit : 0));
    if (now == was) return;
    rt::poke8(address, now);
    commit_settings();
}
void OSGetSoundMode(Cpu& c) { c.r[3] = (sram_flags() & 0x04) ? 1 : 0; }  // 0 mono, 1 stereo
void OSSetSoundMode(Cpu& c) { set_sram_flag(kSramFlags, 0x04, c.r[3] & 1); }
void OSGetProgressiveMode(Cpu& c) { c.r[3] = sram_flags() >> 7; }
void OSSetProgressiveMode(Cpu& c) {
    set_sram_flag(kSramFlags, 0x80, c.r[3] & 1);  // (the game's own; progressive scan is set at every start anyway: vi.cpp)
}
void OSGetEuRgb60Mode(Cpu& c) { c.r[3] = (*rt::guest_ptr(kSramDisplay) >> 6) & 1; }
void OSSetEuRgb60Mode(Cpu& c) { set_sram_flag(kSramDisplay, 0x40, c.r[3] & 1); }
void OSGetLanguage(Cpu& c) { c.r[3] = *rt::guest_ptr(kSram + 0x12); }  // PAL's (builds.hpp has the codes)
void OSSetLanguage(Cpu& c) {  // (for this run: the player's choice is in the settings)
    if (*rt::guest_ptr(kSram + 0x12) == static_cast<uint8_t>(c.r[3])) return;
    rt::poke8(kSram + 0x12, static_cast<uint8_t>(c.r[3]));
    commit_settings();
}
void OSGetWirelessID(Cpu& c) { c.r[3] = rt::peek16(kSram + 0x30 + 2 * (c.r[3] & 3)); }  // (channel)
void OSSetWirelessID(Cpu& c) { rt::poke16(kSram + 0x30 + 2 * (c.r[3] & 3), static_cast<uint16_t>(c.r[4])); }

// ---- start-up
void DBInit(Cpu&) {}  // no debugger

bool g_enabled = false;         // interrupts: one flag, as MSR[EE] is (os.hpp)
uint32_t g_mask = 0xFFFFFFFFu;  // the OS's interrupt mask (the two words in low memory, ORed): all masked until OSInit
void set_mask(uint32_t user) {
    rt::poke32(kUserMask, user);
    g_mask = user | rt::peek32(kOsMask);
    dsp_interrupt_enables(g_mask);
}

// What a restart keeps of memory (OSReboot.c): the game names a range before OSResetSystem, and
// the program started next finds its bytes in place and asks where they are. Super Monkey
// Ball 2's and F-Zero's SDKs clear the arena around it (ClearArena).
uint32_t g_keep_start = 0, g_keep_end = 0;
constexpr uint32_t kKeepLimit = 8192;  // (an environment variable carries it: restart.cpp)
void OSSetSaveRegion(Cpu& c) { g_keep_start = c.r[3], g_keep_end = c.r[4]; }
void OSGetSaveRegion(Cpu& c) {  // (start*, end*): 0 and 0 after a cold boot
    const ResetHandover& h = reset_handover();
    rt::write32(c, c.r[3], h.region_start);
    rt::write32(c, c.r[4], h.region_start ? h.region_start + static_cast<uint32_t>(h.region.size()) : 0);
}

// OSInit, in its order, less what only the hardware needs: the performance
// counters, exception vectors, caches and memory protection. (SMB 800C17D4,
// SMB2 8000C00C, GX 8000A3B0, AX 80186858.)
void OSInit(Cpu& c) {  // once: the game calls it again
    static bool done = false;
    if (done) return;
    done = true;
    const uint32_t arena_lo = build::at("__OSArenaLo"), arena_hi = build::at("__OSArenaHi");
    if (const uint32_t start_time = build::find("__OSStartTime")) {  // (system time: the offset is 0)
        const uint64_t start = time_base();
        rt::poke32(start_time, static_cast<uint32_t>(start >> 32));
        rt::poke32(start_time + 4, static_cast<uint32_t>(start));
    }
    set_interrupts_enabled(false);
    rt::poke32(build::at("BootInfo"), 0x80000000u);
    // BI2, where the apploader left it: the debug flag and the pad specification.
    const uint32_t bi2 = rt::peek32(0x800000F4u);
    if (!bi2) rt::fatal(&c, "OSInit: no BI2 in low memory (boot.cpp places it)");
    const uint32_t debug_flag = rt::peek32(bi2 + 0x0C);
    if (debug_flag >= 2) rt::fatal(&c, "OSInit: BI2's debug flag is %u, a development console's with a debug monitor: not modelled", debug_flag);
    rt::poke32(build::at("BI2DebugFlag"), bi2 + 0x0C);
    rt::poke32(build::at("__PADSpec"), rt::peek32(bi2 + 0x24));
    if (sdk().init_starts_drive) {  // (their low bytes, for a program started without BI2)
        rt::poke8(0x800030E8u, static_cast<uint8_t>(debug_flag));
        rt::poke8(0x800030E9u, static_cast<uint8_t>(rt::peek32(bi2 + 0x24)));
    }
    // The arena: from low memory, or, where it gives none, from the end of the main stack
    // (without a debug monitor, whose own stack would lie between).
    const uint32_t lo = rt::peek32(0x80000030u), hi = rt::peek32(0x80000034u);
    rt::poke32(arena_lo, lo ? lo : (build::at("_stack_addr") + 31) & ~31u);
    rt::poke32(arena_hi, hi ? hi : 0x81700000u);
    // __OSInterruptInit: no handlers, everything masked.
    std::memset(rt::guest_ptr(kInterruptTable), 0, 32 * 4);
    rt::poke32(kUserMask, 0);
    rt::poke32(kOsMask, 0);
    set_mask(0xFFFFFFE0u);
    rt::call(c, build::at("EXIInit"));
    rt::call(c, build::at("SIInit"));
    init_sram();
    // __OSThreadInit is init_threads (threads.cpp), done before the game starts.
    rt::call(c, build::at("__OSInitAudioSystem"));  // lifted: it runs a stub program on the DSP (dsp.cpp) and resets it
    rt::log("OSInit: Dolphin OS, console type %08X, %u MB, arena %08X-%08X", rt::peek32(0x8000002Cu), rt::peek32(0x80000028u) >> 20,
            rt::peek32(arena_lo), rt::peek32(arena_hi));
    if (!sdk().init_starts_drive) {
        set_interrupts_enabled(true);
        return;
    }
    // ClearArena: zeroed, but for what a restart was asked to keep.
    std::memset(rt::guest_ptr(rt::peek32(arena_lo)), 0, rt::peek32(arena_hi) - rt::peek32(arena_lo));
    if (const ResetHandover& h = reset_handover(); h.region_start) {
        const uint32_t size = static_cast<uint32_t>(h.region.size());
        if (h.region_start < rt::peek32(arena_lo) || size > kKeepLimit || h.region_start + size > 0x80000000u + rt::peek32(0x80000028u))
            rt::fatal(&c, "OSInit: a restart kept %u bytes at %08X, outside the arena", size, h.region_start);
        std::memcpy(rt::guest_ptr(h.region_start), h.region.data(), size);
    }
    set_interrupts_enabled(true);  // as OSInit does before DVDInit
    rt::call(c, build::at("DVDInit"));
    // The drive's device code, with the top bit. A GameCube's OSInit asks the drive (its callback
    // stores the inquiry's word at +2: a retail drive answers 0). F-Zero AX's has the SDK's
    // Triforce flag (80443378) set in its data, and stores 9000 without asking (80186BD4).
    rt::poke16(0x800030E6u, build::current().triforce() ? 0x9000 : 0x8000);
}

void OSGetConsoleType(Cpu& c) {
    const uint32_t type = rt::peek32(0x8000002Cu);
    c.r[3] = type ? type : 0x10000002u;
}

// The disc interface's configuration register: 1 on a console, FF where a development board
// has no drive. The EXI and debugger libraries ask only whether it is FF.
void __OSGetDIConfig(Cpu& c) { c.r[3] = 1; }
void OSGetPhysicalMemSize(Cpu& c) { c.r[3] = rt::peek32(0x80000028u); }
void OSGetConsoleSimulatedMemSize(Cpu& c) { c.r[3] = rt::peek32(0x800000F0u); }

// The debug serial port (EXI's UART), where the C library's console output
// (OSReport, printf) goes. A retail console has none and the output is lost;
// here it's the game's own log, kept as lines with a prefix.
std::string g_console;
void InitializeUART(Cpu& c) { c.r[3] = 0; }  // (baud) -> 0: ready
void WriteUARTN(Cpu& c) {                    // (buffer, count) -> 0
    g_console.append(reinterpret_cast<const char*>(rt::guest_ptr(c.r[3])), c.r[4]);
    for (size_t nl; (nl = g_console.find('\n')) != std::string::npos; g_console.erase(0, nl + 1)) {
        std::string line = g_console.substr(0, nl);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        rt::log("game: %s", line.c_str());
    }
    c.r[3] = 0;
}

void OSRegisterVersion(Cpu& c) { rt::log("%s", reinterpret_cast<const char*>(rt::guest_ptr(c.r[3]))); }

void OSPanic(Cpu& c) {  // OSPanic(file, line, format, ...): the format isn't expanded
    rt::fatal(&c, "OSPanic in %s:%u: %s", reinterpret_cast<const char*>(rt::guest_ptr(c.r[3])), c.r[4],
              reinterpret_cast<const char*>(rt::guest_ptr(c.r[5])));
}


// ---- error handlers (crash screens for CPU exceptions): kept in the OS's
// own table, never called; a fault in the guest stops the runtime with its
// own report. A handler for floating-point exceptions (16) makes the OS turn
// them on in every thread's context: lifted code raises none, so that's only said.
void OSSetErrorHandler(Cpu& c) {  // (error, handler) -> the previous handler
    const uint32_t e = c.r[3] & 0xFFFFu;
    if (e >= sdk().error_handlers) rt::fatal(&c, "OSSetErrorHandler for error %u: this SDK has %u", e, sdk().error_handlers);
    const uint32_t table = build::at("__OSErrorTable");
    const uint32_t was = rt::peek32(table + 4 * e);
    rt::poke32(table + 4 * e, c.r[4]);
    if (e == 16 && c.r[4] && !was)
        rt::log("the game installs a handler for floating-point exceptions (enable bits %02X): none are raised here",
                rt::peek32(build::at("__OSFpscrEnableBits")) & 0xF8u);
    c.r[3] = was;
}

// ---- CPU registers (base)
uint32_t g_hid2 = 0xA0000000u;  // load/store quantised and paired singles on (__OSPSInit)
uint32_t g_msr = 0x00002032u;   // FP available, the rest as the OS runs; EE is g_enabled
void PPCMfmsr(Cpu& c) { c.r[3] = g_msr | (g_enabled ? 0x8000u : 0); }
void PPCMtmsr(Cpu& c) {
    g_msr = c.r[3] & ~0x8000u;
    g_enabled = (c.r[3] & 0x8000u) != 0;
    deliver_interrupts(c);
}
void PPCSync(Cpu&) {}
void PPCHalt(Cpu&) {  // where exit() ends
    rt::log("the game exited");
    before_exit();
    qilin::rt::flush_log();
    std::fflush(nullptr);
    std::_Exit(0);  // other guest threads are parked on host threads: no static destructors
}
void PPCMfhid2(Cpu& c) { c.r[3] = g_hid2; }
void PPCMthid2(Cpu& c) { g_hid2 = c.r[3]; }
// The performance counters, which the games' own profilers program and read: they hold what was
// written and never count here, so a profiler's every measurement is 0.
uint32_t g_counters[4] = {};
template <unsigned N>
void PPCMfpmc(Cpu& c) { c.r[3] = g_counters[N - 1]; }
template <unsigned N>
void PPCMtpmc(Cpu& c) { g_counters[N - 1] = c.r[3]; }

// ---- interrupts
std::deque<std::function<void(Cpu&)>> g_pending;
struct Timer {
    std::function<void()> poll;
    std::function<uint64_t()> deadline;
    bool exact;
};
std::vector<Timer> g_timers;
bool g_in_interrupt = false;
void OSDisableInterrupts(Cpu& c) {
    c.r[3] = g_enabled;
    g_enabled = false;
}
void OSEnableInterrupts(Cpu& c) {
    const bool was = g_enabled;
    g_enabled = true;
    deliver_restored(c);
    c.r[3] = was;
}
void OSRestoreInterrupts(Cpu& c) {
    const bool was = g_enabled;
    g_enabled = c.r[3] != 0;
    deliver_restored(c);
    c.r[3] = was;
}

// ---- interrupt handlers, by the OS's numbering (__OSDispatchInterrupt): 0-4 memory protection, 5 audio DMA, 6 ARAM, 7 DSP, 8 audio
// streaming, 9-16 EXI (three for each of channels 0 and 1, two for channel
// 2), 17 CP, 18 PE token, 19 PE finish, 20 SI, 21 DVD, 22 the reset switch, 23
// PI error, 24 VI, 25 debugger, 26 high-speed port. The table is the OS's own,
// in low memory; a mask bit per interrupt, bit 31 for interrupt 0.
void __OSSetInterruptHandler(Cpu& c) {  // (interrupt, handler) -> the previous handler
    const uint32_t n = c.r[3] & 0xFFFFu;
    if (n >= 32) rt::fatal(&c, "__OSSetInterruptHandler(%u)", n);
    const uint32_t was = rt::peek32(kInterruptTable + 4 * n);
    rt::poke32(kInterruptTable + 4 * n, c.r[4]);
    c.r[3] = was;
}
void __OSGetInterruptHandler(Cpu& c) {
    const uint32_t n = c.r[3] & 0xFFFFu;
    c.r[3] = n < 32 ? rt::peek32(kInterruptTable + 4 * n) : 0;
}
// The OS keeps the devices' own enables in step with its mask: for the DSP
// group (5 audio DMA, 6 ARAM, 7 DSP) those are bits of the DSP control register.
void __OSMaskInterrupts(Cpu& c) {  // (mask) -> the mask before
    const uint32_t was = rt::peek32(kUserMask);
    set_mask(was | c.r[3]);
    c.r[3] = was;
}
uint32_t g_held = 0;  // raised while masked: the hardware's line stays up, so they arrive when unmasked
void __OSUnmaskInterrupts(Cpu& c) {
    const uint32_t was = rt::peek32(kUserMask);
    set_mask(was & ~c.r[3]);
    for (uint32_t due = g_held & ~g_mask, n = 0; due; ++n)
        if (due & (0x80000000u >> n)) {
            due &= ~(0x80000000u >> n), g_held &= ~(0x80000000u >> n);
            raise_interrupt(n);
        }
    c.r[3] = was;
}

// ---- contexts: the guest's thread switching is native, so only the words in
// low memory are left, which lifted interrupt handlers set around their callbacks.
void OSSetCurrentContext(Cpu& c) {
    rt::poke32(kCurrentContext, c.r[3]);
    rt::poke32(kCurrentContextPhysical, c.r[3] & 0x3FFFFFFFu);
}
void OSGetCurrentContext(Cpu& c) { c.r[3] = rt::peek32(kCurrentContext); }
void OSClearContext(Cpu& c) {  // mode and state (+0x1A0, +0x1A2); it no longer owns the FPU
    rt::poke16(c.r[3] + 0x1A0, 0);
    rt::poke16(c.r[3] + 0x1A2, 0);
    if (rt::peek32(kFpuContext) == c.r[3]) rt::poke32(kFpuContext, 0);
}
void OSGetStackPointer(Cpu& c) { c.r[3] = c.r[1]; }

// The write-gather pipe's address register: writing it resets the pipe, as on
// the hardware (Dolphin: GPFifo::ResetGatherPipe).
void (*g_wpar_reset)() = nullptr;
void PPCMtwpar(Cpu&) {
    if (g_wpar_reset) g_wpar_reset();
}


// ---- the locked cache: 16 KB at 0xE0000000 (the runtime backs it). Its DMA
// is a copy, done at once, so there's never a queue to wait for. Enabling it
// sets HID2's LCE bit, as PPCMfhid2 reads it. (Lifted code that reads HID2 with an instruction
// of its own is answered from Cpu::hid2 instead, where it stays clear.)
constexpr uint32_t kHid2Lce = 0x10000000u;
// The CPU's caches aren't modelled: memory is what every device sees at once. But dropping them
// over a range says that the game is about to read what a device wrote there, which matters for
// what the GPU copied (texture.hpp).
void DCInvalidateRange(Cpu& c) { gx::cpu_cache_dropped(c.r[3], c.r[4]); }

constexpr uint32_t kLockedCache = 0xE0000000u, kLockedCacheSize = 16u << 10;
// One DMA of up to 128 blocks of 32 bytes (0 means 128) between memory (its physical address,
// whichever alias the caller has) and the locked cache.
void locked_cache_dma(Cpu& c, bool store) {  // LCStoreBlocks(memory, locked, blocks); LCLoadBlocks(locked, memory, blocks)
    const uint32_t memory = (store ? c.r[3] : c.r[4]) & 0x1FFFFFE0u, locked = (store ? c.r[4] : c.r[3]) & ~31u;
    const uint32_t blocks = c.r[5] & 0x7Fu, bytes = 32 * (blocks ? blocks : 128);
    if (memory + bytes > rt::peek32(0x80000028u) || locked < kLockedCache || locked - kLockedCache + bytes > kLockedCacheSize)
        rt::fatal(&c, "a locked cache transfer out of range (%s memory %08X, locked %08X, %u bytes)", store ? "to" : "from", memory, locked, bytes);
    uint8_t* const m = rt::guest_ptr(0x80000000u + memory);
    uint8_t* const l = rt::guest_ptr(locked);
    std::memcpy(store ? m : l, store ? l : m, bytes);
}
void LCStoreBlocks(Cpu& c) { locked_cache_dma(c, true); }
void LCLoadBlocks(Cpu& c) { locked_cache_dma(c, false); }
void LCEnable(Cpu&) { g_hid2 |= kHid2Lce; }
void LCDisable(Cpu&) { g_hid2 &= ~kHid2Lce; }

// PPCMfwpar: the gather pipe's address, and whether anything is still in it (bit 0): never.
void PPCMfwpar(Cpu& c) { c.r[3] = 0x0C008000u; }

// ---- time: the time base counts at a quarter of the bus clock, from 1 January 2000 (time_base).
void OSGetTime(Cpu& c) {
    const uint64_t t = time_base();
    c.r[3] = static_cast<uint32_t>(t >> 32);
    c.r[4] = static_cast<uint32_t>(t);
}
void OSGetTick(Cpu& c) { c.r[3] = static_cast<uint32_t>(time_base()); }
void __OSGetSystemTime(Cpu& c) {  // the time base plus the offset in low memory (0 since boot)
    const uint64_t t = time_base() + (uint64_t{rt::peek32(kSystemTimeOffset)} << 32 | rt::peek32(kSystemTimeOffset + 4));
    c.r[3] = static_cast<uint32_t>(t >> 32);
    c.r[4] = static_cast<uint32_t>(t);
}

// OSTicksToCalendarTime(ticks (r3:r4), OSCalendarTime* (r5)): the time base
// (from 1 January 2000) as a date. OSCalendarTime is ten words: sec, min,
// hour, mday (1-31), mon (0-11), year, wday (0 = Sunday), yday (0-365), msec,
// usec.
void OSTicksToCalendarTime(Cpu& c) {
    const int64_t ticks = static_cast<int64_t>(uint64_t(c.r[3]) << 32 | c.r[4]);
    const uint32_t td = c.r[5];
    constexpr int64_t kPerSecond = int64_t(kTimerHz), kPerDay = kPerSecond * 86400;
    int64_t days = ticks / kPerDay, rest = ticks % kPerDay;
    if (rest < 0) rest += kPerDay, --days;
    const int64_t secs = rest / kPerSecond, sub = rest % kPerSecond;
    const int64_t z = days + days_from_civil(2000, 1, 1);
    int64_t year;
    unsigned mon, mday;
    civil_from_days(z, year, mon, mday);
    const auto put = [&](unsigned field, int64_t v) { rt::poke32(td + 4 * field, static_cast<uint32_t>(v)); };
    put(0, secs % 60);
    put(1, secs / 60 % 60);
    put(2, secs / 3600);
    put(3, mday);
    put(4, mon - 1);
    put(5, year);
    put(6, ((z % 7) + 11) % 7);  // 1970-01-01 was a Thursday
    put(7, z - days_from_civil(year, 1, 1));
    put(8, sub * 1000 / kPerSecond);
    put(9, sub * 1000000 / kPerSecond % 1000);
}

// ---- reset. The game registers functions to run before a reset
// (OSRegisterResetFunction: an OSResetFunctionInfo is the function at +0 and
// its priority at +4); OSResetSystem calls each with FALSE until
// all return TRUE, then each with TRUE, and resets. Here a hot reset or a
// restart starts the program again; a reset to the console's menu closes it.
std::vector<uint32_t> g_reset_functions;  // guest OSResetFunctionInfo, by priority
void OSRegisterResetFunction(Cpu& c) {
    const uint32_t info = c.r[3], priority = rt::peek32(info + 4);
    if (std::ranges::find(g_reset_functions, info) != g_reset_functions.end()) return;  // (the OS's list would loop)
    auto at = g_reset_functions.begin();
    while (at != g_reset_functions.end() && rt::peek32(*at + 4) <= priority) ++at;
    g_reset_functions.insert(at, info);
}
bool call_reset_functions(Cpu& c, bool final) {
    bool all = true;
    for (const uint32_t info : std::vector(g_reset_functions)) {
        c.r[3] = final;
        rt::call(c, rt::peek32(info));
        if (!c.r[3]) all = false;
    }
    return all;
}
[[noreturn]] void leave(const char* why) {
    rt::log("the game chose %s: closing", why);
    before_exit();
    qilin::rt::flush_log();
    std::fflush(nullptr);
    std::_Exit(0);  // guest threads are parked on host threads: no static destructors
}
void OSResetSystem(Cpu& c) {  // (reset: 0 restart, 1 hot reset, 2 shutdown; resetCode; forceMenu)
    const uint32_t reset = c.r[3], code = c.r[4], menu = c.r[5];
    if (reset > 2) rt::fatal(&c, "OSResetSystem(%u, %08X, %u): unknown kind of reset", reset, code, menu);
    const Cpu saved = c;
    // As the OS's first call: no other thread runs while the reset functions
    // do, though interrupts come (what they wait for), at a lifted loop too.
    rt::call(c, build::at("OSDisableScheduler"));
    // Given ten seconds of the game's time, not a count of waits: each wait ends at the next timer's
    // deadline, which can be microseconds away (the audio counter's steps, dsp.cpp), so ten thousand
    // of them could pass in a fraction of a second on one machine and not on another.
    const uint64_t give_up = time_base() + 10 * kTimerHz;
    while (!call_reset_functions(c, false)) {
        if (time_base() >= give_up) rt::fatal(&c, "OSResetSystem: a reset function never says it's ready (10 s)");
        poll_loop(c);  // what it waits for arrives as an interrupt
    }
    // A memory card write still under way (committed when its time is up, card.cpp) is let finish,
    // as the SDK's own card reset function would have it (CARDInit's, which card.cpp's replaces):
    // reset during "Saving..." lost the save. (A write takes a second or so.)
    // (Up to ten seconds of the game's time, as above: ten thousand waits could be over before the
    // write, the reset then cutting the save short, wherever the next deadline was close.)
    for (const uint64_t card_give_up = time_base() + 10 * kTimerHz; card_busy() && time_base() < card_give_up;) poll_loop(c);
    set_interrupts_enabled(false);
    call_reset_functions(c, true);
    c = saved;
    if (reset == 1 && menu) leave("the console's menu");
    // A shutdown: the OS ends the other threads and returns to the caller, with nothing left to run.
    if (reset == 2) leave("to shut down");
    rt::log("the game chose to reset (code %08X): starting again", code);
    // What the program started next sees: after a restart 80000000, after a hot reset the code
    // given (the reset register keeps 29 bits of it).
    ResetHandover h;
    h.code = reset == 0 ? 0x80000000u : code & 0x1FFFFFFFu;
    if (reset == 0 && g_keep_start) {
        const uint32_t size = g_keep_end - g_keep_start;
        if (g_keep_end < g_keep_start || size > kKeepLimit)
            rt::fatal(&c, "OSResetSystem: the game asks for %08X-%08X to be kept over the reset: more than the %u bytes modelled", g_keep_start,
                      g_keep_end, kKeepLimit);
        h.region_start = g_keep_start;
        h.region.assign(rt::guest_ptr(g_keep_start), rt::guest_ptr(g_keep_start) + size);
    }
    hand_over_reset(h);
    qilin::rt::flush_log();
    std::fflush(nullptr);
    restart_program();
}
void OSGetResetCode(Cpu& c) { c.r[3] = reset_handover().code; }  // 0: a cold boot
// The reset switch: the host says when it's held (os.hpp's g_reset_button).
void OSGetResetButtonState(Cpu& c) { c.r[3] = g_reset_button.load(std::memory_order_relaxed) ? 1 : 0; }

// ---- F-Zero's own start-up (mmu.c) ---------------------------------------------------------

// The page table F-Zero GX and AX set up at the arena's end, and the words describing it, which
// follow one another alike in both. Every address the games use otherwise goes through the block
// address registers, not through it: on a console with 24 MB it holds no page until GX's main
// module maps one window (game_MapPages, below). With more memory (bit 3 of the game's memory flags) it maps all of it: stop here.
// game_PageTableWords: the table's address, whether it's set up, its size, its groups, ...
// F-Zero GX makes a code to show the player out of the processor's serial number, which every
// console has its own of. This port has none to give: one number, the same everywhere.
void game_ConsoleId(Cpu& c) { c.r[3] = 1; }

void game_PageTableInit(Cpu& c) {
    const uint32_t flags = rt::peek32(build::at("game_MemoryFlags"));
    if (flags & 8) rt::fatal(&c, "game_PageTableInit: the game wants its memory mapped by pages (flags %08X), which isn't modelled", flags);
    constexpr uint32_t kSize = 0x40000u, kGroups = kSize / 64;
    const uint32_t arena_hi = build::at("__OSArenaHi"), table = (rt::peek32(arena_hi) - kSize) & ~(kSize - 1);
    if (table < rt::peek32(build::at("__OSArenaLo"))) rt::fatal(&c, "game_PageTableInit: no room for the page table in the arena");
    rt::poke32(arena_hi, table);
    std::memset(rt::guest_ptr(table), 0, kSize);
    const uint32_t w = build::at("game_PageTableWords");
    rt::poke32(w, (table & 0x0FFFFFFFu) | 0xC0000000u);
    rt::poke32(w + 4, 1);
    rt::poke32(w + 8, kSize);
    rt::poke32(w + 0xC, kGroups);
    rt::poke32(w + 0x10, 0);
    rt::poke16(w + 0x14, 0xFFFF);
    rt::poke16(w + 0x16, 0);
}

// F-Zero GX's main module maps one window of pages outside MEM1, onto a table it keeps in MEM1: it
// fills the table in through MEM1, calls game_ProtectPages on it, and from then on reads it through
// the window. The host can't give 4 KB pages two addresses everywhere (its own can be larger), so
// the window is a copy, taken when it's mapped and again when the table is protected. It can't be
// written: that would have to change the table too, and stops the game instead.
constexpr uint32_t kPage = 0x1000u;
struct PageWindow {
    uint32_t at = 0, from = 0, size = 0;
} g_window;

void copy_window(Cpu& c) {
    if (!rt::set_guest_writable(g_window.at, g_window.size, true)) rt::fatal(&c, "cannot write the pages mapped at %08X", g_window.at);
    std::memcpy(rt::guest_ptr(g_window.at), rt::guest_ptr(g_window.from), g_window.size);
    if (!rt::set_guest_writable(g_window.at, g_window.size, false)) rt::fatal(&c, "cannot protect the pages mapped at %08X", g_window.at);
}

// (address, the memory it shows, bytes, ...)
void game_MapPages(Cpu& c) {
    const uint32_t at = c.r[3], from = (c.r[4] & 0x0FFFFFFFu) | 0x80000000u, bytes = c.r[5];
    const uint64_t size = (uint64_t{bytes} + kPage - 1) & ~uint64_t{kPage - 1};
    if (at % kPage || from % kPage || size == 0 || from - 0x80000000u + size > 0x01800000u || at + size > 0x80000000u ||
        (g_window.size && (g_window.at != at || g_window.size != size)))
        rt::fatal(&c, "game_MapPages: %u bytes of %08X mapped at %08X, which isn't modelled (one window below 80000000, onto whole pages of MEM1, is)",
                  bytes, c.r[4], at);
    if (!g_window.size && !rt::back_guest(at, static_cast<uint32_t>(size))) rt::fatal(&c, "cannot back the pages mapped at %08X", at);
    g_window = {at, from, static_cast<uint32_t>(size)};
    copy_window(c);
}

// (address, bytes, whether to make them read-only): MEM1's addresses don't go through the page
// table, so for them it changes nothing on a console. Here it says the window's table is complete.
void game_ProtectPages(Cpu& c) {
    const uint32_t at = c.r[3] & ~(kPage - 1), bytes = c.r[4];
    const auto overlaps = [&](uint32_t start) { return at < uint64_t{start} + g_window.size && start < uint64_t{at} + bytes; };
    if (g_window.size && overlaps(g_window.at) && c.r[5] == 0)
        rt::fatal(&c, "game_ProtectPages: the pages mapped at %08X made writable, which isn't modelled", g_window.at);
    if (g_window.size && (overlaps(g_window.at) || overlaps(g_window.from))) copy_window(c);
}

const build::Native kReplacements[] = {
    // db.c
    {"DBInit", DBInit},
    {"DBPrintf", nothing},
    // OS.c
    {"OSInit", OSInit},
    {"OSGetConsoleType", OSGetConsoleType},
    {"OSRegisterVersion", OSRegisterVersion},
    {"__OSGetDIConfig", __OSGetDIConfig},
    // OSMemory.c
    {"OSGetPhysicalMemSize", OSGetPhysicalMemSize},
    {"OSGetConsoleSimulatedMemSize", OSGetConsoleSimulatedMemSize},
    // EXIUart.c and the debugger's console behind MSL's __write_console
    {"InitializeUART", InitializeUART},
    {"WriteUARTN", WriteUARTN},
    {"__TRK_write_console", returns_zero, "__TRK_write_console (no debugger)"},
    {"__read_console", returns_one, "__read_console (no debugger: an I/O error)"},  // stdin's read procedure, in MSL's FILE tables
    // OSError.c (OSReport and OSFont.c are lifted: the console output, and drawing with the IPL font)
    {"OSPanic", OSPanic},
    {"OSSetErrorHandler", OSSetErrorHandler},
    // PPCArch.c
    {"PPCMfmsr", PPCMfmsr},
    {"PPCMtmsr", PPCMtmsr},
    {"PPCSync", PPCSync},
    {"PPCHalt", PPCHalt},
    {"PPCMfhid2", PPCMfhid2},
    {"PPCMthid2", PPCMthid2},
    {"PPCMtwpar", PPCMtwpar},
    // F-Zero's own
    {"game_PageTableInit", game_PageTableInit},
    {"game_MapPages", game_MapPages},
    {"game_ProtectPages", game_ProtectPages},
    {"game_ConsoleId", game_ConsoleId},
    {"game_BootBusyLoop", nothing},  // (GX's 80005E0C: loops that only take time)
    {"PPCMfwpar", PPCMfwpar},
    {"PPCMtmmcr0", nothing},
    {"PPCMtmmcr1", nothing},
    {"PPCMfpmc1", PPCMfpmc<1>},
    {"PPCMfpmc2", PPCMfpmc<2>},
    {"PPCMfpmc3", PPCMfpmc<3>},
    {"PPCMfpmc4", PPCMfpmc<4>},
    {"PPCMtpmc1", PPCMtpmc<1>},
    {"PPCMtpmc2", PPCMtpmc<2>},
    {"PPCMtpmc3", PPCMtpmc<3>},
    {"PPCMtpmc4", PPCMtpmc<4>},
    // OSInterrupt.c
    {"OSDisableInterrupts", OSDisableInterrupts},
    {"OSEnableInterrupts", OSEnableInterrupts},
    {"OSRestoreInterrupts", OSRestoreInterrupts},
    {"__OSSetInterruptHandler", __OSSetInterruptHandler},
    {"__OSGetInterruptHandler", __OSGetInterruptHandler},
    {"__OSMaskInterrupts", __OSMaskInterrupts},
    {"__OSUnmaskInterrupts", __OSUnmaskInterrupts},
    // OSCache.c
    {"DCEnable", nothing},
    {"DCInvalidateRange", DCInvalidateRange},
    {"DCFlushRange", nothing},
    {"DCStoreRange", nothing},
    {"DCFlushRangeNoSync", nothing},
    {"DCStoreRangeNoSync", nothing},
    {"ICInvalidateRange", nothing},
    {"ICFlashInvalidate", nothing},
    {"ICEnable", nothing},
    {"LCEnable", LCEnable},
    {"LCDisable", LCDisable},
    {"LCLoadBlocks", LCLoadBlocks},
    {"LCStoreBlocks", LCStoreBlocks},
    {"LCQueueWait", nothing},
    // OSContext.c
    {"OSSetCurrentContext", OSSetCurrentContext},
    {"OSGetCurrentContext", OSGetCurrentContext},
    {"OSGetStackPointer", OSGetStackPointer},
    {"OSClearContext", OSClearContext},
    // OSReboot.c, OSReset.c, OSResetSW.c
    {"OSGetSaveRegion", OSGetSaveRegion},
    {"OSSetSaveRegion", OSSetSaveRegion},
    {"OSRegisterResetFunction", OSRegisterResetFunction},
    {"OSResetSystem", OSResetSystem},
    {"OSGetResetCode", OSGetResetCode},
    {"OSGetResetButtonState", OSGetResetButtonState},
    // Only a call of the one above. Super Monkey Ball 2's lies in its replaced range; F-Zero GX's
    // is lifted (8000F5F0), so its tables say nothing of it.
    {"OSGetResetSwitchState", OSGetResetButtonState, nullptr, true},
    // OSRtc.c
    {"__OSReadROM", __OSReadROM},
    {"__OSLockSram", __OSLockSram},
    {"__OSLockSramEx", __OSLockSramEx},
    {"__OSUnlockSram", __OSUnlockSram},
    {"__OSUnlockSramEx", __OSUnlockSramEx},
    {"__OSSyncSram", __OSSyncSram},
    {"OSGetSoundMode", OSGetSoundMode},
    {"OSSetSoundMode", OSSetSoundMode},
    {"OSGetProgressiveMode", OSGetProgressiveMode},
    {"OSSetProgressiveMode", OSSetProgressiveMode},
    {"OSGetEuRgb60Mode", OSGetEuRgb60Mode},
    {"OSSetEuRgb60Mode", OSSetEuRgb60Mode},
    {"OSGetLanguage", OSGetLanguage},
    {"OSSetLanguage", OSSetLanguage},
    {"OSGetWirelessID", OSGetWirelessID},
    {"OSSetWirelessID", OSSetWirelessID},
    // OSTime.c
    {"OSGetTime", OSGetTime},
    {"OSGetTick", OSGetTick},
    {"__OSGetSystemTime", __OSGetSystemTime},
    {"OSTicksToCalendarTime", OSTicksToCalendarTime},
};

// OSGetFontEncode stays lifted with the rest of OSFont: it reads the TV format and VI's select
// register, which boot.cpp and hw.cpp answer as the console would.

// Each game's own code, read: OSCreateThread and __OSThreadInit (the idle thread's context lies
// one OSThread after the default thread) for the size; OSSetErrorHandler; OSInit.
constexpr SdkFacts kSdks[] = {
    {"GMBE8P", 0x310, 16, false},  // Super Monkey Ball, SDK of 2001
    {"GM2E8P", 0x310, 16, true},   // Super Monkey Ball 2, 2002
    {"GFZE01", 0x318, 17, true},   // F-Zero GX, 2003
    {"GFZJ8P", 0x318, 17, true},   // F-Zero AX, 2003, for the Triforce
    {"GEZE8P", 0x318, 17, true},   // the shape source, 2003: the tests' build
};

}  // namespace

const SdkFacts& sdk() {
    static const SdkFacts& facts = [&]() -> const SdkFacts& {
        const std::string_view id = build::current().disc_id;
        for (const SdkFacts& f : kSdks)
            if (f.disc_id == id && build::current().like.empty()) return f;  // (another revision's SDK may be another)
        static const SdkFacts read = sdk_of_code();
        rt::log("%s's SDK, by its code: an OSThread of %X bytes, %u error handlers, OSInit %s the drive", std::string(id).c_str(),
                read.thread_size, read.error_handlers, read.init_starts_drive ? "starts" : "doesn't start");
        return read;
    }();
    return facts;
}

// Each told by one instruction, alike in the games' own programs (looked at in all four):
//  - OSCreateThread clears the thread's two specific pointers, from +310, only where it has them;
//  - OSSetErrorHandler compares the error with 16, the floating-point one, only where there is one;
//  - OSInit calls DVDInit, or the game does.
// A routine the program doesn't contain says nothing: then it is the older SDK's.
SdkFacts sdk_of_code() {
    const auto any = [](std::string_view routine, auto is) {
        constexpr uint32_t kBlr = 0x4E800020u, kMost = 400;  // (OSInit is the longest: 250 or so)
        const uint32_t at = build::current().address(routine);
        for (uint32_t i = 0; at && i < kMost; ++i) {
            const uint32_t word = rt::peek32(at + 4 * i);
            if (is(word, at + 4 * i)) return true;
            if (word == kBlr) break;
        }
        return false;
    };
    const uint32_t drive = build::current().address("DVDInit");
    SdkFacts f{build::current().disc_id, 0x310, 16, false};
    if (any("OSCreateThread", [](uint32_t w, uint32_t) { return w >> 26 == 36 && (w & 0xFFFFu) == 0x310 && (w >> 16 & 31) != 1; })) f.thread_size = 0x318;
    if (any("OSSetErrorHandler", [](uint32_t w, uint32_t) { return (w & 0xFFE0FFFFu) == 0x28000010u; })) f.error_handlers = 17;
    f.init_starts_drive = any("OSInit", [&](uint32_t w, uint32_t at) {  // bl
        const uint32_t by = w & 0x03FFFFFCu;
        return drive && (w & 0xFC000003u) == 0x48000001u && at + (by & 0x02000000u ? by | 0xFC000000u : by) == drive;
    });
    return f;
}

void set_console(unsigned language, bool stereo, bool progressive, bool eurgb60) {
    // A language the disc hasn't (German on the USA disc) reads as its default.
    const qilin::Build& b = build::current();
    g_language = b.offers_language(language) ? language : b.default_language;
    g_stereo = stereo;
    // Progressive scan counts on an NTSC console, the 60 Hz mode on a PAL one.
    g_progressive = b.video == qilin::Video::Ntsc && progressive;
    g_eurgb60 = b.video == qilin::Video::Pal && eurgb60;
}

std::span<const rt::Provided> os_replacements() {
    static std::vector<rt::Provided> at;  // (the running build's addresses)
    return build::resolve(kReplacements, at);
}

void post_interrupt(std::function<void(Cpu&)> work) { g_pending.push_back(std::move(work)); }

bool call_interrupt_handler(Cpu& c, uint32_t n) {
    if (g_mask & (0x80000000u >> n)) return false;
    const uint32_t h = rt::peek32(kInterruptTable + 4 * n);
    // None installed: the OS's dispatcher returns from it, the interrupt dropped (it stopped the game).
    if (!h) {
        static uint32_t said = 0;
        if (!(said & (1u << n))) said |= 1u << n, rt::log("os: interrupt %u came with no handler installed: dropped, as the OS does", n);
        return true;
    }
    guest_callback(c, h, n, rt::peek32(kCurrentContext));
    return true;
}
void raise_interrupt(uint32_t n) {
    post_interrupt([n](Cpu& c) {
        if (!call_interrupt_handler(c, n)) g_held |= 0x80000000u >> n;  // masked: held until it's unmasked
    });
}
bool interrupts_enabled() { return g_enabled; }
uint32_t interrupt_mask() { return g_mask; }

namespace {
const auto g_boot = std::chrono::steady_clock::now();
// On the console the time base counts from 1 January 2000, 00:00 local time
// (the boot ROM sets it from the clock chip and SRAM's counter bias), so
// OSGetTime is the date.
// Here: the PC's local time at start-up, then a steady clock.
const uint64_t g_epoch = [] {
    const std::time_t now = std::time(nullptr);
    // (No local time for a clock it can't convert: time() failing, or a date MSVC refuses, as one
    // before 1970. The console's clock then starts at 2000, not a crash before the window opens.)
    const std::tm* const converted = now == std::time_t(-1) ? nullptr : std::localtime(&now);  // before any other thread
    if (!converted) return uint64_t{0};
    const std::tm local = *converted;
    const int64_t days = days_from_civil(local.tm_year + 1900, unsigned(local.tm_mon + 1), unsigned(local.tm_mday)) -
                         days_from_civil(2000, 1, 1);
    const int64_t seconds = days * 86400 + local.tm_hour * 3600 + local.tm_min * 60 + std::min(local.tm_sec, 59);
    return static_cast<uint64_t>(std::max<int64_t>(seconds, 0)) * kTimerHz;
}();
}  // namespace

// Days since 1970-01-01 of a date in the proleptic Gregorian calendar, and back
// (Howard Hinnant's algorithms: exact for every date, no tables).
int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}
void civil_from_days(int64_t z, int64_t& y, unsigned& m, unsigned& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y = static_cast<int64_t>(yoe) + era * 400 + (m <= 2);
}

namespace {
// The time base's clock: the host's, less the menu's pauses and the stretches
// the host didn't run us (guest_clock.hpp).
GuestClock g_clock;
[[maybe_unused]] const bool g_clock_logged = (g_clock.on_gap = [](int64_t gap_ns) {
    rt::log("the host's clock moved %.1f s with nothing of the game running (the PC asleep, or the program stopped): "
            "the game's clock goes on from where it was", double(gap_ns) / 1e9);
}, true);
double g_speed = 1.0;  // set_clock_speed (tests): the guest's clock against the host's
int64_t host_ns() noexcept {
    const int64_t ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - g_boot).count();
    return g_speed == 1.0 ? ns : int64_t(double(ns) * g_speed);
}
// A wait of `ns` of the guest's time, in the host's.
uint64_t host_wait(uint64_t ns) { return g_speed == 1.0 ? ns : uint64_t(double(ns) / g_speed); }
std::atomic<bool> g_pause_asked{false};  // for any reason below
bool g_menu_pause = false, g_background_pause = false, g_focus_pause = false;  // under g_pause_lock
// Never destroyed: a guest thread parked on them at exit (the window closed
// from the menu) would block glibc's pthread_cond_destroy (see gpu.cpp).
std::mutex& g_pause_lock = *new std::mutex;
std::condition_variable& g_pause_cv = *new std::condition_variable;
bool g_parked = false;  // under g_pause_lock
int64_t g_looked_ns = 0;  // steady clock, when the last look at the timers ended (0: none, or a pause since)
}  // namespace

uint64_t time_base() {
    return g_epoch + static_cast<uint64_t>(g_clock.read(host_ns)) * 81u / 2000u;  // 40.5 MHz
}
uint64_t calendar_lag_ticks() {
    const int64_t host = host_ns(), guest = g_clock.read([host] { return host; });
    return host > guest ? static_cast<uint64_t>(host - guest) * 81u / 2000u : 0;
}

void set_clock_speed(double speed) {
    g_speed = std::clamp(speed, 1.0, 16.0);  // (never slower: the clock must not go back)
    rt::log("the game's clock runs at %.2f times the host's (AVF_SPEED: tests only)", g_speed);
}

uint64_t steady_ns_at(uint64_t t) {
    int64_t since_boot = g_clock.host_at(static_cast<int64_t>((t - g_epoch) * 2000u / 81u));
    if (g_speed != 1.0) since_boot = int64_t(double(since_boot) / g_speed);
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(g_boot.time_since_epoch()).count() + since_boot);
}

namespace {
void ask_pause(bool& reason, bool on) {
    {
        std::lock_guard l(g_pause_lock);
        reason = on;
        g_pause_asked.store(g_menu_pause || g_background_pause || g_focus_pause, std::memory_order_relaxed);
    }
    g_pause_cv.notify_all();
}
}  // namespace

void request_pause(bool on) { ask_pause(g_menu_pause, on); }
void request_background_pause(bool on) { ask_pause(g_background_pause, on); }
void request_focus_pause(bool on) { ask_pause(g_focus_pause, on); }

bool game_parked() {
    std::lock_guard l(g_pause_lock);
    return g_parked;
}

void park_if_requested() {
    if (!g_pause_asked.load(std::memory_order_relaxed)) return;
    std::unique_lock l(g_pause_lock);
    const bool froze = g_clock.freeze(host_ns);  // the time base stands still meanwhile
    g_parked = true;
    g_pause_cv.wait(l, [] { return !g_pause_asked.load(std::memory_order_relaxed); });
    g_parked = false;
    g_looked_ns = 0;  // (the pause isn't a freeze)
    if (froze) g_clock.thaw(host_ns());
}

bool pause_asked() { return g_pause_asked.load(std::memory_order_relaxed); }
bool hold_clock() { return !pause_asked() && g_clock.freeze(host_ns); }
void release_clock() { g_clock.thaw(host_ns()); }

void add_timer_source(std::function<void()> poll, std::function<uint64_t()> deadline, bool exact) {
    g_timers.push_back({std::move(poll), std::move(deadline), exact});
}
void on_wpar_write(void (*reset)()) { g_wpar_reset = reset; }

namespace {
// The yielding before an exact deadline, timed for the report (idle_spin_ns).
std::atomic<uint64_t> g_spin_ns{0};
struct Spin {
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    ~Spin() {
        g_spin_ns.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()),
                            std::memory_order_relaxed);
    }
};
}  // namespace
uint64_t idle_spin_ns() { return g_spin_ns.load(std::memory_order_relaxed); }

#if defined(_WIN32)
// Windows: an event for wakes and, per thread, a high-resolution waitable
// timer (Windows 10 1803 and later) for the deadline: it ends within about
// half a millisecond of the time asked, where a condition variable's wait
// ends on the 1 ms timer tick, up to 2 ms late. So the yielding before a
// retrace is 0.5 ms of a core instead of 1.5.
namespace {
std::atomic<bool> g_idle_woken{false};
HANDLE idle_event() {
    static const HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr);  // auto-reset
    return e;
}
struct IdleTimer {
    HANDLE h = nullptr;
    bool fine = false;
    IdleTimer() {
        h = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        fine = h != nullptr;
        if (!h) h = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);  // older Windows: the 1 ms tick's
    }
    ~IdleTimer() {  // (a guest thread that ends: its timer goes with it, not a handle left each time)
        if (h) CloseHandle(h);
    }
    IdleTimer(const IdleTimer&) = delete;
    IdleTimer& operator=(const IdleTimer&) = delete;
};
}  // namespace
static void idle_sleep_for(uint64_t ns, bool on_time) {
    using clock = std::chrono::steady_clock;
    const auto end = clock::now() + std::chrono::nanoseconds(ns);
    if (g_idle_woken.exchange(false, std::memory_order_acq_rel)) return;
    thread_local IdleTimer timer;
    const auto slack = timer.fine ? std::chrono::microseconds(500) : std::chrono::microseconds(1500);
    const auto os_end = on_time ? end - slack : end;
    const HANDLE event = idle_event();
    for (auto now = clock::now(); now < os_end && timer.h && event; now = clock::now()) {
        LARGE_INTEGER due;
        due.QuadPart = -std::max<int64_t>(1, std::chrono::duration_cast<std::chrono::nanoseconds>(os_end - now).count() / 100);
        if (!SetWaitableTimer(timer.h, &due, 0, nullptr, nullptr, FALSE)) break;
        const HANDLE both[2] = {event, timer.h};
        const DWORD r = WaitForMultipleObjects(2, both, FALSE, INFINITE);
        if (g_idle_woken.exchange(false, std::memory_order_acq_rel)) return;
        if (r != WAIT_OBJECT_0) break;  // the timer (or a failure): on to the last stretch
        // The event without the flag: a wake already taken. Wait on.
    }
    if (!on_time) return;
    const Spin spin;
    while (clock::now() < end) {  // the last stretch, as below
        if (g_idle_woken.exchange(false, std::memory_order_acq_rel)) return;
        rt::cpu_pause();  // (yielded, the core comes back milliseconds later on a busy computer)
    }
}
void wake_idle() {
    rt::g_poll_due.store(true, std::memory_order_relaxed);  // (a guest thread busy in a loop sees it at its next back edge)
    g_idle_woken.store(true, std::memory_order_release);
    if (const HANDLE e = idle_event()) SetEvent(e);
}
#else
namespace {
// Never destroyed: a guest thread idling at exit waits on them (see gpu.cpp).
std::mutex& g_idle_lock = *new std::mutex;
std::condition_variable& g_idle_cv = *new std::condition_variable;
std::atomic<bool> g_idle_woken{false};  // written under g_idle_lock; read without it while yielding
// How early an OS sleep may end up late: within ~100 us.
constexpr auto kSleepSlack = std::chrono::microseconds(250);
}  // namespace
static void idle_sleep_for(uint64_t ns, bool on_time) {
    using clock = std::chrono::steady_clock;
    const auto end = clock::now() + std::chrono::nanoseconds(ns);
    {
        std::unique_lock l(g_idle_lock);
        const auto os_end = on_time ? end - kSleepSlack : end;
        if (clock::now() < os_end)
            g_idle_cv.wait_until(l, os_end, [] { return g_idle_woken.load(std::memory_order_relaxed); });
        if (g_idle_woken.exchange(false, std::memory_order_relaxed) || !on_time) return;
    }
    // The last stretch: spin until the deadline or a wake. A retrace posted
    // a millisecond late is a frame paced a millisecond late; this costs at
    // most kSleepSlack of a core per deadline.
    const Spin spin;
    while (clock::now() < end) {
        if (g_idle_woken.load(std::memory_order_relaxed)) {
            std::lock_guard l(g_idle_lock);
            g_idle_woken.store(false, std::memory_order_relaxed);
            return;
        }
        rt::cpu_pause();  // (yielded, the core comes back milliseconds later on a busy computer)
    }
}
void wake_idle() {
    rt::g_poll_due.store(true, std::memory_order_relaxed);  // (a guest thread busy in a loop sees it at its next back edge)
    {
        std::lock_guard l(g_idle_lock);
        g_idle_woken.store(true, std::memory_order_relaxed);
    }
    g_idle_cv.notify_all();
}
#endif

namespace {
std::atomic<uint64_t> g_idle_ns{0};
}
void idle_sleep(uint64_t ns, bool on_time) {
    const auto t0 = std::chrono::steady_clock::now();
    idle_sleep_for(host_wait(ns), on_time);
    g_idle_ns.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()),
                        std::memory_order_relaxed);
}
uint64_t idle_time_ns() { return g_idle_ns.load(std::memory_order_relaxed); }

// ---- the poll clock (start_poll_clock): its thread sets rt::g_poll_due for
// lifted loops when the next deadline comes. The guest's thread publishes the
// deadline wherever it works it out; the clock waits for it, woken early if a
// sooner one is published.
namespace {
std::atomic<uint64_t> g_poll_points{0}, g_clock_sets{0};
std::atomic<uint64_t> g_due_at{UINT64_MAX};  // the next deadline, as the guest's thread last published it
std::atomic<uint64_t> g_published_at{0};     // when (time base)
std::atomic<uint64_t> g_clock_until{0};      // what the clock waits for
std::atomic<bool> g_clock_running{false};
#if defined(_WIN32)
HANDLE clock_event() {
    static const HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr);  // auto-reset
    return e;
}
void wake_clock() {
    if (const HANDLE e = clock_event()) SetEvent(e);
}
#else
// Never destroyed: the clock thread is detached and may be waiting on them at
// exit, where glibc's pthread_cond_destroy would block (see gpu.cpp).
std::mutex& g_clock_lock = *new std::mutex;
std::condition_variable& g_clock_cv = *new std::condition_variable;
bool g_clock_woken = false;  // under g_clock_lock
void wake_clock() {
    {
        std::lock_guard l(g_clock_lock);
        g_clock_woken = true;
    }
    g_clock_cv.notify_one();
}
#endif
void publish_deadline(uint64_t t, uint64_t now) {
    // Woken only for a deadline sooner than its wait. The clock stores its wait and then reads
    // the deadline again, this exchanges the deadline and then reads the wait (all four
    // sequentially consistent): one of the two sees the other's, so no sooner deadline is
    // missed. A wake made before the clock's wait starts stays set.
    const uint64_t was = g_due_at.exchange(t);
    g_published_at.store(now, std::memory_order_relaxed);
    if (t < was && t < g_clock_until.load() && g_clock_running.load(std::memory_order_relaxed)) wake_clock();
}
}  // namespace

void note_deadline(uint64_t t) {
    if (t < g_due_at.load(std::memory_order_relaxed)) publish_deadline(t, time_base());
}

uint64_t next_timer_deadline(bool& exact) {
    uint64_t t = UINT64_MAX, t_exact = UINT64_MAX;
    for (const auto& timer : g_timers) {
        const uint64_t d = timer.deadline();
        t = std::min(t, d);
        if (timer.exact) t_exact = std::min(t_exact, d);
    }
    // An inexact one just before an exact one is met on time too: a wake as late as the OS's
    // slack (up to a couple of milliseconds) would make the exact one late with it.
    exact = t_exact != UINT64_MAX && t_exact - t <= kTimerHz / 500;
    publish_deadline(t, time_base());
    return t;
}
uint64_t next_timer_deadline() {
    bool exact;
    return next_timer_deadline(exact);
}
bool has_pending_interrupts() { return !g_pending.empty(); }
void set_interrupts_enabled(bool on) { g_enabled = on; }
bool in_interrupt() { return g_in_interrupt; }

namespace {
// The processor time this thread and the whole program have used.
struct CpuTime {
    int64_t thread_ns = 0, program_ns = 0;
};
CpuTime cpu_time() {
#if defined(_WIN32)
    FILETIME made, ended, kernel, user;
    const auto ns = [&] {
        return ((int64_t(kernel.dwHighDateTime) << 32 | int64_t(kernel.dwLowDateTime)) +
                (int64_t(user.dwHighDateTime) << 32 | int64_t(user.dwLowDateTime))) * 100;
    };
    CpuTime t;
    if (GetThreadTimes(GetCurrentThread(), &made, &ended, &kernel, &user)) t.thread_ns = ns();
    if (GetProcessTimes(GetCurrentProcess(), &made, &ended, &kernel, &user)) t.program_ns = ns();
    return t;
#else
    const auto ns = [](clockid_t clock) {
        timespec t{};
        return clock_gettime(clock, &t) == 0 ? int64_t(t.tv_sec) * 1'000'000'000 + t.tv_nsec : 0;
    };
    return {ns(CLOCK_THREAD_CPUTIME_ID), ns(CLOCK_PROCESS_CPUTIME_ID)};
#endif
}

// The game's thread between two looks at the timers: over a quarter of a second, the log says what
// the time went on. Little processor time of the thread's own: it waited, or the PC didn't run it
// (and with little of the program's too, the PC ran none of it).
uint32_t g_looked_thread = 0;
CpuTime g_looked_cpu;
uint32_t this_thread_number() {
    static std::atomic<uint32_t> last{0};
    thread_local const uint32_t n = ++last;
    return n;
}
void note_long_gap() {
    const int64_t ns = held::now_ns() - g_looked_ns;
    if (g_looked_ns == 0 || ns < held::kLongNs || !held::may_say("no safe point")) return;
    const CpuTime cpu = cpu_time();
    char own[96] = "another of its threads ran before";
    if (g_looked_thread == this_thread_number())
        std::snprintf(own, sizeof own, "%lld ms of it computing", static_cast<long long>((cpu.thread_ns - g_looked_cpu.thread_ns) / 1'000'000));
    rt::log("held up: the game's thread came to no safe point for %lld ms: %s; the whole program computed %lld ms in that time",
            static_cast<long long>(ns / 1'000'000), own, static_cast<long long>((cpu.program_ns - g_looked_cpu.program_ns) / 1'000'000));
}
void poll_timers() {
    note_long_gap();
    for (const auto& timer : g_timers) timer.poll();
    const int64_t now = held::now_ns();
    static int64_t sampled = 0;  // (the processor times a hundred times a second at most)
    const uint32_t me = this_thread_number();
    if (now - sampled >= 10'000'000 || me != g_looked_thread) sampled = now, g_looked_cpu = cpu_time();
    g_looked_ns = now, g_looked_thread = me;
}

bool run_pending(Cpu& c) {
    poll_timers();
    bool ran = false;
    while (!g_pending.empty()) {
        auto work = std::move(g_pending.front());
        g_pending.pop_front();
        g_enabled = false;  // handlers run with interrupts off
        g_in_interrupt = true;
        work(c);
        g_in_interrupt = false;
        g_enabled = true;
        ran = true;
    }
    if (ran) next_timer_deadline();  // handlers set timers (the next audio DMA): published for the poll clock
    return ran;
}
}  // namespace

void deliver_interrupts(Cpu& c) {
    if (!g_enabled || g_in_interrupt) return;
    if (run_pending(c)) preempt(c);
}

// The timer sources publish when the next of them is due, and whatever comes from another thread
// sets g_poll_due (wake_idle). Before the one and without the other there is nothing to ask them,
// but for something set without a word: hence once in a quarter of a millisecond all the same.
// (Asking them reads the host's clock several times, a fifth of the sound thread's work in Wii Sports Resort.)
namespace {
void (*g_between_polls)() = nullptr;
uint64_t g_sources_asked = 0;  // when deliver_restored last asked them (the guest's threads run one at a time)
}  // namespace
void set_between_polls(void (*work)()) { g_between_polls = work; }
void deliver_restored(Cpu& c) {
    if (!g_enabled || g_in_interrupt) return;
    if (rt::g_poll_due.load(std::memory_order_relaxed) || has_pending_interrupts()) return deliver_interrupts(c);
    const uint64_t now = time_base();
    if (now < g_due_at.load(std::memory_order_relaxed) && now - g_sources_asked < kTimerHz / 4000) {
        if (g_between_polls) g_between_polls();
        return;
    }
    g_sources_asked = now;
    if (run_pending(c)) preempt(c);
    else next_timer_deadline();  // (published anew: the next calls go by it)
}

void poll_loop(Cpu& c) {
    if (g_enabled && !g_in_interrupt) {
        if (run_pending(c)) {
            preempt(c);
            return;
        }
    } else {
        poll_timers();  // the hardware's state moves on; delivery waits
    }
    // Nothing came: wait for the next timed event, a millisecond at most, rather than spin.
    // Only a timer's own deadline needs meeting on time; the millisecond is a bound. Every
    // timer's, exact or not: a loop polling the hardware may be timing it (the SDK's AI
    // initialisation measures the sample counter's steps, and retries for seconds while
    // they come late).
    // A loop timing the AI's sample counter wakes at its next step, on time (ai_counter_next_step).
    // The SDK's own such loop, __AI_SRC_INIT, isn't run (ai_line_up_clocks).
    const uint64_t now = time_base(), timer = std::min(next_timer_deadline(), ai_counter_next_step());
    const uint64_t next = std::min(timer, now + kTimerHz / 1000);
    if (next > now) idle_sleep((next - now) * 2000 / 81, next == timer);
}

// A game waiting for its first files asks for the drive's status over and over in a loop of
// calls too large for the lifter's idle loops (recomp/src/idle.cpp), which would spin a core.
// The question (the caller's return address, LR, and `what`, a command block's address)
// asked again within a millisecond is such a loop; a status asked once a frame, or of each of
// several blocks in turn, never waits here.
void status_poll(Cpu& c, uint32_t what) {
    struct Asked {
        uint32_t lr = 0, what = 0;
        uint64_t at = 0;
    };
    static Asked recent[4];
    static unsigned next = 0;
    const uint64_t now = time_base();
    Asked* same = nullptr;
    for (Asked& a : recent)
        if (a.lr == c.lr && a.what == what) same = &a;
    if (same && now - same->at < kTimerHz / 1000) poll_loop(c);
    else deliver_interrupts(c);
    if (!same) same = &recent[next++ % 4], same->lr = c.lr, same->what = what;
    same->at = time_base();
}

uint64_t poll_point_count() { return g_poll_points.load(std::memory_order_relaxed); }
uint64_t poll_clock_count() { return g_clock_sets.load(std::memory_order_relaxed); }

void poll_point(Cpu& c) {
    rt::g_poll_due.store(false, std::memory_order_relaxed);
    g_poll_points.fetch_add(1, std::memory_order_relaxed);
    if (g_enabled && !g_in_interrupt) deliver_interrupts(c);
    else poll_timers();
    next_timer_deadline();  // published: the clock's next wait
}

namespace {
// Wait until the time base reaches `until`, or wake_clock.
void clock_wait(uint64_t until) {
    const uint64_t now = time_base();
    if (until <= now) return;
    const int64_t ns = static_cast<int64_t>(host_wait(std::min<uint64_t>(until - now, kTimerHz) * 2000 / 81));
#if defined(_WIN32)
    // A high-resolution waitable timer (as idle_sleep_for's): within half a
    // millisecond of the deadline, where a sleep ends on the 1 ms tick.
    thread_local IdleTimer timer;
    const HANDLE event = clock_event();
    LARGE_INTEGER due;
    due.QuadPart = -std::max<int64_t>(1, ns / 100);
    if (timer.h && event && SetWaitableTimer(timer.h, &due, 0, nullptr, nullptr, FALSE)) {
        const HANDLE both[2] = {event, timer.h};
        if (WaitForMultipleObjects(2, both, FALSE, INFINITE) != WAIT_FAILED) return;
    }
    // A normal event wait still notices a new deadline if the timer is unavailable.
    const auto milliseconds = static_cast<DWORD>((ns + 999999) / 1000000);
    if (event && WaitForSingleObject(event, milliseconds) != WAIT_FAILED) return;
    std::this_thread::sleep_for(std::chrono::nanoseconds(ns));
#else
    std::unique_lock l(g_clock_lock);
    g_clock_cv.wait_for(l, std::chrono::nanoseconds(ns), [] { return g_clock_woken; });
    g_clock_woken = false;
#endif
}

void clock_main() {
    set_this_thread_priority(Priority::clock);  // late, it makes a deadline late
    rt::set_thread_role("the poll clock");
    constexpr uint64_t kRetry = kTimerHz / 1000, kStale = kTimerHz / 250;  // 1 ms, 4 ms
    const auto set = [] {
        rt::g_poll_due.store(true, std::memory_order_relaxed);
        g_clock_sets.fetch_add(1, std::memory_order_relaxed);
    };
    for (uint64_t flagged_stale = UINT64_MAX;;) {
        const uint64_t now = time_base(), due = g_due_at.load(std::memory_order_relaxed);
        const uint64_t published = g_published_at.load(std::memory_order_relaxed);
        uint64_t until;
        if (now >= due) {
            // Due: the flag, and again a millisecond after the guest takes it
            // while it stays undelivered (the guest has interrupts off). Not
            // taken: the guest's thread is asleep or parked, and wakes itself.
            if (rt::g_poll_due.load(std::memory_order_relaxed)) {
                until = now + kStale;
            } else {
                set();
                until = now + kRetry;
            }
        } else if (now >= published + kStale && flagged_stale != published) {
            // Nothing published for 4 ms: a timer may have been set since
            // without a word (an audio DMA started by the game's own code).
            set();
            flagged_stale = published;
            until = due;
        } else {
            until = flagged_stale == published ? due : std::min(due, published + kStale);
        }
        g_clock_until.store(until);
        // A deadline published meanwhile that ends the wait sooner (publish_deadline). Against
        // `until`, not `due`: when already due the wait runs past it.
        if (const uint64_t d = g_due_at.load(); d != due && d < until) continue;
        clock_wait(until);
    }
}
}  // namespace

void start_poll_clock() {
    // AVF_POLL=0: no safe points in loops, as before them; AVF_POLL=ms: the
    // flag every millisecond, deadline or not (development: to measure against).
    const char* mode = std::getenv("AVF_POLL");
    if (mode && *mode == '0') return;
    if (mode && std::strcmp(mode, "ms") == 0) {
        std::thread([] {
            for (;;) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                rt::g_poll_due.store(true, std::memory_order_relaxed);
                g_clock_sets.fetch_add(1, std::memory_order_relaxed);
            }
        }).detach();
        return;
    }
    g_clock_running.store(true, std::memory_order_relaxed);
    rt::needed_thread("the game's clock", clock_main).detach();
}

bool deliver_interrupts_idle(Cpu& c) {
    const bool was = g_enabled;
    g_enabled = true;
    const bool ran = run_pending(c);
    g_enabled = was;
    return ran;
}

void guest_callback(Cpu& c, uint32_t fn, uint32_t a0, uint32_t a1) {
    const Cpu saved = c;
    // A frame of its own below the interrupted code's, chained to it for backtraces.
    c.r[1] = (saved.r[1] - 0x100u) & ~15u;
    rt::poke32(c.r[1], saved.r[1]);
    c.r[3] = a0;
    c.r[4] = a1;
    c.lr = 0;
    rt::call(c, fn);
    c = saved;
}

}  // namespace avf
