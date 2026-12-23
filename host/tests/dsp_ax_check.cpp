// dsp_ax_check <main.dol>: a game's AX microcode, lifted by qilin-dsp, on made-up command lists.
//
// Where there is a native one (dsp_ax.hpp) both run the same lists from the same state, and
// everything the CPU or a later frame could see must be the same after each frame: mails,
// interrupts, main memory, data memory, hardware registers, the accelerator and the call stack.
// Where there isn't, the lifted one must mix every list without stopping.
//
// A list uses the commands in a random order, with random buffers, and chains of voices of
// random formats, resamplers, mixers, volumes, ramps, time delays, loops and parameter updates.
// The seeds are fixed: every run is the same. Built only for the DOLs named by QILIN_DSP_DOLS
// (dsp_tests.cmake): the microcode is the game's.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "dsp_ax.hpp"
#include "dsp_core.hpp"

namespace {
using qilin::dsp::Core;

unsigned g_seed_now = 0, g_frame_now = 0;
const char* g_side = "";
std::string g_list_text;

[[noreturn]] void fail(const std::string& what) {
    std::printf("dsp_ax_check: list %u, frame %u: %s\n  commands:%s\n", g_seed_now, g_frame_now, what.c_str(), g_list_text.c_str());
    std::exit(1);
}

constexpr uint32_t kMain = 0x40000;
std::vector<uint8_t> g_aram(qilin::dsp::kAramSize);

struct Random {
    uint64_t state;
    uint32_t next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(state >> 32);
    }
    uint32_t below(uint32_t n) { return static_cast<uint32_t>(uint64_t{next()} * n >> 32); }
    bool one_in(uint32_t n) { return below(n) == 0; }
};

struct World {
    std::unique_ptr<Core> core = std::make_unique<Core>();
    std::vector<uint8_t> main = std::vector<uint8_t>(kMain);
    unsigned irqs = 0;

    World(const qilin::dsp::Program* program, const std::vector<uint16_t>& image) {
        Core& k = *core;
        k.user = this;
        k.aram = g_aram.data();
        k.memory = [](void* user, uint32_t address, uint32_t bytes) -> uint8_t* {
            const uint32_t a = address & 0x1FFFFFFFu;
            if (a + bytes > kMain) fail(std::string(g_side) + " reached main memory outside the test's");
            return static_cast<World*>(user)->main.data() + a;
        };
        k.irq = [](void* user) { ++static_cast<World*>(user)->irqs; };
        k.fatal = [](void*, const char* m) { fail(std::string(g_side) + " stopped: " + m); };
        k.rom = [](void*, Core&, uint16_t) -> bool { fail(std::string(g_side) + " jumped into the ROM"); };
        k.boot(program, 0x0010);
        std::copy(image.begin(), image.end(), k.iram);
        k.halted = false;
        k.run();
        take(0xDCD10000u);
    }
    void take(uint32_t mail) {
        if (core->dsp_mail != (mail | 0x80000000u)) fail(std::string(g_side) + " mailed something else than expected");
        core->dsp_mail = mail & 0x7FFFFFFFu;
        core->run();
    }
    void send(uint32_t mail) {
        if (core->cpu_mail & 0x80000000u) fail(std::string(g_side) + " left a mail unread");
        core->cpu_mail = mail | 0x80000000u;
        core->run();
    }
};

void put16(std::vector<uint8_t>& m, uint32_t a, uint32_t v) { m[a] = static_cast<uint8_t>(v >> 8), m[a + 1] = static_cast<uint8_t>(v); }

constexpr uint32_t kListAt = 0x1000, kMoreAt = 0x1400, kPbAt = 0x2000, kUpdatesAt = 0x4000, kDelaysAt = 0x5000, kBuffers = 0x8000;

struct ListMaker {
    Random& r;
    std::vector<uint8_t>& m;
    const qilin::dsp::AxMicrocode& ax;
    std::vector<uint16_t> words;
    unsigned voices = 0;

    void address(uint32_t a) { words.push_back(static_cast<uint16_t>(a >> 16)), words.push_back(static_cast<uint16_t>(a)); }
    void buffer() { address(kBuffers + r.below(0x30000 / 32) * 32); }
    // (small values as well as any: a bus full of extremes only ever saturates)
    uint16_t any() { return static_cast<uint16_t>(r.one_in(3) ? r.next() : r.below(0x2000) - 0x1000); }

