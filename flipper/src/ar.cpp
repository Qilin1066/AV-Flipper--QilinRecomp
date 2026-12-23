// The audio RAM library's replacements (dolphin/ar): the 16 MB of ARAM behind
// the DSP, which the game uses as a second store for its data (sound above all).
//
// ARQ, the queue of transfers above this, is plain code and stays lifted. It
// starts one transfer at a time with ARStartDMA and is told of each one's end
// through the callback it registers; the console raises the ARAM interrupt
// for that and the library's handler calls the callback, so here the
// callback runs as an interrupt when the transfer's time has passed.
//
// A transfer copies between main memory and ARAM at 32 bytes in 246 cycles
// of the 486 MHz processor, about 63 MB a second: the rate Dolphin's authors
// measured on a console. The copy itself is made when the transfer starts,
// since nothing may touch either end before it is reported done. One into main
// memory that the GPU may still be reading (gpu_has_read) is made at its end
// instead, which comes once the GPU is past it. The games ask the status until it
// is done or queue it with ARQ, which waits for the callback; what doesn't wait
// finds the bytes there with the next frame (land_before_frame).
#include <vector>
#include <cstring>

#include "build.hpp"
#include "boot.hpp"
#include "gpu.hpp"
#include "later.hpp"
#include "load_trace.hpp"
#include "os.hpp"

#ifdef AVF_DEVICES_STANDALONE
// Without the audio layer (this file's test; every build until that layer is
// merged): a block of this file's own, under the names it will have there.
namespace avf {
inline constexpr uint32_t kAramSize = 16u << 20;
uint8_t* aram_base() {
    static uint8_t* block = new uint8_t[kAramSize]();
    return block;
}
void ai_line_up_clocks(qilin::rt::Cpu& c);  // (the test has one)
}  // namespace avf
#else
#include "texture.hpp"
#include "audio.hpp"  // uint8_t* aram_base() and kAramSize: the block is the audio layer's (the DSP's accelerator reads it)
#endif

