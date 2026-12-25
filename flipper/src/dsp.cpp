// The DSP and the audio interface, as registers (GameCube).
//
// DSP (0xCC005000, 16-bit registers; a 32-bit access is two of them, high
// half first):
//   00/02 mail to the DSP (writing the low half sends it; bit 15 of the high
//   half reads set until the DSP has taken it), 04/06 mail from the DSP (bit
//   15 set while unread; reading the low half takes it),
//   0A control: 0 reset, 1 interrupt the DSP, 2 halt, 3/4 AI DMA flag/enable,
//   5/6 ARAM flag/enable, 7/8 DSP flag/enable, 9 ARAM DMA busy, 10 init code,
//   11 init. Writing 1 to a flag clears it. The PI's DSP line is raised while
//   any flag is set with its enable.
//   12 ARAM size, 16 mode (bit 0 reads set: ready), 1A refresh,
//   20/22 ARAM DMA main-memory address, 24/26 its ARAM address, 28/2A its
//   length in bytes (bit 15 of 28: from ARAM); writing 2A does the copy at once
//   and raises the ARAM flag,
//   30/32 audio DMA source, 36 bit 15 enable and bits 0-14 its length in
//   32-byte blocks, 3A blocks left.
//
// The DSP's program is run, not imitated: the game's AX microcode is written
// natively (host/src/dsp_ax.hpp), or lifted to C++ at build time
// (recomp/src/dsp) where there is no native one or with AVF_AX=lifted, and runs on dsp_core.hpp's DSP each time
// the CPU gives it something to do (a mail sent or taken, the interrupt, the
// halt released) and until it can only wait again: inside the register access,
// on the game's thread, so the game's busy-waits end at once and a run is the
// same every time. The DSP's ROM isn't here: what its loader does for the CPU
// and for a switch of tasks is written below, from what libogc and the games'
// own code do with it; its mixers are dsp_core.cpp's.
//
// ARAM, the 16 MB behind the DSP, is here (aram_base): the microcode reads
// and writes it through the accelerator, the AR library through the DMA
// registers above or directly.
//
// The audio DMA plays 32-byte blocks (8 stereo samples, right then left,
// big-endian) at the AI's DMA rate; when the last block of a buffer has
// played it reloads from the source registers and raises the AI DMA flag.
// AX answers that flag by queueing the next buffer and mailing the DSP the
// next frame's command list (0xBABE0180, then its address), so this clock
// drives all of the sound.
//
// AI (0xCC006C00, 32-bit): 00 control (0 counter run, 1 stream rate,
// 2 interrupt enable, 3 interrupt flag, 4 interrupt valid, 5 counter reset,
// 6 DMA rate: 1 32 kHz, 0 48 kHz), 04 the stream's volume (left in bits 0-7,
// right in 8-15), 08 sample counter, 0C interrupt timing: when the running
// counter reaches it the interrupt flag is set (unless bit 4 holds it) and,
// if enabled, the OS's interrupt 8 raised. The stream is the disc drive's
// (disc_stream.hpp): it plays while the counter runs, and is mixed into each
// DMA buffer as that is played.
//
// AVF_AX=check runs the lifted microcode and, from the same state before each
// of its runs, the native one beside it (on a copy of the DSP, its DMAs into
// main memory kept aside), and compares what the CPU could see and the DSP's
// memory after both: a check of the native microcode over a whole game run.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "audio.hpp"
#include "disc_stream.hpp"
#include "dsp_ax.hpp"
#include "dsp_capture.hpp"
#include "dsp_core.hpp"
#include "gpu.hpp"
#include "hw.hpp"
#include "os.hpp"
#include "qilin/path.hpp"
#include "qilin/rt/file.hpp"
#include "qilin/rt/options.hpp"
#include "qilin/rt/report.hpp"

