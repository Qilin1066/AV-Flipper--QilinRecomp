// The audio RAM replacements (ar.cpp) over synthetic guest memory: the
// allocator (ARFree too), transfers both ways and when their callback comes; and what the
// expansion interface says of its ports (exi.cpp).
#include <cstring>

#include "boot.hpp"
#include "card.hpp"
#include "device_harness.hpp"
#include "builds.hpp"

namespace rt = qilin::rt;
using namespace harness;

namespace {
bool card[2] = {};
bool gpu_reading = false;     // the GPU hasn't read all it was given
unsigned loads_kept = 0;
}
namespace avf {
uint8_t* aram_base();  // ar.cpp's own block in this build
bool card_present(uint32_t slot) { return slot < 2 && card[slot]; }
void status_poll(rt::Cpu& c, uint32_t) { harness::deliver(c); }
void ai_line_up_clocks(rt::Cpu&) {}  // dsp.cpp's
// gpu.cpp's
uint64_t gpu_given() { return 7; }
bool gpu_has_read(uint64_t given) { return given == 7 && !gpu_reading; }
void gpu_kept_load(uint64_t, uint64_t) { ++loads_kept; }
void (*next_frame)() = nullptr;
void before_next_frame(void (*land)()) { next_frame = land; }
void sync_decoder() { gpu_reading = false; }
}