namespace avf {
namespace rt = qilin::rt;
using rt::Cpu;

namespace {

constexpr uint32_t kUserBase = 0x4000;  // the first 16 KiB are the audio library's own

uint32_t g_callback = 0;
bool g_initialised = false, g_in_flight = false;
// g_block_lengths: where ARAlloc notes the next block's length, from g_lengths_start (ARInit's array).
uint32_t g_stack_pointer = kUserBase, g_free_blocks = 0, g_block_lengths = 0, g_lengths_start = 0;

// (lengths[], count) -> the first address the game may use. `lengths` is the
// caller's array, where ARAlloc notes each block's size.
void ARInit(Cpu& c) {
    if (!g_initialised) {
        g_initialised = true;
        g_callback = 0;
        g_block_lengths = g_lengths_start = c.r[3];
        g_free_blocks = c.r[4];
    }
    c.r[3] = kUserBase;
}
void ARAlloc(Cpu& c) {  // (length) -> the block's address in ARAM
    const uint32_t length = c.r[3], at = g_stack_pointer;
    if (!g_initialised || g_free_blocks == 0)
        rt::fatal(&c, "ARAlloc(%u) with no block left to note it in (ARInit gave %s)", length, g_initialised ? "fewer" : "none: not called");
    if (uint64_t{at} + length > kAramSize) rt::fatal(&c, "ARAlloc(%u) at %08X: past the end of ARAM", length, at);
    g_stack_pointer += length;
    rt::poke32(g_block_lengths, length);
    g_block_lengths += 4;
    --g_free_blocks;
    c.r[3] = at;
}
// (length*) -> the stack's new top: the last block ARAlloc gave is given back (AV-Flipper, 801E3B5C).
void ARFree(Cpu& c) {
    if (!g_initialised || g_block_lengths == g_lengths_start) rt::fatal(&c, "ARFree with no block allocated");
    g_block_lengths -= 4;
    const uint32_t length = rt::peek32(g_block_lengths);
    if (c.r[3]) rt::poke32(c.r[3], length);
    ++g_free_blocks;
    g_stack_pointer -= length;
    c.r[3] = g_stack_pointer;
}
void ARRegisterDMACallback(Cpu& c) {  // (callback) -> the one before
    const uint32_t was = g_callback;
    g_callback = c.r[3];
    c.r[3] = was;
}

// Whether a transfer is under way: the DSP control register's bit for it, as the SDK gives it
// (800D3270). The games loop on it around transfers they start themselves.
void ARGetDMAStatus(Cpu& c) {
    status_poll(c);
    c.r[3] = g_in_flight ? 0x200u : 0u;
}
void ARGetBaseAddress(Cpu& c) { c.r[3] = kUserBase; }
void ARGetSize(Cpu& c) { c.r[3] = kAramSize; }

// A transfer into main memory: made at `due`, or as soon after as the GPU has read `given`.
struct Landing {
    uint32_t main, aram, length;
    uint64_t given, due;
    bool pending;  // not made yet
};
Landing g_landing{};
void land() {
    std::memcpy(rt::guest_ptr(0x80000000u | g_landing.main), aram_base() + g_landing.aram, g_landing.length);
    g_load_trace.note(time_base(), g_landing.main, g_landing.length, false, g_landing.aram);
    g_landing.pending = false;
}
void land_late(uint64_t held = 0) {
    land();
    if (const uint64_t now = time_base(); now > g_landing.due) gpu_kept_load(now - g_landing.due, held);
}
// The next frame is given to the GPU and the console's transfer would be over: it may use the
// bytes, so the game waits for the GPU to be done with the last one.
void land_before_frame() {
    if (!g_landing.pending || time_base() < g_landing.due) return;
    const uint64_t from = time_base();
    if (!gpu_has_read(g_landing.given)) sync_decoder();
    land_late(time_base() - from);
}
void end_transfer(Cpu& c) {  // as an interrupt
    if (g_landing.pending) {
        if (!gpu_has_read(g_landing.given)) return run_after(ticks_from_us(250), end_transfer);
        land_late();
    }
    g_in_flight = false;
    if (g_callback) guest_callback(c, g_callback, 0, 0);
}

// (direction, main memory address, ARAM address, length): 0 to ARAM, 1 from
// it. The hardware's registers drop the low five bits of each.
void ARStartDMA(Cpu& c) {
    const uint32_t to_main = c.r[3], main = c.r[4] & 0x03FFFFE0u, aram = c.r[5] & 0x03FFFFE0u, length = c.r[6] & ~0x1Fu;
    if (to_main > 1) rt::fatal(&c, "ARStartDMA: direction %u", to_main);
    if (g_in_flight) rt::fatal(&c, "ARStartDMA(%u, %08X, %08X, %u) while a transfer is in flight", to_main, c.r[4], c.r[5], c.r[6]);
    if (uint64_t{main} + length > build::current().memory_size || uint64_t{aram} + length > kAramSize)
        rt::fatal(&c, "ARStartDMA(%u, %08X, %08X, %u): outside main memory or ARAM", to_main, c.r[4], c.r[5], c.r[6]);
    uint8_t* m = rt::guest_ptr(0x80000000u | main);
    uint8_t* a = aram_base() + aram;
    const uint64_t given = gpu_given();
    const uint64_t ticks = uint64_t{length / 32} * 246 * kTimerHz / 486000000u;
    g_landing = {main, aram, length, given, time_base() + ticks, to_main && !gpu_has_read(given)};
#ifndef AVF_DEVICES_STANDALONE
    if (!to_main) gx::sent_over(a, length);
    else if (static bool said = false; !said && gx::copy_on_its_way(a, length))
        said = true, rt::log("ar: the game reads an EFB copy back from the audio RAM (%08X) before the GPU's picture of it came there", aram);
#endif
    if (!to_main) std::memcpy(a, m, length);
    else if (!g_landing.pending) land();
#ifndef AVF_DEVICES_STANDALONE
    if (!to_main) gx::copy_sent(main, length, a, gpu_has_read, given);  // (an EFB copy's memory: texture.hpp)
#endif
    before_next_frame(land_before_frame);
    g_in_flight = true;
    if (devices_log()) {
        static uint64_t count = 0, bytes = 0;
        ++count, bytes += length;
        if ((count & (count - 1)) == 0 || count % 1024 == 0)  // 1, 2, 4 ... then every 1024th
            rt::log("ar: transfer %llu (%s ARAM %08X, main %08X, %u bytes); %llu KiB so far", static_cast<unsigned long long>(count),
                    to_main ? "from" : "to", aram, main, length, static_cast<unsigned long long>(bytes >> 10));
    }
    run_after(ticks, end_transfer);
}

const build::Native kReplacements[] = {
    {"__AI_SRC_INIT", ai_line_up_clocks},
    {"ARRegisterDMACallback", ARRegisterDMACallback},
    {"ARStartDMA", ARStartDMA},
    {"ARGetDMAStatus", ARGetDMAStatus},
    {"ARGetBaseAddress", ARGetBaseAddress},
    {"ARGetSize", ARGetSize},
    {"ARAlloc", ARAlloc},
    {"ARFree", ARFree},
    {"ARInit", ARInit},
};

}  // namespace

std::span<const rt::Provided> ar_replacements() {
    static std::vector<rt::Provided> at;  // (the running build's addresses)
    return build::resolve(kReplacements, at);
}

}  // namespace avf