namespace avf {
namespace rt = qilin::rt;
using rt::Cpu;

namespace {

constexpr uint16_t kReset = 1u << 0, kHalt = 1u << 2, kAid = 1u << 3, kAram = 1u << 5, kDspFlag = 1u << 7;
constexpr uint16_t kInitCode = 1u << 10, kInit = 1u << 11;
constexpr uint16_t kFlags = kAid | kAram | kDspFlag;
constexpr uint16_t kMicrocodeBits = 0x0C07;  // reset, assert, halt, init code, init: the DSP's side

AudioStats g_stats;
// The AX microcodes' protocol: the CPU mails 0xBABE0180 and then the command list's
// address for each 5 ms frame; the microcode mails DCD10002 when the frame is mixed. It reads
// each voice's parameter block (to 0x0B80 in its data memory) through a DMA, all
// 64 of them every frame; the block's word 7 is AXPB.state, 1 while the voice plays.
constexpr uint32_t kAxListMail = 0xBABE0000u, kAxFrameDone = 0xDCD10002u;
constexpr unsigned kAxPbAt = 0x0B80, kAxPbState = 7;
unsigned g_ax_pb_words = 0;  // the block's length in the microcode loaded; 0: not one of AX's
uint64_t g_frames_at_last_buffer = 0;  // ax_frames when the last DMA buffer started
std::atomic<unsigned> g_voices_now{0};  // running voices read since the last frame done (the DSP's thread counts them)
bool g_trace = false;  // AVF_AUDIO_DUMP or AVF_AUDIO_TRACE
AudioSink g_sink = nullptr;
void* g_sink_user = nullptr;

// The DSP's side.
enum class Microcode { Rom, Init, Loaded };  // Loaded: a program runs (lifted or native)
std::atomic<Microcode> g_ucode{Microcode::Rom};
dsp::Core g_core;
std::unique_ptr<uint8_t[]> g_aram;
uint16_t g_dsp_bits = kHalt | kInit;  // control as the DSP keeps it
uint16_t g_cpu_mail_high = 0;        // the CPU's mailbox, high half as written

// The boot and control part of the DSP (the CPU's side of it: libogc's dsp.c and system.c, and the
// games' own OS code, are what these follow).
constexpr uint32_t kRomGreeting = 0x8071FEEDu;   // the ROM's loader is ready (libogc's boot task checks for it)
constexpr uint32_t kInitGreeting = 0x80544348u;  // what the OS's 128-byte test program sends
uint32_t g_greeting = 0;  // the new program's first mail while the DSP hasn't run yet to send it; 0: none
// How long the init code bit reads set. The OS and libogc only wait for it to clear, with no bound
// either way, so any short time does: a microsecond, long enough for the set bit to be seen.
constexpr uint64_t kInitCodeTicks = kTimerHz / 1000000;
uint64_t g_init_code_end = 0;  // the time base at which it clears
// What the ROM's loader has been told of the image to boot.
struct Loader {
    uint32_t parameter = 0;  // the name mailed last, whose value comes next; 0: a name comes next
    uint32_t image = 0;      // in main memory
    uint32_t bytes = 0;
};
Loader g_loader;

// The CPU's side.
uint16_t g_control = 0;
uint16_t g_answered = 0;  // the interrupts the game has acknowledged since service() last called a handler
bool g_line_posted = false;
bool g_aid_handler = false;  // the game's audio DMA interrupt handler is running
uint16_t g_ar[16] = {};  // ARAM registers 0x5012..0x502A as written

// Audio DMA.
uint32_t g_dma_source = 0;
uint16_t g_dma_control = 0;  // bit 15 enable, bits 0-14 blocks
uint32_t g_dma_current = 0, g_dma_blocks = 0;
uint64_t g_dma_t0 = 0;       // time base at the start of the playing buffer
uint32_t g_dma_rate = 32000;

// AI.
uint32_t g_ai_control = 0, g_ai_volume = 0, g_ai_counter = 0, g_ai_timing = 0;
uint64_t g_ai_counter_t0 = 0;
uint32_t g_ai_checked = 0;     // the counter when it was last compared with the interrupt's timing
bool g_ai_posted = false;      // its interrupt is on its way
std::atomic<uint64_t> g_ai_counter_read_at{0};  // time base of the last read of the counter (ai_counter_next_step)

// Lateness, to tell a busy host from a fault of ours (time-base ticks; the worst since last asked):
// the longest stretch without the timers being polled at all (the game's thread not running, or
// running with no safe point), how late a finished DMA buffer was noticed, and how long AX
// took from the AI DMA interrupt to sending the DSP the next frame's command list.
uint64_t g_last_poll = 0, g_poll_gap_worst = 0, g_dma_late_worst = 0, g_aid_raised = 0, g_request_worst = 0;

// The two rates are names. The console makes both from its 54 MHz video clock: 48 kHz is 1/1124 of
// it (48042.7 Hz) and 32 kHz 1/1686 (32028.5 Hz), 843 and 1264.5 ticks of the 40.5 MHz time base a
// sample. F-Zero GX counts on it: it plays its movies' 24 kHz sound at 49108/65536 of the DMA's rate.
uint64_t frames_in(uint64_t ticks, unsigned rate) { return rate == 48000 ? ticks / 843 : ticks / 2529 * 2 + ticks % 2529 * 2 / 2529; }
uint64_t ticks_for(uint64_t frames, unsigned rate) { return rate == 48000 ? frames * 843 : (frames * 2529 + 1) / 2; }  // (rounded up)
unsigned true_rate(unsigned rate) { return rate == 48000 ? 48043 : 32028; }  // in whole Hz, for the host's resampler
uint64_t dma_duration() { return ticks_for(uint64_t(g_dma_blocks) * 8, g_dma_rate); }
uint64_t dma_end() { return g_dma_t0 + dma_duration(); }
unsigned ai_stream_rate() { return (g_ai_control & 2) ? 48000 : 32000; }

// --- interrupts ---

uint32_t os_interrupt_for(uint16_t flag) { return flag == kAid ? 5 : flag == kAram ? 6 : 7; }
uint16_t active() { return (g_control >> 1) & g_control & kFlags; }

void service(Cpu& c) {
    // (Counted since the last DMA buffer ended: catching up after a late spell, each 5 ms buffer of MusyX's
    // brings an interrupt of its own and the DSP's after it, more than 64 before the sound is on time again.
    // Runs that leave their interrupt unacknowledged are counted whatever the buffers do: a slow handler
    // that never answers would see a buffer end before its 64th run each time, and hang here.)
    uint64_t buffer = g_dma_t0;
    int unanswered = 0;
    for (int round = 0; round < 64; ++round) {
        if (g_dma_t0 != buffer) buffer = g_dma_t0, round = 0;
        const uint16_t a = active();
        if (!a) break;
        bool ran = false;
        for (uint16_t flag : {kAid, kAram, kDspFlag}) {
            g_answered = 0;
            if (!(a & flag)) continue;
            g_aid_handler = flag == kAid;
            const bool handled = call_interrupt_handler(c, os_interrupt_for(flag));
            g_aid_handler = false;
            if (handled) {
                ran = true;
                unanswered = g_answered & flag ? 0 : unanswered + 1;
                break;
            }
        }
        if (!ran) break;  // masked by the OS: poll() posts it again when that changes
        if ((round == 63 || unanswered == 64) && active()) rt::fatal(&c, "the DSP interrupt (control %04X) is still raised after its handler ran 64 times", g_control);
    }
    g_line_posted = false;
}
void update_line() {
    if (g_line_posted || !active()) return;
    g_line_posted = true;
    post_interrupt(service);
}
void raise_flag(uint16_t flag) {
    g_control |= flag;
    update_line();
}

std::atomic<uint64_t> g_dsp_ns{0}, g_dsp_runs{0};

// AVF_AX: which AX microcode runs.
enum class AxMode { Native, Lifted, Check };
AxMode g_ax_mode = AxMode::Native;
bool g_checkable = false;  // the microcode loaded has a native one to check

// --- AVF_AX=check: the native microcode beside the lifted one ---
//
// Before each run of the lifted AX, a copy of the DSP (`shadow`) runs the native one from the
// same state, its DMAs into main memory kept here instead; after the lifted run, both are
// compared: the mails, interrupts, halt and stopping place, each DMA into main memory (address,
// length, and the bytes that stayed), data memory, the hardware registers, the accelerator and
// the call stack. Differences are logged (the first 20) and counted; the lifted run is the
// one the game gets.
namespace check {
struct Write {
    uint32_t address;
    std::vector<uint8_t> data;
};
std::unique_ptr<dsp::Core> g_shadow;
std::vector<Write> g_native_writes;
std::vector<std::pair<uint32_t, uint32_t>> g_lifted_writes;  // address, bytes
std::vector<uint8_t> g_merged;
unsigned g_native_irqs = 0, g_lifted_irqs = 0;
uint16_t g_native_rom = 0;  // where the native run jumped into the ROM, or 0
bool g_active = false;      // a lifted run being checked is under way
uint64_t g_runs = 0, g_rom_runs = 0, g_differences = 0;

uint8_t* shadow_memory(void*, uint32_t address, uint32_t bytes) {
    const uint32_t a = address & 0x1FFFFFFFu;
    uint8_t* real = dsp::physical(nullptr, address, bytes);
    if (g_shadow->ifx[0xC9] & 1) return g_native_writes.emplace_back(Write{a, std::vector<uint8_t>(bytes)}).data.data();
    // A read: main memory as this run of the native microcode has left it.
    bool overlap = false;
    for (const Write& w : g_native_writes) overlap |= w.address < a + bytes && a < w.address + w.data.size();
    if (!overlap) return real;
    g_merged.assign(real, real + bytes);
    for (const Write& w : g_native_writes)
        for (uint32_t i = 0; i < w.data.size(); ++i)
            if (w.address + i >= a && w.address + i < a + bytes) g_merged[w.address + i - a] = w.data[i];
    return g_merged.data();
}

void before() {
    if (!g_shadow) {
        g_shadow = std::make_unique<dsp::Core>();
        g_shadow->memory = shadow_memory;
        g_shadow->irq = [](void*) { ++g_native_irqs; };
        g_shadow->rom = [](void*, dsp::Core&, uint16_t address) {
            g_native_rom = address;
            return false;
        };
        g_shadow->fatal = [](void*, const char* m) { rt::fatal(nullptr, "AVF_AX=check: the native AX microcode stopped: %s", m); };
    }
    std::vector<std::pair<void*, size_t>> to;
    dsp::for_each_plain_field(*g_shadow, [&](void* p, size_t n) { to.emplace_back(p, n); });
    size_t i = 0;
    dsp::for_each_plain_field(g_core, [&](const void* p, size_t n) { std::memcpy(to[i++].first, p, n); });
    g_shadow->halted = g_core.halted.load(), g_shadow->ext_int = g_core.ext_int.load();
    g_shadow->cpu_mail = g_core.cpu_mail.load(), g_shadow->dsp_mail = g_core.dsp_mail.load();
    g_shadow->program = dsp::ax_microcode(g_core.program->hash, g_core.program->bytes)->native;
    g_shadow->aram = aram_base();  // (AX reads ARAM only)
    g_native_writes.clear();
    g_native_irqs = 0;
    g_native_rom = 0;
    g_shadow->run();
    g_lifted_writes.clear();
    g_lifted_irqs = 0;
    g_active = true;
}

std::string differ() {
    const dsp::Core &x = g_core, &y = *g_shadow;
    char t[256];
    if (x.pc != y.pc) return std::snprintf(t, sizeof t, "stopped at %04X / %04X", x.pc, y.pc), t;
    if (x.dsp_mail != y.dsp_mail || x.cpu_mail != y.cpu_mail)
        return std::snprintf(t, sizeof t, "mails %08X %08X / %08X %08X", x.dsp_mail.load(), x.cpu_mail.load(), y.dsp_mail.load(), y.cpu_mail.load()), t;
    if (x.halted != y.halted || g_lifted_irqs != g_native_irqs) return std::snprintf(t, sizeof t, "interrupts %u / %u or halt", g_lifted_irqs, g_native_irqs), t;
    for (size_t i = 0; i < std::max(g_lifted_writes.size(), g_native_writes.size()); ++i) {
        const auto a = i < g_lifted_writes.size() ? g_lifted_writes[i] : std::pair<uint32_t, uint32_t>{};
        const auto b = i < g_native_writes.size() ? std::pair<uint32_t, uint32_t>{g_native_writes[i].address, uint32_t(g_native_writes[i].data.size())}
                                                  : std::pair<uint32_t, uint32_t>{};
        if (a != b) return std::snprintf(t, sizeof t, "DMA %zu into main memory: %X bytes at %08X / %X bytes at %08X", i, a.second, a.first, b.second, b.first), t;
    }
    for (size_t i = 0; i < g_native_writes.size(); ++i) {  // (each byte as the last DMA to it left it)
        const Write& w = g_native_writes[i];
        const uint8_t* real = dsp::physical(nullptr, w.address, static_cast<uint32_t>(w.data.size()));
        for (uint32_t k = 0; k < w.data.size(); ++k) {
            bool later = false;
            for (size_t j = i + 1; j < g_native_writes.size() && !later; ++j)
                later = w.address + k >= g_native_writes[j].address && w.address + k < g_native_writes[j].address + g_native_writes[j].data.size();
            if (!later && real[k] != w.data[k])
                return std::snprintf(t, sizeof t, "main memory at %08X (DMA %zu): %02X / %02X", w.address + k, i, real[k], w.data[k]), t;
        }
    }
    for (unsigned i = 0; i < 0x1000; ++i)
        if (x.dram[i] != y.dram[i]) return std::snprintf(t, sizeof t, "data memory at %04X: %04X / %04X", i, x.dram[i], y.dram[i]), t;
    for (unsigned i = 0; i < 0x100; ++i)
        if (x.ifx[i] != y.ifx[i]) return std::snprintf(t, sizeof t, "hardware register FF%02X: %04X / %04X", i, x.ifx[i], y.ifx[i]), t;
    if (x.acc_start != y.acc_start || x.acc_end != y.acc_end || x.acc_current != y.acc_current || x.acc_samples_stopped != y.acc_samples_stopped ||
        x.acc_sample_exception != y.acc_sample_exception)
        return "the accelerator";
    if (std::memcmp(x.sp, y.sp, sizeof x.sp) || std::memcmp(x.stack[0], y.stack[0], x.sp[0] * sizeof x.stack[0][0])) return "the call stack";  // (the live part)
    return {};
}

void after() {
    g_active = false;
    ++g_runs;
    if (g_native_rom) {  // (the lifted run went on into the ROM's loader: nothing to compare)
        ++g_rom_runs;
        return;
    }
    if (const std::string d = differ(); !d.empty() && ++g_differences <= 20)
        rt::log("dsp: AVF_AX=check: run %llu (after AX frame %llu) differs, lifted / native: %s", static_cast<unsigned long long>(g_runs),
                static_cast<unsigned long long>(g_stats.ax_lists), d.c_str());
}
}  // namespace check

void run_core() {  // (timed always: a thousand or so runs a second, two clock reads each)
    g_dsp_runs.fetch_add(1, std::memory_order_relaxed);
    const bool checked = g_ax_mode == AxMode::Check && g_checkable && !g_core.halted;
    if (checked) check::before();
    const auto t0 = std::chrono::steady_clock::now();
    g_core.run();
    g_dsp_ns.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()),
                       std::memory_order_relaxed);
    if (checked) check::after();
}