int main(int argc, char** argv) {
    qilin::set_running_build(qilin::pinned_build());  // (the places of GEZE8P, the build these tests are written for: builds.cpp)
    rt::init({{}, {}});
    auto cpu = rt::new_cpu();
    constexpr uint32_t lengths = 0x80100000, from = 0x80200000, to = 0x80300000, id = 0x80100100, cb = 0x80200040;
    const auto call_in = [&](std::span<const rt::Provided> table, const char* name, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        cpu.r[3] = a, cpu.r[4] = b, cpu.r[5] = c, cpu.r[6] = d;
        for (const auto& r : table)
            if (std::strcmp(name, r.name) == 0) { r.fn(cpu); return cpu.r[3]; }
        std::fprintf(stderr, "unknown replacement: %s\n", name);
        ++failures;
        return 0xDEADBEEFu;
    };
    const auto ar = [&](const char* name, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0, uint32_t d = 0) {
        return call_in(avf::ar_replacements(), name, a, b, c, d);
    };
    const auto exi = [&](uint32_t channel, uint32_t device) { return call_in(avf::exi_replacements(), "EXIGetID", channel, device, id, 0); };
    const auto us = [](uint64_t n) { return n * avf::kTimerHz / 1000000; };

    if (argc > 1 && std::strcmp(argv[1], "--free-too-many") == 0) {  // (flipper_ar_free_test: stops, naming it)
        ar("ARInit", lengths, 3);
        ar("ARAlloc", 0x1000);
        ar("ARFree", 0);
        ar("ARFree", 0);  // one more than was allocated
        std::fprintf(stderr, "FAIL: a second ARFree went on\n");
        return 1;
    }

    if (argc > 1 && std::strcmp(argv[1], "--unwired") == 0) {  // (flipper_exi_unwired_test: stops, naming it)
        exi(1, 1);  // channels 1 and 2 have device 0 only
        std::fprintf(stderr, "FAIL: EXIGetID(1, 1) answered\n");
        return 1;
    }

    check(ar("ARInit", lengths, 3) == 0x4000 && ar("ARInit", lengths, 3) == 0x4000, "ARInit gives the first free address, each time");
    check(ar("ARAlloc", 0x1000) == 0x4000 && ar("ARAlloc", 0x2000) == 0x5000 && rt::peek32(lengths) == 0x1000 &&
          rt::peek32(lengths + 4) == 0x2000, "blocks are stacked, their lengths noted in the caller's array");
    constexpr uint32_t freed = 0x80100200;
    check(ar("ARFree", freed) == 0x5000 && rt::peek32(freed) == 0x2000, "ARFree gives back the last block: the new top, the length freed");
    check(ar("ARAlloc", 0x800) == 0x5000 && rt::peek32(lengths + 4) == 0x800 && ar("ARAlloc", 0x100) == 0x5800,
          "the freed room and its slot in the array are used again");
    check(ar("ARFree", 0) == 0x5800 && ar("ARFree", freed) == 0x5000 && rt::peek32(freed) == 0x800 && ar("ARFree", freed) == 0x4000 &&
              rt::peek32(freed) == 0x1000 && ar("ARAlloc", 0x3000) == 0x4000,
          "blocks are freed last first (the length pointer may be null), down to the first");
    check(ar("ARRegisterDMACallback", cb) == 0 && ar("ARRegisterDMACallback", cb) == cb, "registering returns the callback before");

    for (uint32_t i = 0; i < 0x2000; ++i) rt::poke8(from + i, static_cast<uint8_t>(i * 7 + (i >> 8)));
    ar("ARStartDMA", 0, from, 0x4000, 0x2000);
    check(std::memcmp(avf::aram_base() + 0x4000, rt::guest_ptr(from), 0x2000) == 0, "main memory to ARAM");
    advance(cpu, us(100));
    check(callbacks.empty(), "8 KiB isn't done after 100 microseconds");
    advance(cpu, us(40));
    check(callbacks.size() == 1 && callbacks[0].fn == cb, "it is after 130 (63 MB a second), and the callback says so once");
    ar("ARStartDMA", 1, to, 0x4000, 0x2000);
    check(std::memcmp(rt::guest_ptr(to), rt::guest_ptr(from), 0x2000) == 0, "ARAM to main memory");
    advance(cpu, us(200));
    check(callbacks.size() == 2, "each transfer ends with one callback");
    // F-Zero GX loads a face over one that a frame it has just given to the GPU still draws.
    gpu_reading = true;
    std::memset(rt::guest_ptr(to), 0xEE, 0x2000);
    ar("ARStartDMA", 1, to, 0x4000, 0x2000);
    advance(cpu, us(3000));
    check(*rt::guest_ptr(to) == 0xEE && *rt::guest_ptr(to + 0x1FFF) == 0xEE && callbacks.size() == 2, "a transfer to main memory the GPU may still read hasn't written, nor ended");
    gpu_reading = false;
    check(*rt::guest_ptr(to) == 0xEE, "(nor by itself)");
    advance(cpu, us(300));
    check(std::memcmp(rt::guest_ptr(to), rt::guest_ptr(from), 0x2000) == 0 && callbacks.size() == 3 && loads_kept == 1, "it does both once the GPU has read what it was given before");
    gpu_reading = true;
    ar("ARStartDMA", 0, from, 0x4000, 0x2000);
    advance(cpu, us(140));
    check(callbacks.size() == 4 && loads_kept == 1, "one to ARAM ends on time whatever the GPU reads");
    gpu_reading = false;
    // A game that doesn't ask: the next frame it gives the GPU finds the bytes.
    gpu_reading = true;
    std::memset(rt::guest_ptr(to), 0xEE, 0x2000);
    ar("ARStartDMA", 1, to, 0x4000, 0x2000);
    avf::next_frame();
    check(*rt::guest_ptr(to) == 0xEE && gpu_reading, "a frame given before the console's transfer would be over changes nothing");
    advance(cpu, us(3000));
    check(*rt::guest_ptr(to) == 0xEE && callbacks.size() == 4, "(kept, the GPU still reading)");
    avf::next_frame();
    check(!gpu_reading && std::memcmp(rt::guest_ptr(to), rt::guest_ptr(from), 0x2000) == 0 && loads_kept == 2, "one given after waits for the GPU, and the bytes are there first");
    advance(cpu, us(300));
    check(callbacks.size() == 5 && loads_kept == 2, "and the transfer ends once");
    callbacks.resize(2);

    // The registers hold addresses and the length in 32-byte units.
    std::memset(avf::aram_base() + 0x5000, 0, 0x100);
    std::memset(rt::guest_ptr(from), 0x5A, 0x100);
    ar("ARStartDMA", 0, from + 0x11, 0x5007, 0x47);
    const uint8_t* a = avf::aram_base() + 0x5000;
    check(a[0] == 0x5A && a[0x3F] == 0x5A && a[0x40] == 0, "odd addresses and lengths are rounded down to 32 bytes");
    advance(cpu, us(10));
    check(callbacks.size() == 3, "a short transfer is a short wait");
    ar("ARRegisterDMACallback", 0);
    ar("ARStartDMA", 0, from, 0x4000, 0x20);
    advance(cpu, us(10));
    check(callbacks.size() == 3, "without a callback a transfer just ends");
    ar("ARStartDMA", 0, from, 0x4000, 0x20);  // (a second one starting shows the first had ended)
    advance(cpu, us(10));
    // Super Monkey Ball's own transfers wait by asking whether one is under way.
    qilin::set_running_build(*qilin::region_for("GMBE8P", 0));
    check(ar("ARGetDMAStatus") == 0 && ar("ARGetBaseAddress") == 0x4000 && ar("ARGetSize") == 16u << 20, "no transfer under way; ARAM's first free address and size");
    ar("ARStartDMA", 0, from, 0x4000, 0x2000);
    check(ar("ARGetDMAStatus") != 0 && (advance(cpu, us(140)), ar("ARGetDMAStatus")) == 0, "a transfer is under way until its time has passed");
    qilin::set_running_build(qilin::pinned_build());

    check(exi(0, 2) == 1 && rt::peek32(id) == 0, "serial port 1 answers as a bare connector: no Broadband Adapter");
    check(exi(0, 0) == 0 && exi(1, 0) == 0, "an empty card slot has no ID");
    card[0] = true;
    check(exi(0, 0) == 1 && rt::peek32(id) == 16 && exi(1, 0) == 0, "a slot with a card gives the card's size");
    qilin::set_running_build(*qilin::region_for("GFZJ8P", 0));
    const auto line = [&](uint32_t channel, uint32_t fn) { return call_in(avf::exi_replacements(), "EXISetExiCallback", channel, fn, 0, 0); };
    check(line(0, cb) == 0 && line(2, cb + 4) == 0 && line(0, 0) == cb && line(2, 0) == cb + 4, "each channel's interrupt callback is remembered");
    return failures ? 1 : 0;
}