    void voice(unsigned index, bool last) {
        const uint32_t pb = kPbAt + index * 0x100, updates = kUpdatesAt + index * 0x100, delay = kDelaysAt + index * 0x40;
        const auto w = [&](unsigned at, uint32_t v) { put16(m, pb + 2 * at, v); };
        const auto w32 = [&](unsigned at, uint32_t v) { w(at, v >> 16), w(at + 1, v); };
        for (unsigned i = 0; i < ax.pb_words; ++i) w(i, any());
        w32(0, last ? 0 : pb + 0x100);
        w32(2, pb);
        w(4, r.below(3));
        w(5, r.below(3));
        w(6, ax.native ? r.next() & 0x7FFF : r.below(32));  // (the older one's single table has 32 entries)
        w(7, r.one_in(6) ? 0 : 1);
        w(8, r.below(2));
        w(0x1B, r.below(2));  // the time delay
        w32(0x1C, delay);
        for (unsigned i = 0x1E; i < 0x22; ++i) w(i, r.below(32));
        // The pitch, up to 4 (above it the microcode overruns its own buffer, updates included).
        const uint32_t pitch = r.one_in(8) ? 0x40000 : r.one_in(4) ? 0x10000 : r.below(0x3F000);
        w32(0x53, pitch);
        unsigned at = 0;
        for (unsigned step = 0; step < 5; ++step) {
            const unsigned n = r.one_in(3) ? r.below(4) : 0;
            w(0x22 + step, n);
            for (unsigned i = 0; i < n; ++i, at += 4) {
                static constexpr uint8_t kFields[] = {7, 9, 10, 11, 12, 13, 15, 17, 19, 21, 23, 25, 0x20, 0x21, 0x32, 0x33, 0x53, 0x54};
                unsigned field = kFields[r.below(std::size(kFields))];
                if (field == 0x54 && pitch == 0x40000) field = 9;
                put16(m, updates + at, field);
                put16(m, updates + at + 2,
                      field == 7 ? r.below(2) : field == 0x20 || field == 0x21 ? r.below(32) : field == 0x53 ? r.below(3) : r.next());
            }
        }
        w32(0x27, updates);
        w(0x37, r.below(2));  // loops
        const unsigned format = r.below(3);  // ADPCM, 16-bit, 8-bit
        const uint32_t span = r.one_in(3) ? 24 + r.below(100) : 400 + r.below(3000), base = 0x1000 + r.below(0x1000);
        uint32_t first = base, end = base + span, from = base + r.below(span);
        if (format == 0) {  // (nibbles; the first two of each sixteen are a header)
            first = (base & ~15u) + 2, end |= 15u, from = (from & ~15u) + 2;
        }
        w(0x38, format == 0 ? 0 : format == 1 ? 0x0A : 0x19);
        w32(0x39, first), w32(0x3B, end), w32(0x3D, from);
        if (format) w(0x4F, format == 1 ? 0x0800 : 0x0100);
        w(0x50, r.below(128)), w(0x5A, r.below(128));  // the ADPCM predictor and scale
    }

    void command() {
        const unsigned c = r.below(ax.native ? 20 : 18);
        if (c == 8 || c == 13 || c == 15) return;  // (the ROM's filter; and what ends or moves the list: make())
        if ((c == 2 || c == 3) && voices + 4 > 16) return;
        g_list_text += " " + std::to_string(c == 3 ? 2 : c);
        if (c == 2 || c == 3) {
            const unsigned n = 1 + r.below(4);
            words.push_back(2);
            address(kPbAt + voices * 0x100);
            words.push_back(3);
            for (unsigned i = 0; i < n; ++i) voice(voices + i, i + 1 == n);
            voices += n;
            return;
        }
        words.push_back(static_cast<uint16_t>(c));
        switch (c) {
            case 1: buffer(); for (unsigned i = 0; i < 3; ++i) words.push_back(static_cast<uint16_t>(r.next())); break;
            case 0: case 6: case 7: case 9: case 17: buffer(); break;
            case 4: case 5: case 14: case 16: buffer(), buffer(); break;
            case 18:
                words.push_back(static_cast<uint16_t>(r.below(0x8000)));
                words.push_back(static_cast<uint16_t>(r.below(4)));
                address(kBuffers + r.below(0x8000 / 32) * 32);
                break;
            case 19: for (unsigned i = 0; i < 6; ++i) buffer(); break;
            default: break;
        }
    }
    void make() {
        g_list_text = " 0";
        words = {0};
        buffer();
        for (unsigned n = 4 + r.below(8); n; --n) command();
        const auto store = [&](uint32_t at) {
            for (size_t i = 0; i < words.size(); ++i) put16(m, at + static_cast<uint32_t>(2 * i), words[i]);
        };
        if (r.one_in(3)) {  // the list goes on elsewhere
            words.push_back(13), address(kMoreAt), words.push_back(0x180);
            store(kListAt);
            words.clear();
            for (unsigned n = 1 + r.below(4); n; --n) command();
            words.push_back(15);
            store(kMoreAt);
        } else {
            words.push_back(15);
            store(kListAt);
        }
    }
};