// --- the DSP's side ---

constexpr uint16_t kAssert = 1u << 1;

void mail_from_dsp(uint32_t mail) {
    g_core.dsp_mail = mail | 0x80000000u;
}

// The ROM's loader or the OS's test program takes over: nothing of the program before stays, its
// mails neither (the OS checks that none waits after a reset). The new one's greeting waits until
// the DSP runs: a halted DSP sends nothing, and the OS checks that too.
void set_microcode(Microcode m) {
    g_ucode = m;
    g_core.program = nullptr;
    g_core.ext_int = false;
    g_core.cpu_mail = 0;
    g_core.dsp_mail = 0;
    g_loader = {};
    g_greeting = m == Microcode::Rom ? kRomGreeting : kInitGreeting;
}

const dsp::Program* find_program(Cpu* c, uint32_t address, uint32_t length, uint32_t* hash) {
    *hash = dsp::ector_hash(dsp::physical(c, address, length), length);
    const dsp::AxMicrocode* ax = dsp::ax_microcode(*hash, length);
    g_ax_pb_words = ax ? ax->pb_words : 0;
    g_checkable = ax && ax->native;
    if (g_checkable && g_ax_mode == AxMode::Native) return ax->native;
    for (size_t i = 0; i < dsp::g_program_count; ++i)
        if (dsp::g_programs[i].hash == *hash && dsp::g_programs[i].bytes == length) return &dsp::g_programs[i];
    return nullptr;
}
void load_image(Cpu* c, const dsp::Program* p, uint32_t address) {
    const uint8_t* image = dsp::physical(c, address, p->bytes);
    std::memset(g_core.iram, 0, sizeof g_core.iram);
    for (uint32_t i = 0; i < p->bytes / 2; ++i) g_core.iram[i] = static_cast<uint16_t>((image[2 * i] << 8) | image[2 * i + 1]);
}

// Have the microcode run until it can only wait for the CPU (or halts).
void run_dsp() {
    if (g_core.halted) return;
    if (g_greeting) mail_from_dsp(std::exchange(g_greeting, 0));  // (no interrupt: the CPU polls for it)
    if (g_ucode != Microcode::Loaded) return;
    run_core();
}

// The microcode in main memory, by its hash and length; one there is no program for stops the game.
const dsp::Program* need_program(Cpu* c, uint32_t address, uint32_t bytes) {
    uint32_t hash = 0;
    const dsp::Program* p = find_program(c, address, bytes, &hash);
    if (!p) rt::fatal(c, "the game starts DSP microcode %08X (%u bytes at %08X), which this build has no program for", hash, bytes, address);
    g_stats.ucode_crc = hash;
    return p;
}

// A mail to the ROM's loader. They come in pairs, a parameter's name and then its value (libogc's
// dsp.c sends these five, the start address last); the loader takes each at once.
void rom_mail(Cpu& c, uint32_t mail) {
    if (!g_loader.parameter) {
        if ((mail & 0xFFFF0000u) != 0x80F30000u) rt::fatal(&c, "the DSP's loader was sent mail %08X: not the name of a parameter", mail);
        g_loader.parameter = mail;
        return;
    }
    switch (const uint32_t name = std::exchange(g_loader.parameter, 0)) {
        case 0x80F3A001u: g_loader.image = mail; return;
        case 0x80F3A002u: g_loader.bytes = mail & 0xFFFF; return;
        case 0x80F3C002u:  // (the OS and libogc always send 0 for these two)
            if (mail) rt::fatal(&c, "the DSP's loader was told to put a microcode at %08X in instruction memory: only 0 is handled", mail);
            return;
        case 0x80F3B002u:
            if (mail) rt::fatal(&c, "the DSP's loader was told to load %08X bytes of data memory: only 0 is handled", mail);
            return;
        case 0x80F3D001u: break;
        default: rt::fatal(&c, "the DSP's loader was sent parameter %08X (value %08X): not known", name, mail);
    }
    const Loader image = std::exchange(g_loader, {});
    const auto start = static_cast<uint16_t>(mail);
    const dsp::Program* p = need_program(&c, image.image, image.bytes);
    rt::log("dsp: microcode %08X (%s) starts at %04X", p->hash, p->name, start);
    g_greeting = 0;
    g_core.boot(p, start);
    load_image(&c, p, image.image);  // (after boot, as a new program's memory)
    g_ucode = Microcode::Loaded;
    run_dsp();  // (now: the CPU waits for its first mail and for nothing before that)
}

// The microcode jumped into the ROM (the mixers there are dsp_core.cpp's). False: the run ends here;
// true: the core goes on at its new place.
bool rom_entry(void*, dsp::Core& core, uint16_t address) {
    if (address == 0x8000) {
        // The ROM's start, where AX's microcode goes when the CPU ends its task: the loader again. The
        // DSP is running, so it greets at once; the CPU waits for that before it boots another.
        set_microcode(Microcode::Rom);
        run_dsp();
        return false;
    }
    if (address != 0x80B5) rt::fatal(nullptr, "the DSP's microcode jumped into the DSP's ROM at %04X: nothing is known there", address);
    // The loader's entry for a switch of tasks. The microcode has put there what the CPU mailed it:
    //   ix0:ix1 the image in main memory, ix3 its bytes, ix2 its place in instruction memory, ar0 its start;
    //   axh0:axl0 data to load in main memory, axl1 its bytes, axh1 its place in data memory (in words).
    // (Each one's meaning is from the order in which libogc's task switch mails them.)
    const dsp::Regs& r = core.r;
    if (r.ix2) rt::fatal(nullptr, "a DSP task switch puts its microcode at %04X in instruction memory: only 0 is handled", r.ix2);
    const uint32_t image = (uint32_t{r.ix0} << 16) | r.ix1, data = (uint32_t{r.axh0} << 16) | r.axl0;
    const unsigned words = r.axl1 / 2u, at = r.axh1;
    if (words) {
        if (at + words > std::size(core.dram)) rt::fatal(nullptr, "a DSP task switch loads %u words of data memory at %04X: past its end", words, at);
        const uint8_t* p = dsp::physical(nullptr, data, words * 2);
        for (unsigned i = 0; i < words; ++i) core.dram[at + i] = static_cast<uint16_t>((p[2 * i] << 8) | p[2 * i + 1]);
    }
    const dsp::Program* p = need_program(nullptr, image, r.ix3);
    load_image(nullptr, p, image);
    core.program = p;
    core.pc = r.ar0;
    core.progress = true;  // (a new program: not the old one's idle loop again)
    return true;
}

// AVF_DSP_CAPTURE=<file>: the state at one AX frame's command list (dsp_capture.hpp), the
// AVF_DSP_CAPTURE_AT'th (default 2000: ten seconds in), and that frame's mails.
// AVF_DSP_CAPTURE_AT may list several frames, in order ("2000,9000"): each goes to
// <file> with "-<frame>" before its extension.
std::filesystem::path g_capture_path;  // (a path, not the variable's bytes: one outside the ANSI code page opens on Windows too)
std::vector<uint64_t> g_capture_at;  // the frames still to capture
bool g_capture_several = false;
FILE* g_capture = nullptr;  // (open while a frame's mails are written)
unsigned g_capture_mails = 0;

void capture_mail(uint32_t mail) {
    if (!g_capture) {
        if ((mail & 0xFFFF0000u) != kAxListMail || g_ucode != Microcode::Loaded || g_stats.ax_lists + 1 != g_capture_at.front()) return;
        std::filesystem::path path = g_capture_path;
        if (g_capture_several) {
            std::filesystem::path name = path.stem();
            name += "-" + std::to_string(g_capture_at.front());
            name += path.extension();
            path.replace_filename(name);
        }
        g_capture = rt::open_file(path, "wb");
        if (!g_capture) rt::fatal(nullptr, "AVF_DSP_CAPTURE: can't write %s", qilin::utf8_path(path).c_str());
        g_capture_mails = 0;
        const auto put = [](const void* p, size_t n) {
            if (std::fwrite(p, 1, n, g_capture) != n) rt::fatal(nullptr, "AVF_DSP_CAPTURE: the file couldn't be written");
        };
        const uint32_t head[] = {dsp::kCaptureVersion, g_core.program ? g_core.program->hash : 0};
        put(dsp::kCaptureMagic, sizeof dsp::kCaptureMagic);
        put(head, sizeof head);
        dsp::for_each_plain_field(g_core, put);
        const uint32_t atomics[] = {g_core.halted.load(), g_core.ext_int.load(), g_core.cpu_mail.load(), g_core.dsp_mail.load()};
        put(atomics, sizeof atomics);
        put(rt::guest_ptr(0x80000000u), dsp::kCaptureMain);
        put(aram_base(), kAramSize);
        put(&dsp::kCaptureMails, sizeof dsp::kCaptureMails);
    }
    // (Checked, as the state before it is: a capture short of its mails reads as another's.)
    if (std::fwrite(&mail, 4, 1, g_capture) != 1) rt::fatal(nullptr, "AVF_DSP_CAPTURE: the file couldn't be written");
    if (++g_capture_mails == dsp::kCaptureMails) {
        if (std::fclose(g_capture) != 0) rt::fatal(nullptr, "AVF_DSP_CAPTURE: the file couldn't be written");
        g_capture = nullptr;
        rt::log("dsp: captured AX frame %llu (AVF_DSP_CAPTURE)", static_cast<unsigned long long>(g_capture_at.front()));
        g_capture_at.erase(g_capture_at.begin());
    }
}

void mail_to_dsp(Cpu& c, uint32_t mail) {
    ++g_stats.mails_in;
    if (!g_capture_at.empty()) capture_mail(mail);
    if ((mail & 0xFFFF0000u) == kAxListMail && g_ucode == Microcode::Loaded) {  // the next frame's command list
        ++g_stats.ax_lists;
        if (g_aid_raised) {
            g_request_worst = std::max(g_request_worst, time_base() - g_aid_raised);
            g_aid_raised = 0;
        }
    }
    if (g_trace) dsp::trace::mail_to_dsp(mail, g_ucode == Microcode::Loaded);
    switch (g_ucode) {
        case Microcode::Rom: rom_mail(c, mail); break;
        case Microcode::Init: break;
        case Microcode::Loaded:
            g_core.cpu_mail = mail | 0x80000000u;
            run_dsp();
            break;
    }
}

uint16_t read_mail_low() {
    const uint32_t mail = g_core.dsp_mail.load();
    if (mail & 0x80000000u) {
        ++g_stats.mails_out;
        if (mail == (kAxFrameDone | 0x80000000u)) {
            ++g_stats.ax_frames;
            const unsigned voices = g_voices_now.exchange(0, std::memory_order_relaxed);
            g_stats.voice_frames += voices;
            g_stats.voices_max = std::max(g_stats.voices_max, voices);
        }
        if (g_trace) dsp::trace::mail_from_dsp(mail);
        g_core.dsp_mail.fetch_and(0x7FFFFFFFu);
        run_dsp();  // it may have been waiting for exactly this
    }
    return static_cast<uint16_t>(mail);
}