std::string differ(const World& a, const World& b) {
    const Core &x = *a.core, &y = *b.core;
    char t[160];
    if (x.pc != y.pc) return std::snprintf(t, sizeof t, "pc %04X / %04X", x.pc, y.pc), t;
    if (x.dsp_mail != y.dsp_mail || x.cpu_mail != y.cpu_mail || a.irqs != b.irqs || x.halted != y.halted) return "mails, interrupts or halt";
    for (uint32_t i = 0; i < kMain; ++i)
        if (a.main[i] != b.main[i]) return std::snprintf(t, sizeof t, "main memory at %05X: %02X / %02X", i, a.main[i], b.main[i]), t;
    for (unsigned i = 0; i < 0x1000; ++i)
        if (x.dram[i] != y.dram[i]) return std::snprintf(t, sizeof t, "data memory at %04X: %04X / %04X", i, x.dram[i], y.dram[i]), t;
    for (unsigned i = 0; i < 0x100; ++i)
        if (x.ifx[i] != y.ifx[i]) return std::snprintf(t, sizeof t, "hardware register FF%02X: %04X / %04X", i, x.ifx[i], y.ifx[i]), t;
    if (x.acc_start != y.acc_start || x.acc_end != y.acc_end || x.acc_current != y.acc_current || x.acc_samples_stopped != y.acc_samples_stopped ||
        x.acc_sample_exception != y.acc_sample_exception)
        return "the accelerator";
    if (std::memcmp(x.sp, y.sp, sizeof x.sp) || std::memcmp(x.stack[0], y.stack[0], x.sp[0] * sizeof x.stack[0][0])) return "the call stack";
    return {};
}

void check(const qilin::dsp::Program& lifted, const qilin::dsp::AxMicrocode& ax, const std::vector<uint16_t>& image) {
    constexpr unsigned kLists = 400, kFrames = 3;
    uint64_t sound = 0;
    for (g_seed_now = 1; g_seed_now <= kLists; ++g_seed_now) {
        Random r{g_seed_now * 7919ull};
        g_frame_now = 0;
        g_side = "the lifted microcode";
        World a(&lifted, image);
        g_side = "the native microcode";
        std::unique_ptr<World> b;
        if (ax.native) b = std::make_unique<World>(ax.native, image);
        for (uint32_t i = 0; i < kMain; i += 2) put16(a.main, i, r.one_in(2) ? r.next() : r.below(0x400) - 0x200);
        if (b) b->main = a.main;
        for (g_frame_now = 1; g_frame_now <= kFrames; ++g_frame_now) {
            ListMaker list{r, a.main, ax, {}};
            list.make();
            if (b) b->main = a.main;
            const auto frame = [](World& w, const char* side) {
                g_side = side;
                w.send(0xBABE0180u);
                w.send(kListAt);
                w.take(0xDCD10002u);
                w.send(0xCDD10003u);
            };
            frame(a, "the lifted microcode");
            for (unsigned i = 0; i < 0x280; i += 2) sound += a.core->dram[i] != 0 && a.core->dram[i] != 0xFFFF;
            if (!b) continue;
            frame(*b, "the native microcode");
            if (const std::string d = differ(a, *b); !d.empty()) fail("lifted / native differ: " + d);
        }
    }
    g_seed_now = 0;
    if (sound < 100000) fail("the lists came out almost silent: they test nothing");
    std::printf("%s: %u lists of %u frames %s\n", lifted.name, kLists, kFrames, ax.native ? "the same lifted and native" : "mixed (lifted only)");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::printf("usage: dsp_ax_check <main.dol>\n"), 2;
    std::ifstream in(argv[1], std::ios::binary);
    const std::vector<char> dol((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    Random r{1};
    for (auto& byte : g_aram) byte = static_cast<uint8_t>(r.next());
    unsigned checked = 0;
    for (size_t p = 0; p < qilin::dsp::g_program_count; ++p) {
        const qilin::dsp::Program& lifted = qilin::dsp::g_programs[p];
        const qilin::dsp::AxMicrocode* ax = qilin::dsp::ax_microcode(lifted.hash, lifted.bytes);
        if (!ax) continue;
        // (A DOL's sections are at multiples of 32 in the file, and so is the image in its section.)
        const auto* bytes = reinterpret_cast<const uint8_t*>(dol.data());
        size_t at = 0;
        while (at + lifted.bytes <= dol.size() && qilin::dsp::ector_hash(bytes + at, lifted.bytes) != lifted.hash) at += 32;
        if (at + lifted.bytes > dol.size()) fail(std::string(lifted.name) + " is not in this DOL");
        std::vector<uint16_t> image(lifted.bytes / 2);
        for (size_t i = 0; i < image.size(); ++i) image[i] = static_cast<uint16_t>((bytes[at + 2 * i] << 8) | bytes[at + 2 * i + 1]);
        check(lifted, *ax, image);
        ++checked;
    }
    if (!checked) fail("no AX microcode was lifted from this DOL");
    return 0;
}