// The DSP's own bits of the control register (reset, interrupt, halt, init code, init) as they read now.
uint16_t microcode_control_read() {
    if ((g_dsp_bits & kInitCode) && time_base() >= g_init_code_end) g_dsp_bits &= static_cast<uint16_t>(~kInitCode);
    uint16_t bits = g_dsp_bits & (kInitCode | kInit);
    if (g_core.halted) bits |= kHalt;      // (a microcode can halt itself)
    if (g_core.ext_int) bits |= kAssert;   // (until the microcode takes the interrupt)
    return bits;                           // (reset reads 0: it is over at once)
}
// A write of them; what they read after it. The DSP runs last, so the CPU's next read finds the mail
// of a DSP that this write let go.
uint16_t microcode_control_write(uint16_t v) {
    const bool init_falls = (g_dsp_bits & kInit) && !(v & kInit);
    if (v & kReset) set_microcode(Microcode::Rom);
    g_dsp_bits = v & (kInitCode | kInit);
    if (init_falls) {
        // The 128 bytes the OS has put at the start of ARAM become the program: its test program,
        // always the same one, of which only the greeting matters.
        set_microcode(Microcode::Init);
        g_dsp_bits |= kInitCode;
    }
    if (g_dsp_bits & kInitCode) g_init_code_end = time_base() + kInitCodeTicks;
    g_core.halted = (v & kHalt) != 0;
    if ((v & kAssert) && g_ucode == Microcode::Loaded) {
        if (g_trace) dsp::trace::interrupt_dsp(g_core.cpu_mail);
        g_core.ext_int = true;
    }
    run_dsp();
    return microcode_control_read();
}

// --- ARAM DMA ---

void aram_dma(Cpu& c) {
    const uint32_t main_address = (uint32_t(g_ar[7]) << 16) | g_ar[8], aram_address = (uint32_t(g_ar[9]) << 16) | g_ar[10];
    const uint32_t count = ((uint32_t(g_ar[11]) << 16) | g_ar[12]) & 0x7FFFFFFFu;
    const bool from_aram = (g_ar[11] & 0x8000) != 0;
    if (count) {
        uint8_t* m = dsp::physical(&c, main_address, count);
        uint8_t* a = aram_base();
        if (from_aram) sync_decoder();  // (at once, unlike ar.cpp's: a frame given before may still read what is there)
        for (uint32_t done = 0; done < count;) {  // (the address wraps at ARAM's size)
            const uint32_t at = (aram_address + done) & static_cast<uint32_t>(kAramSize - 1);
            const uint32_t n = std::min<uint32_t>(count - done, static_cast<uint32_t>(kAramSize) - at);
            if (from_aram) std::memcpy(m + done, a + at, n);
            else std::memcpy(a + at, m + done, n);
            done += n;
        }
    }
    const uint32_t m2 = main_address + count, a2 = aram_address + count;
    g_ar[7] = static_cast<uint16_t>(m2 >> 16), g_ar[8] = static_cast<uint16_t>(m2);
    g_ar[9] = static_cast<uint16_t>(a2 >> 16), g_ar[10] = static_cast<uint16_t>(a2);
    g_ar[11] &= 0x8000, g_ar[12] = 0;
    raise_flag(kAram);
}

// --- audio DMA ---

// --- the disc's stream ---

DiscStream g_stream;
StreamMixer g_stream_mixer;
bool g_stream_used = false;     // since the start: until then none of this costs anything
uint64_t g_stream_t0 = 0, g_stream_samples = 0;  // the samples of the stream's clock accounted for since t0

bool dma_on() { return (g_dma_control & 0x8000) != 0; }

// Now, for what the game asks or tells the stream: never past the end of the DMA buffer playing. Where
// the DMA is behind, poll() has yet to say whether it catches up or the time is lost (a stall); a
// stream made further would play on for that long before the next stop or start was heard.
uint64_t stream_now() { return dma_on() ? std::min(time_base(), dma_end()) : time_base(); }

// AVF_AUDIO_TRACE: what the game did to the stream, and where in the sound played.
void trace_stream(const char* what, uint32_t a, uint32_t b = 0) {
    if (!g_trace) return;
    const uint64_t now = stream_now();
    dsp::trace::stream(what, a, b, g_stats.frames + (dma_on() && now > g_dma_t0 ? frames_in(now - g_dma_t0, g_dma_rate) : 0));
}

void stream_clock_restart(uint64_t t) { g_stream_t0 = t, g_stream_samples = 0; }
// The stream up to time `t`: its samples (silence while it doesn't play) go to the mixer if a
// DMA buffer will carry them, else they pass unheard.
void stream_advance(uint64_t t) {
    if (!g_stream_used || t <= g_stream_t0) return;
    const unsigned rate = ai_stream_rate();
    const uint64_t due = frames_in(t - g_stream_t0, rate);
    if (due <= g_stream_samples) return;
    const uint64_t n = due - g_stream_samples;
    g_stream_samples = due;
    const bool running = (g_ai_control & 1) != 0;
    if (!dma_on() || (!g_sink && !g_trace) || n > rate / 2) {
        if (running) g_stream.skip(n);
        return;
    }
    const int left = static_cast<int>(g_ai_volume & 0xFF), right = static_cast<int>((g_ai_volume >> 8) & 0xFF);
    for (uint64_t i = 0; i < n; ++i) {
        const auto s = running ? g_stream.next() : std::array<int16_t, 2>{};
        g_stream_mixer.push((s[0] * left) >> 8, (s[1] * right) >> 8);
    }
}
// From here on the stream's samples line up with a DMA buffer (or another rate) starting at `t`.
void stream_align(uint64_t t) {
    if (!g_stream_used) return;
    stream_advance(t);
    stream_clock_restart(t);
    g_stream_mixer.restart(ai_stream_rate(), g_dma_rate);
}

// After a stall (poll()): the DMA period of the time `was` starts at `now` instead. The disc's stream
// stood still for as long, so the two keep in step.
void start_period_late(uint64_t was, uint64_t now) {
    if (g_stream_used) g_stream_t0 += now - was;
    g_dma_t0 = now;
}

void play(Cpu* c, uint32_t source, uint32_t blocks) {
    ++g_stats.dma_periods;
    // (The first buffer is AX's silence before its first frame: not counted.)
    if (g_stats.dma_periods > 1 && g_stats.ax_frames == g_frames_at_last_buffer) {
        ++g_stats.late_buffers;
        trace_stream("late buffer (DSP control, 1: the last interrupt was answered with a list)", g_control, g_aid_raised ? 0 : 1);
    }
    g_frames_at_last_buffer = g_stats.ax_frames;
    const uint32_t frames = blocks * 8;
    g_stats.frames += frames;
    if (!g_sink && !g_trace) return;
    const uint8_t* p = dsp::physical(c, source, blocks * 32);
    static thread_local std::vector<int16_t> out;
    out.resize(size_t(frames) * 2);
    for (uint32_t i = 0; i < frames; ++i) {  // right, left in the buffer
        const auto s = [&](uint32_t k) { return static_cast<int16_t>((p[k] << 8) | p[k + 1]); };
        out[2 * i] = s(4 * i + 2);
        out[2 * i + 1] = s(4 * i);
    }
    if (g_stream_used) {
        stream_advance(dma_end());
        g_stream_mixer.add_to(out.data(), frames);
    }
    if (g_trace) dsp::trace::samples(out.data(), frames, true_rate(g_dma_rate));
    if (g_sink) g_sink(out.data(), frames, true_rate(g_dma_rate), g_sink_user);
}

// --- the sample counter's interrupt ---

uint32_t ai_counter();
constexpr uint32_t kAiRun = 1u << 0, kAiEnable = 1u << 2, kAiFlag = 1u << 3, kAiHold = 1u << 4;
constexpr uint32_t kAiInterrupt = 8;

void ai_service(Cpu& c) {
    g_ai_posted = false;
    if ((g_ai_control & (kAiEnable | kAiFlag)) != (kAiEnable | kAiFlag)) return;
    if (!call_interrupt_handler(c, kAiInterrupt)) return;  // masked by the OS: poll() posts it again when that changes
    if ((g_ai_control & (kAiEnable | kAiFlag)) == (kAiEnable | kAiFlag))
        rt::fatal(&c, "the AI's sample-counter interrupt (control %08X) is still raised after its handler ran", g_ai_control);
}
// Sets the flag if the counter has reached the timing since the last look, and raises the interrupt.
void ai_check() {
    if (g_ai_control & kAiRun) {
        const uint32_t counter = ai_counter(), to_timing = g_ai_timing - g_ai_checked;
        if (to_timing && counter - g_ai_checked >= to_timing && !(g_ai_control & kAiHold)) g_ai_control |= kAiFlag;
        g_ai_checked = counter;
    }
    if (!g_ai_posted && (g_ai_control & (kAiEnable | kAiFlag)) == (kAiEnable | kAiFlag) &&
        !(interrupt_mask() & (0x80000000u >> kAiInterrupt))) {
        g_ai_posted = true;
        post_interrupt(ai_service);
    }
}
uint64_t ai_deadline() {
    if ((g_ai_control & (kAiRun | kAiEnable | kAiFlag | kAiHold)) != (kAiRun | kAiEnable)) return UINT64_MAX;
    // The tick at which the counter, frames since t0 at the stream's rate, gets there.
    const uint32_t to_timing = g_ai_timing - g_ai_checked;
    const uint64_t frames = uint64_t{g_ai_checked - g_ai_counter} + (to_timing ? to_timing : uint64_t{1} << 32);
    return g_ai_counter_t0 + ticks_for(frames, ai_stream_rate());
}

void poll() {
    ai_check();
    if (active() && !g_line_posted) {  // raised while the OS had it masked
        const uint32_t mask = interrupt_mask();
        for (uint16_t flag : {kAid, kAram, kDspFlag})
            if ((active() & flag) && !(mask & (0x80000000u >> os_interrupt_for(flag)))) {
                update_line();
                break;
            }
    }
    if (!dma_on()) return;
    const uint64_t now = time_base();
    const uint64_t gap = g_last_poll ? now - g_last_poll : 0;
    g_last_poll = now;
    g_poll_gap_worst = std::max(g_poll_gap_worst, gap);
    const uint64_t end = dma_end();
    if (now < end) return;
    // The game hasn't answered the last buffer's interrupt yet, with interrupts off while the host
    // was held up, or its handler is still running (it acknowledges the interrupt first, and only then
    // names the next buffer): playing the next one now would play a buffer the game had no chance to
    // fill (old sound again, a click). It is played once the game has answered, and the sound catches up.
    // (Not when the game has the interrupt off or masked: it isn't listening. Nor in a stall, below.)
    const bool unanswered = (active() & kAid) && !(interrupt_mask() & (0x80000000u >> os_interrupt_for(kAid)));
    if ((unanswered || g_aid_handler) && now - end < kTimerHz / 10) return;
    // More than 100 ms behind (a stall): the time lost isn't made up. The sound goes on as if the clock
    // had stood still: the buffer that was due is played, late, and the next period starts now; or,
    // where the game hasn't answered yet, this period starts over. (A buffer left out here, or an
    // interrupt too many, made the music jump on by 5 ms, with a click.) The disc's stream waits too:
    // its music jumped on by the whole stall.
    const bool stalled = now - end >= kTimerHz / 10;
    if (stalled) {
        rt::log("audio: %llu ms behind, skipping ahead (the timers were last polled %llu ms before this: %s)",
                static_cast<unsigned long long>((now - end) * 1000 / kTimerHz), static_cast<unsigned long long>(gap * 1000 / kTimerHz),
                gap >= kTimerHz / 20 ? "the game's thread did not run, or ran without a safe point" : "the DMA fell behind while the timers were polled");
        ++g_stats.late_buffers;
        if (unanswered || g_aid_handler) {
            start_period_late(g_dma_t0, now);
            return;
        }
    }
    g_dma_late_worst = std::max(g_dma_late_worst, now - end);
    g_aid_raised = now;
    play(nullptr, g_dma_current, g_dma_blocks);
    if (stalled) start_period_late(end, now);
    else g_dma_t0 = end;
    g_dma_current = g_dma_source;
    g_dma_blocks = g_dma_control & 0x7FFF;
    if (!g_dma_blocks) rt::fatal(nullptr, "the audio DMA reloaded a buffer of 0 blocks");
    raise_flag(kAid);
}
uint64_t deadline() {
    uint64_t t = ai_deadline();
    if (dma_on()) t = std::min(t, dma_end());
    return t;
}

// --- registers ---

uint16_t dsp_read16(Cpu& c, uint32_t off) {
    switch (off) {
        case 0x00: return static_cast<uint16_t>(g_core.cpu_mail.load() >> 16);
        case 0x02: return static_cast<uint16_t>(g_core.cpu_mail.load());
        case 0x04: return static_cast<uint16_t>(g_core.dsp_mail.load() >> 16);
        case 0x06: return read_mail_low();
        case 0x0A: return (g_control & ~kMicrocodeBits) | (microcode_control_read() & kMicrocodeBits);
        case 0x30: return static_cast<uint16_t>(g_dma_source >> 16);
        case 0x32: return static_cast<uint16_t>(g_dma_source);
        case 0x36: return g_dma_control;
        case 0x3A: {
            if (!dma_on()) return 0;
            const uint64_t now = time_base();
            const uint64_t elapsed = now <= g_dma_t0 ? 0 : now - g_dma_t0;
            if (elapsed >= dma_duration()) return 0;
            const uint64_t played = frames_in(elapsed, g_dma_rate) / 8;
            const uint64_t left = played >= g_dma_blocks ? 0 : g_dma_blocks - played;
            return static_cast<uint16_t>(left > 0 ? left - 1 : 0);
        }
        default:
            if (off == 0x16) return g_ar[2] | 1;  // ARAM is ready
            if (off >= 0x12 && off < 0x2C) return g_ar[(off - 0x12) / 2];
            rt::fatal(&c, "load from DSP register %04X: not handled", off);
    }
}
void dsp_write16(Cpu& c, uint32_t off, uint16_t v) {
    switch (off) {
        case 0x00: g_cpu_mail_high = v; return;
        case 0x02: mail_to_dsp(c, (uint32_t(g_cpu_mail_high) << 16) | v); return;
        case 0x04: case 0x06: {
            // The mailbox from the DSP is the DSP's to write: the CPU's stores to it go nowhere and the
            // mail waiting stays as it is (this stopped the game). Said once.
            static bool said = false;
            if (!std::exchange(said, true)) rt::log("dsp: the CPU wrote %04X to the DSP's outgoing mailbox (%02X): ignored", v, off);
            return;
        }
        case 0x0A: {
            // Bits 12-15 have nothing behind them: written, they do nothing (this stopped the game). Said once.
            static bool said_top = false;
            if ((v & 0xF000) && !std::exchange(said_top, true)) rt::log("dsp: DSP control written with %04X: its top four bits do nothing", v);
            v &= 0x0FFF;
            // Flags first (a 1 clears one; ARAM busy kept; the enables from the write): the DSP may run
            // on this write and raise its interrupt anew.
            g_answered |= v & g_control & kFlags;
            g_control = static_cast<uint16_t>((g_control & 0x0200) | (v & 0x0150) | (g_control & kFlags & ~v));
            const uint16_t ucode = microcode_control_write(v) & kMicrocodeBits;
            if (v & kReset) {
                stream_advance(stream_now());
                g_dma_control = 0;
            }
            g_control = static_cast<uint16_t>((g_control & ~kMicrocodeBits) | ucode);
            update_line();
            return;
        }
        case 0x30: g_dma_source = (g_dma_source & 0xFFFF) | (uint32_t(v & 0x1FFF) << 16); return;
        case 0x32: g_dma_source = (g_dma_source & 0xFFFF0000u) | (v & 0xFFE0); return;
        case 0x36: {
            const bool was = dma_on();
            stream_advance(stream_now());
            g_dma_control = v;
            if (!was && dma_on()) {  // starts with the source as it is now; asks for the next at once
                g_dma_current = g_dma_source;
                g_dma_blocks = v & 0x7FFF;
                if (!g_dma_blocks) rt::fatal(&c, "the audio DMA was started with 0 blocks");
                g_dma_t0 = time_base();
                g_last_poll = g_dma_t0;
                stream_align(g_dma_t0);
                note_deadline(dma_end());  // the poll clock: set by the game's code, not an interrupt
                if (g_trace) dsp::trace::event("audio DMA started: source", g_dma_source), dsp::trace::event("audio DMA started: blocks", g_dma_blocks);
                raise_flag(kAid);
            } else if (g_trace && was != dma_on()) {
                dsp::trace::event("audio DMA control written", v);
            }
            return;
        }
        default:
            if (off >= 0x12 && off < 0x2C) {
                g_ar[(off - 0x12) / 2] = v;
                if (off == 0x2A) aram_dma(c);
                return;
            }
            rt::fatal(&c, "store of %04X to DSP register %04X: not handled", v, off);
    }
}
uint32_t dsp_read(Cpu& c, uint32_t a, unsigned size) {
    const uint32_t off = a & 0x1FF;
    if (size == 2) return dsp_read16(c, off);
    if (size == 4) {
        const uint32_t hi = dsp_read16(c, off);
        return (hi << 16) | dsp_read16(c, off + 2);
    }
    rt::fatal(&c, "load of %u bytes from DSP register %04X", size, off);
}
void dsp_write(Cpu& c, uint32_t a, uint32_t v, unsigned size) {
    const uint32_t off = a & 0x1FF;
    if (size == 2) return dsp_write16(c, off, static_cast<uint16_t>(v));
    if (size == 4) {
        dsp_write16(c, off, static_cast<uint16_t>(v >> 16));
        return dsp_write16(c, off + 2, static_cast<uint16_t>(v));
    }
    rt::fatal(&c, "store of %u bytes to DSP register %04X", size, off);
}

uint32_t ai_counter() {
    uint32_t n = g_ai_counter;
    if (g_ai_control & 1) {
        n += static_cast<uint32_t>(frames_in(time_base() - g_ai_counter_t0, ai_stream_rate()));
    }
    return n;
}
void ai_counter_restart(uint32_t value) {
    g_ai_counter = g_ai_checked = value;
    g_ai_counter_t0 = time_base();
}
uint32_t ai_read(Cpu& c, uint32_t a, unsigned size) {
    if (size != 4) rt::fatal(&c, "load of %u bytes from AI register %08X", size, a);
    switch (a & 0x1F) {
        case 0x00: return g_ai_control;
        case 0x04: return g_ai_volume;
        case 0x08:
            g_ai_counter_read_at.store(time_base(), std::memory_order_relaxed);
            return ai_counter();
        case 0x0C: return g_ai_timing;
        default: rt::fatal(&c, "load from AI register %08X: not handled", a);
    }
}
void ai_write(Cpu& c, uint32_t a, uint32_t v, unsigned size) {
    if (size != 4) rt::fatal(&c, "store of %u bytes to AI register %08X", size, a);
    switch (a & 0x1F) {
        case 0x00: {
            ai_check();  // (the time until now by the old settings)
            stream_advance(stream_now());
            if (g_trace && ((v ^ g_ai_control) & 0x42)) dsp::trace::event("AI control written (rates changed)", v);
            const uint32_t counter = ai_counter();
            if (((v ^ g_ai_control) & 3) && g_stream_used) trace_stream("clock (bit 0 runs, bit 1 48 kHz)", v & 3);
            if ((v ^ g_ai_control) & 3) ai_counter_restart(counter);  // run, stop or another stream rate, keeping the count
            const uint32_t stream_rate = ai_stream_rate();
            g_ai_control = (v & 0x57) | (g_ai_control & ~v & kAiFlag);
            if (v & 0x20) ai_counter_restart(0);
            const unsigned rate = (v & 0x40) ? 32000 : 48000;
            if (rate != g_dma_rate) {
                g_dma_rate = rate;
                rt::log("audio: DMA rate %u Hz", rate);
                stream_align(stream_now());
            } else if (stream_rate != ai_stream_rate()) {
                stream_clock_restart(stream_now());
                g_stream_mixer.restart(ai_stream_rate(), g_dma_rate);
            }
            ai_check();
            note_deadline(ai_deadline());
            return;
        }
        case 0x04:
            if (v != g_ai_volume) trace_stream("volume (right, left)", v);
            stream_advance(stream_now());
            g_ai_volume = v;
            return;
        case 0x08:
            ai_check();
            ai_counter_restart(v);
            note_deadline(ai_deadline());
            return;
        case 0x0C:
            ai_check();
            g_ai_timing = v;
            note_deadline(ai_deadline());
            return;
        default: rt::fatal(&c, "store of %08X to AI register %08X: not handled", v, a);
    }
}

}  // namespace

uint64_t ai_counter_next_step() {
    if (!(g_ai_control & 1)) return UINT64_MAX;
    const uint64_t now = time_base(), read = g_ai_counter_read_at.load(std::memory_order_relaxed);
    if (now - read > kTimerHz / 10000) return UINT64_MAX;  // not read in the last 100 us: no loop is timing it
    // The tick at which the count (frames since t0 at the stream rate) goes up by one.
    const unsigned rate = ai_stream_rate();
    return g_ai_counter_t0 + ticks_for(frames_in(now - g_ai_counter_t0, rate) + 1, rate);
}

void ai_line_up_clocks(Cpu& c) {
    constexpr uint32_t kControl = 0xCC006C00u;
    // The counter from 0, stopped, the stream at 32 kHz.
    ai_write(c, kControl, (g_ai_control & ~3u) | 0x20u, 4);
}

namespace dsp {
uint8_t* physical(Cpu* c, uint32_t address, uint32_t size) {
    const uint32_t a = address & 0x1FFFFFFFu;  // the DSP's DMA ignores the cached/uncached segment bits
    constexpr uint32_t main_size = 0x01800000u;
    if (a < main_size && size <= main_size - a) return rt::guest_ptr(0x80000000u | a);
    rt::fatal(c, "the DSP reached %u bytes at %08X: outside main memory", size, address);
}
}  // namespace dsp

namespace dsp::trace {
Lateness take_lateness() {
    const auto us = [](uint64_t ticks) {
        constexpr uint64_t max_ticks = uint64_t{UINT32_MAX} * kTimerHz / 1'000'000;
        if (ticks > max_ticks) return UINT32_MAX;
        return static_cast<uint32_t>(ticks * 1'000'000 / kTimerHz);
    };
    return {us(std::exchange(g_poll_gap_worst, 0)), us(std::exchange(g_dma_late_worst, 0)), us(std::exchange(g_request_worst, 0))};
}
}  // namespace dsp::trace

uint8_t* aram_base() {
    if (!g_aram) g_aram = std::make_unique<uint8_t[]>(kAramSize);  // zeroed
    return g_aram.get();
}

void init_audio() {
    map_mmio({0xCC005000u, 0xCC005200u, "the DSP", dsp_read, dsp_write});
    map_mmio({0xCC006C00u, 0xCC006C20u, "the audio interface", ai_read, ai_write});
    add_timer_source(poll, deadline);
    g_core.aram = aram_base();
    g_core.memory = [](void*, uint32_t address, uint32_t bytes) { return dsp::physical(nullptr, address, bytes); };
    static bool started = false;  // (once: a restart of the game comes here again)
    if (!started) {
        started = true;
        if (const char* ax = std::getenv("AVF_AX"); ax && *ax) {
            if (!std::strcmp(ax, "lifted")) g_ax_mode = AxMode::Lifted;
            else if (!std::strcmp(ax, "check")) g_ax_mode = AxMode::Check;
            else if (std::strcmp(ax, "native")) rt::fatal(nullptr, "AVF_AX=%s: not native, lifted or check", ax);
            rt::log("dsp: the AX microcode runs %s", g_ax_mode == AxMode::Lifted  ? "lifted"
                                                     : g_ax_mode == AxMode::Check ? "lifted, checked against the native one"
                                                                                  : "native");
        }
    }
    g_core.irq = [](void*) {
        check::g_lifted_irqs += check::g_active;
        raise_flag(kDspFlag);
    };
    g_core.rom = rom_entry;
    g_trace = dsp::trace::init();
    if (auto path = rt::environment_path("AVF_DSP_CAPTURE"); !path.empty() && g_capture_path.empty()) {
        g_capture_path = std::move(path);
        const char* at = std::getenv("AVF_DSP_CAPTURE_AT");
        // Frame numbers from 1, in increasing order: the capture waits for the first of them, so one
        // out of order (or a "-1", which strtoull read as 2^64 - 1) was never reached, and nor was any after it.
        for (std::string_view list = at && *at ? at : "2000";;) {
            const size_t comma = list.find(',');
            const auto frame = rt::parse_integer<uint64_t>(list.substr(0, comma));
            if (!frame || *frame == 0 || (!g_capture_at.empty() && *frame <= g_capture_at.back()))
                rt::fatal(nullptr, "AVF_DSP_CAPTURE_AT: \"%s\" is not a list of frame numbers from 1, in increasing order", at);
            g_capture_at.push_back(*frame);
            if (comma == list.npos) break;
            list.remove_prefix(comma + 1);
        }
        g_capture_several = g_capture_at.size() > 1;
    }
    g_core.dma_hook = [](void*, unsigned control, unsigned at, unsigned words, const uint8_t* p) {
        if (check::g_active && (control & 1))
            check::g_lifted_writes.emplace_back(static_cast<uint32_t>(p - rt::guest_ptr(0x80000000u)), words * 2);
        const bool voice = at == kAxPbAt && words == g_ax_pb_words && !(control & 1);
        if (voice && ((p[2 * kAxPbState] << 8) | p[2 * kAxPbState + 1]) == 1)
            g_voices_now.fetch_add(1, std::memory_order_relaxed);
        if (g_trace) dsp::trace::dma(control, at, words, p, voice);
    };
    g_core.fatal = [](void*, const char* message) { rt::fatal(nullptr, "%s", message); };
    set_microcode(Microcode::Rom);
    g_stream.cancel();
    g_stream_used = false;
    g_ai_posted = false;
}

void disc_stream_prepare(uint32_t disc_offset, uint32_t bytes) {
    if (!bytes || ((disc_offset | bytes) & (DiscStream::kBlock - 1)))
        rt::fatal(nullptr, "the disc was asked to stream %X bytes of audio at %08X: not a whole number of blocks", bytes, disc_offset);
    if (!g_stream_used) {  // the mixer's queue starts with the DMA buffer now playing
        g_stream_used = true;
        stream_clock_restart(dma_on() ? g_dma_t0 : time_base());
        g_stream_mixer.restart(ai_stream_rate(), g_dma_rate);
    }
    stream_advance(stream_now());
    trace_stream(g_stream.playing() ? "next track (disc offset, bytes)" : "track (disc offset, bytes)", disc_offset, bytes);
    g_stream.prepare(disc_offset, bytes);
}
void disc_stream_expect(uint32_t disc_offset, uint32_t bytes) {
    if (!bytes || ((disc_offset | bytes) & (DiscStream::kBlock - 1))) return;  // (disc_stream_prepare says so)
    stream_advance(stream_now());
    g_stream.expect(disc_offset, bytes);
}
void disc_stream_stop_at_end() {
    trace_stream("stop at the end, of", g_stream.track_start());
    stream_advance(stream_now());
    g_stream.stop_at_end();
}
void disc_stream_cancel() {
    stream_advance(stream_now());
    trace_stream("cancel at", g_stream.address(), g_stream.playing());
    g_stream.cancel();
}
bool disc_stream_playing() {
    stream_advance(stream_now());
    return g_stream.playing();
}
uint32_t disc_stream_address() {
    stream_advance(stream_now());
    return g_stream.address();
}
uint32_t disc_stream_start() {
    stream_advance(stream_now());
    return g_stream.track_start();
}
uint32_t disc_stream_length() {
    stream_advance(stream_now());
    return g_stream.track_length();
}
bool disc_stream_ready() { return g_stream.bytes.ready(); }
void set_disc_stream_reader(DiscStreamReader reader) { g_stream.bytes.set_reader(reader); }

void dsp_interrupt_enables(uint32_t os_mask) {
    uint16_t enables = 0;
    if (!(os_mask & (0x80000000u >> 5))) enables |= kAid << 1;
    if (!(os_mask & (0x80000000u >> 6))) enables |= kAram << 1;
    if (!(os_mask & (0x80000000u >> 7))) enables |= kDspFlag << 1;
    g_control = static_cast<uint16_t>((g_control & ~0x0150u) | enables);
    g_ai_control = (g_ai_control & ~kAiEnable) | ((os_mask & (0x80000000u >> kAiInterrupt)) ? 0 : kAiEnable);
    if (g_ai_control & kAiFlag) ai_check();
    update_line();
}
void set_audio_sink(AudioSink sink, void* user) {
    g_sink = sink;
    g_sink_user = user;
}
const AudioStats& audio_stats() {
    g_stats.dsp_runs = g_dsp_runs.load(std::memory_order_relaxed);
    g_stats.dsp_ns = g_dsp_ns.load(std::memory_order_relaxed);
    return g_stats;
}
void audio_report() {
    static AudioStats last;
    const AudioStats& a = audio_stats();
    const auto d = [](uint64_t now, uint64_t before) { return static_cast<unsigned long long>(now - before); };
    const uint64_t buffers = a.dma_periods - last.dma_periods, frames = a.ax_frames - last.ax_frames;
    const double per_buffer = buffers ? double(frames) / double(buffers) : 0.0;
    rt::log("  sound: %llu DMA buffers, %.2f AX frames each, %llu late; %llu command lists; voices mixed %.1f a frame, %u at most; "
            "%llu mails in and %llu out",
            d(a.dma_periods, last.dma_periods), per_buffer, d(a.late_buffers, last.late_buffers), d(a.ax_lists, last.ax_lists),
            frames ? double(a.voice_frames - last.voice_frames) / double(frames) : 0.0, a.voices_max, d(a.mails_in, last.mails_in),
            d(a.mails_out, last.mails_out));
    const double played_ms = double(a.frames - last.frames) * 1000.0 / true_rate(g_dma_rate), dsp_ms = double(a.dsp_ns - last.dsp_ns) / 1e6;
    rt::log("  the DSP: %.3f ms of host time an AX frame (%.2f%% of the sound's time) in %.1f runs a frame", frames ? dsp_ms / double(frames) : 0.0,
            played_ms > 0 ? dsp_ms / played_ms * 100.0 : 0.0, frames ? double(a.dsp_runs - last.dsp_runs) / double(frames) : 0.0);
    if (g_stream_used)
        rt::log("  the disc's stream: %s, %llu of its samples came late and %llu reads failed since the start",
                g_stream.playing() ? "playing" : "stopped", static_cast<unsigned long long>(g_stream.late_samples()),
                static_cast<unsigned long long>(g_stream.bytes.failures()));
    if (g_ax_mode == AxMode::Check)
        rt::log("  AVF_AX=check: %llu runs of the AX microcode compared, %llu differed, %llu went into the ROM (not compared)",
                static_cast<unsigned long long>(check::g_runs), static_cast<unsigned long long>(check::g_differences),
                static_cast<unsigned long long>(check::g_rom_runs));
    last = a;
    g_stats.voices_max = 0;
}

}  // namespace avf
