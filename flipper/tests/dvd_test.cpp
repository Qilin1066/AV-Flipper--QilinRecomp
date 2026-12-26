// The DVD replacements (dvd.cpp) over a small synthetic disc image, without
// the game: path lookups as the SDK resolves them, what a file's information
// holds, and the drive: one command at a time, by priority, each finishing as
// an interrupt after a drive's time, with the data and the callback then and
// not before; cancelling, synchronously and (AV-Flipper's SDK) asynchronously;
// the reader thread, whose bytes reach the guest only when a read completes.
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "audio.hpp"
#include "boot.hpp"
#include "device_harness.hpp"
#include "../src/os.hpp"
#include "../src/dvd_retry.hpp"
#include "../src/module_bytes.hpp"
#include "qilin/disc/disc.hpp"
#include "builds.hpp"

namespace rt = qilin::rt;
using namespace harness;

namespace {
std::optional<qilin::disc::Disc> disc;
}
namespace avf {
// Held, the reader thread waits here: the host's disc is slow.
std::atomic<bool> g_disc_held{false};
std::atomic<unsigned> g_wakes{0};
const std::thread::id g_test_thread = std::this_thread::get_id();
const qilin::disc::Disc& game_disc() {
    while (g_disc_held.load() && std::this_thread::get_id() != g_test_thread) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return *disc;
}
void wake_idle() { ++g_wakes; }
std::atomic<uint64_t> g_bytes_kept{0};  // what was offered to the modules' keeper
void keep_module_bytes(uint64_t, std::span<const uint8_t> bytes) { g_bytes_kept += bytes.size(); }
bool g_gpu_reading = false;  // the GPU hasn't read all it was given
unsigned g_loads_kept = 0;
uint64_t gpu_given() { return 7; }
bool gpu_has_read(uint64_t given) { return given == 7 && !g_gpu_reading; }
void gpu_kept_load(uint64_t, uint64_t) { ++g_loads_kept; }
// The CPU's interrupt flag, and how many callbacks came while it was off.
bool g_enabled = true;
size_t g_off_from = 0, g_with_interrupts_off = 0;
bool interrupts_enabled() { return g_enabled; }
void set_interrupts_enabled(bool on) {
    if (!on && g_enabled) g_off_from = harness::callbacks.size();
    if (on && !g_enabled) g_with_interrupts_off += harness::callbacks.size() - g_off_from;
    g_enabled = on;
}
void deliver_interrupts(rt::Cpu& c) { harness::deliver(c); }
size_t g_waits = 0;  // the questions a loop may be made to wait at
void status_poll(rt::Cpu& c, uint32_t) { ++g_waits, harness::deliver(c); }
// The audio layer's side of the drive's streaming, recorded.
uint32_t g_stream_at = 0, g_stream_bytes = 0, g_stream_stops = 0, g_stream_cancels = 0;
bool g_stream_playing = false, g_stream_ready = true;
uint32_t g_stream_expected = 0;
DiscStreamReader g_stream_reader = nullptr;
void disc_stream_prepare(uint32_t disc_offset, uint32_t bytes) { g_stream_at = disc_offset, g_stream_bytes = bytes, g_stream_playing = true; }
void disc_stream_expect(uint32_t disc_offset, uint32_t) { g_stream_expected = disc_offset; }
bool disc_stream_ready() { return g_stream_ready; }
void disc_stream_stop_at_end() { ++g_stream_stops; }
void disc_stream_cancel() { ++g_stream_cancels, g_stream_playing = false; }
bool disc_stream_playing() { return g_stream_playing; }
uint32_t disc_stream_address() { return g_stream_at + 0x8000; }
void set_disc_stream_reader(DiscStreamReader reader) { g_stream_reader = reader; }
}  // namespace avf

namespace {

using Bytes = std::vector<uint8_t>;
void put32(Bytes& b, size_t at, uint32_t v) {
    b[at] = uint8_t(v >> 24), b[at + 1] = uint8_t(v >> 16), b[at + 2] = uint8_t(v >> 8), b[at + 3] = uint8_t(v);
}
void put(Bytes& b, size_t at, std::string_view s) { std::memcpy(b.data() + at, s.data(), s.size()); }

// Files on the test's disc: /a.bin, /Course/Luigi.arc, /Course/big.bin.
constexpr uint32_t kDolAt = 0x2600, kFstAt = 0x2800, kA = 0x3000, kLuigi = 0x4000, kBig = 0x8000;
constexpr uint32_t kASize = 100, kLuigiSize = 0x1234, kBigSize = 0x60000;
uint8_t byte_at(uint32_t offset) { return static_cast<uint8_t>(offset * 7 + (offset >> 8)); }

Bytes build() {
    Bytes image(kBig + kBigSize);
    put(image, 0, "GTSE01");
    put32(image, 0x1C, qilin::disc::kMagic);
    put(image, qilin::disc::kApploaderOffset, "2026/11/26");
    put32(image, qilin::disc::kApploaderOffset + 0x14, 0x40);
    put32(image, qilin::disc::kApploaderOffset + 0x18, 0x20);
    // A DOL of one text and one data section.
    put32(image, kDolAt + 0x00, 0x100), put32(image, kDolAt + 0x48, 0x80003100), put32(image, kDolAt + 0x90, 0x20);
    put32(image, kDolAt + 0x1C, 0x120), put32(image, kDolAt + 0x64, 0x80004000), put32(image, kDolAt + 0xAC, 0x10);
    put32(image, kDolAt + 0xE0, 0x80003100);
    // The file table: root, a.bin, Course (a directory of two files).
    const char names[] = "\0a.bin\0Course\0Luigi.arc\0big.bin";
    Bytes fst(5 * 12);
    put32(fst, 0, 1u << 24), put32(fst, 8, 5);
    put32(fst, 12, 1), put32(fst, 16, kA), put32(fst, 20, kASize);
    put32(fst, 24, 1u << 24 | 7), put32(fst, 28, 0), put32(fst, 32, 5);
    put32(fst, 36, 14), put32(fst, 40, kLuigi), put32(fst, 44, kLuigiSize);
    put32(fst, 48, 24), put32(fst, 52, kBig), put32(fst, 56, kBigSize);
    fst.insert(fst.end(), names, names + sizeof names);
    std::memcpy(image.data() + kFstAt, fst.data(), fst.size());
    put32(image, 0x420, kDolAt), put32(image, 0x424, kFstAt);
    put32(image, 0x428, static_cast<uint32_t>(fst.size())), put32(image, 0x42C, static_cast<uint32_t>(fst.size()));
    for (uint32_t a = kA; a < kA + kASize; ++a) image[a] = byte_at(a);
    for (uint32_t a = kLuigi; a < kLuigi + kLuigiSize; ++a) image[a] = byte_at(a);
    for (uint32_t a = kBig; a < kBig + kBigSize; ++a) image[a] = byte_at(a);
    return image;
}

// The disc as a GCZ image whose blocks are stored as they are, but for one that says it is
// compressed and doesn't decompress: an image damaged in the middle.
Bytes damaged_gcz(const Bytes& image, uint32_t damaged_at) {
    constexpr uint32_t kBlock = 0x4000;
    const uint32_t count = static_cast<uint32_t>((image.size() + kBlock - 1) / kBlock);
    Bytes out;
    const auto le = [&](uint64_t v, int n) {
        for (int i = 0; i < n; ++i) out.push_back(uint8_t(v >> (8 * i)));
    };
    le(0xB10BC001u, 4), le(0, 4), le(uint64_t{count} * kBlock, 8), le(image.size(), 8), le(kBlock, 4), le(count, 4);
    for (uint32_t i = 0; i < count; ++i) le(uint64_t{i} * kBlock | (i == damaged_at / kBlock ? 0 : uint64_t{1} << 63), 8);
    for (uint32_t i = 0; i < count; ++i) {  // each block's Adler-32 (a last block cut short is padded with zeros below)
        uint32_t s1 = 1, s2 = 0;
        for (size_t at = size_t{i} * kBlock; at < size_t{i + 1} * kBlock; ++at) s1 = (s1 + (at < image.size() ? image[at] : 0)) % 65521, s2 = (s2 + s1) % 65521;
        le(s2 << 16 | s1, 4);
    }
    out.insert(out.end(), image.begin(), image.end());
    out.resize(out.size() + (uint64_t{count} * kBlock - image.size()));
    return out;
}

bool holds(uint32_t guest, uint32_t disc_offset, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i)
        if (*rt::guest_ptr(guest + i) != byte_at(disc_offset + i)) return false;
    return true;
}

}  // namespace

int main() {
    qilin::set_running_build(qilin::pinned_build());  // (the places of GEZE8P, the build these tests are written for: builds.cpp)
    const auto set = [](const char* name, const char* value) {
#if defined(_WIN32)
        _putenv_s(name, value);  // ("" takes it away)
#else
        if (*value) setenv(name, value, 1);
        else unsetenv(name);
#endif
    };
    set("AVF_DVD_SPEED", "");  // (the player's setting counts: g_disc_speed)
    // A failed read is tried again for 6.3 s: checked by its numbers, and waited out here in a 50th of that.
    set("AVF_DVD_RETRY_MS", "");
    check(avf::dvd_retry::first_ms() == 100 && avf::dvd_retry::wait(0, 100).count() == 100 && avf::dvd_retry::wait(5, 100).count() == 3200 &&
              avf::dvd_retry::whole(avf::dvd_retry::first_ms()).count() == 6300,
          "a read that fails is tried 6 times more, 0.1 s to 3.2 s apart");
    set("AVF_DVD_RETRY_MS", "2");
    check(avf::dvd_retry::first_ms() == 2, "which a test can shorten");
    {  // The modules' files kept from the game's reads.
        avf::ModuleBytes kept;
        kept.add(100, 50), kept.add(0, 0), kept.add(200, 10);
        std::vector<uint8_t> disc_bytes(300);
        for (size_t i = 0; i < disc_bytes.size(); ++i) disc_bytes[i] = static_cast<uint8_t>(i);
        const auto read = [&](size_t from, size_t n) { kept.read(from, std::span(disc_bytes).subspan(from, n)); };
        const auto right = [&](size_t n, size_t from, size_t size) {
            const auto file = kept.take(n);
            return file && file->size() == size && std::equal(file->begin(), file->end(), disc_bytes.begin() + static_cast<std::ptrdiff_t>(from));
        };
        read(120, 32);
        check(!kept.take(0), "a module isn't kept from its middle");
        read(100, 32), read(200, 4);
        check(!kept.take(0) && !kept.take(1) && !kept.take(2), "nor given before all of it is read");
        read(116, 40), read(190, 32);
        check(right(0, 100, 50) && right(2, 200, 10), "read in pieces, past its end or from before it, it is the file");
        check(!kept.take(0) && !kept.take(9), "and is given once");
    }
    const auto path = std::filesystem::temp_directory_path() / ("avf_dvd_test-" + std::to_string(std::random_device{}()) + ".iso");  // this run's own
    {
        const Bytes image = build();
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
    }
    auto opened = qilin::disc::Disc::open(path);
    if (!opened) {
        std::fprintf(stderr, "FAIL the test's own disc doesn't open: %s\n", opened.error().c_str());
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return 1;
    }
    disc.emplace(std::move(*opened));

    rt::init({{}, {}});
    auto cpu = rt::new_cpu();
    const auto dvd = [&](const char* name, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0, uint32_t d = 0, uint32_t e = 0, uint32_t f = 0) {
        cpu.r[3] = a, cpu.r[4] = b, cpu.r[5] = c, cpu.r[6] = d, cpu.r[7] = e, cpu.r[8] = f;
        for (const auto& r : avf::dvd_replacements())
            if (std::strcmp(name, r.name) == 0) {
                r.fn(cpu);
                return cpu.r[3];
            }
        std::fprintf(stderr, "unknown replacement: %s\n", name);
        ++failures;
        return 0xDEADBEEFu;
    };
    constexpr uint32_t text = 0x80100000, file1 = 0x80100100, file2 = 0x80100200, file3 = 0x80100300, buffer = 0x80200000,
                       buffer2 = 0x80300000, cb = 0x80004000;
    const auto entry = [&](const char* p) {
        std::strcpy(reinterpret_cast<char*>(rt::guest_ptr(text)), p);
        return static_cast<int32_t>(dvd("DVDConvertPathToEntrynum", text));
    };
    const auto open = [&](const char* p, uint32_t fi) {
        std::strcpy(reinterpret_cast<char*>(rt::guest_ptr(text)), p);
        return dvd("DVDOpen", text, fi);
    };
    dvd("DVDInit");
    dvd("DVDInit");  // the game calls it again after OSInit
    // The test's clock runs far ahead of the host's, whose reader thread needs real time to read:
    // each look at the timers gives it a little.
    // (Not slept: a system's shortest sleep can be 15 ms, which made this test a minute long.)
    sources.emplace_back(
        [] {
            const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(200);
            while (std::chrono::steady_clock::now() < until) std::this_thread::yield();
        },
        [] { return UINT64_MAX; });
    rt::poke32(file1 + 0x20, 123);

    // ---- lookups
    check(entry("/a.bin") == 1 && entry("a.bin") == 1 && entry("/Course") == 2, "a path resolves to its entry number, from the root");
    check(entry("/course/LUIGI.ARC") == 3 && entry("Course/./big.bin") == 4, "names compare without case; '.' stays in place");
    check(entry("/Course/../a.bin") == 1 && entry("/") == 0 && entry("//Course//Luigi.arc") == 3,
          "'..' steps up; '/' is the root; doubled slashes count once");
    check(entry("/Course/none.bin") == -1 && entry("/a.bin/x") == -1, "a missing file, and a file used as a directory, aren't found");
    check(open("/Course/Luigi.arc", file1) == 1 && rt::peek32(file1 + 0x30) == kLuigi && rt::peek32(file1 + 0x34) == kLuigiSize &&
              rt::peek32(file1 + 0x0C) == 0,
          "DVDOpen fills the file's start (in bytes), its length and an idle state");
    check(rt::peek32(file1 + 0x20) == 0, "opening a file clears the previous byte count");
    check(open("/nothing", file2) == 0 && open("/Course", file2) == 0, "there's no opening a missing file or a directory");
    check(open("/Course/big.bin", file2) == 1 && rt::peek32(file2 + 0x30) == kBig && open("a.bin", file3) == 1, "and the others open");

    // ---- an asynchronous read: busy until the drive's time has passed, then the data and the callback
    std::memset(rt::guest_ptr(buffer), 0xEE, 0x2000);
    check(dvd("DVDReadAsyncPrio", file1, buffer, 0x1220, 0x20, cb, 2) == 1 && rt::peek32(file1 + 0x0C) == 1 && dvd("DVDGetDriveStatus") == 1,
          "an asynchronous read returns at once with its block busy");
    check(callbacks.empty() && *rt::guest_ptr(buffer) == 0xEE && rt::peek32(file1 + 0x20) == 0 && dvd("DVDGetTransferredSize", file1) == 0,
          "nothing has arrived yet: no data, no callback, nothing transferred");
    // A second and a third queue behind it; the third has the better priority.
    dvd("DVDReadAsyncPrio", file2, buffer2, 0x40000, 0, cb + 4, 3);
    dvd("DVDReadAsyncPrio", file3, buffer2 + 0x50000, 96, 0, cb + 8, 1);
    check(rt::peek32(file2 + 0x0C) == 2 && rt::peek32(file3 + 0x0C) == 2 && dvd("DVDGetCommandBlockStatus", file2) == 2, "the next reads wait their turn");
    const uint64_t t0 = now;
    advance(cpu, ms(1));  // 0x1220 bytes take over 2 ms at the start of the disc (2 MiB a second)
    check(callbacks.empty() && rt::peek32(file1 + 0x0C) == 1, "a millisecond on, it's still reading");
    advance(cpu, ms(400));
    check(callbacks.size() >= 1 && callbacks[0].fn == cb && callbacks[0].a0 == 0x1220 && callbacks[0].a1 == file1 &&
              callbacks[0].at - t0 >= ms(2),
          "the callback comes with the length and the file, after the transfer's time");
    check(holds(buffer, kLuigi + 0x20, kLuigiSize - 0x20) && rt::peek32(file1 + 0x20) == 0x1220 && rt::peek32(file1 + 0x0C) == 0 &&
              dvd("DVDGetTransferredSize", file1) == 0x1220,
          "the data is there, the count (DVDGetTransferredSize too) is the length, the block is done");
    check(callbacks.size() == 3 && callbacks[1].fn == cb + 8 && callbacks[2].fn == cb + 4, "waiting reads run by priority, one at a time");
    check(callbacks[2].at - callbacks[1].at >= 0x40000 * avf::kTimerHz / (4u << 20), "a larger read takes its bytes' time (under 4 MiB a second)");
    check(holds(buffer2, kBig, 0x40000) && holds(buffer2 + 0x50000, kA, 96) && dvd("DVDGetDriveStatus") == 0, "both arrived; the drive is idle");
    const size_t waits = avf::g_waits;
    check(dvd("DVDGetDriveStatus") == 0 && dvd("DVDGetDriveStatus") == 0 && avf::g_waits == waits, "asking an idle drive's status never waits");

    // ---- a synchronous read sleeps its thread until the drive is done
    callbacks.clear();
    const uint64_t t1 = now;
    check(dvd("DVDReadPrio", file2, buffer, 0x8000, 0x10000, 2) == 0x8000 && holds(buffer, kBig + 0x10000, 0x8000) && now > t1 && callbacks.empty(),
          "a synchronous read returns the bytes read, after the drive's time, with no callback");
    check(dvd("DVDReadPrio", file3, buffer, 128, 0, 2) == 128 && holds(buffer, kA, kASize) && *rt::guest_ptr(buffer + kASize) == 0,
          "a read may run past a file's end to the drive's 32 bytes: the disc's own bytes there (none)");

    // ---- cancelling
    avf::g_with_interrupts_off = 0;
    dvd("DVDReadAsyncPrio", file1, buffer, 0x1000, 0, cb, 2);
    dvd("DVDReadAsyncPrio", file2, buffer2, 0x1000, 0, cb + 4, 2);
    check(dvd("DVDCancel", file2) == 0 && rt::peek32(file2 + 0x0C) == 10 && callbacks.size() == 1 && callbacks[0].fn == cb + 4 &&
              callbacks[0].a0 == 0xFFFFFFFDu,
          "a waiting read is cancelled at once: state 10, its callback hears -3");
    check(dvd("DVDClose", file1) == 1 && rt::peek32(file1 + 0x0C) == 10 && dvd("DVDGetDriveStatus") == 0, "closing a file cancels its read in flight");
    check(avf::g_with_interrupts_off == 2 && avf::g_enabled,
          "a cancel's callbacks run with interrupts off, as the SDK's DVDCancelAsync calls them; on again after");
    advance(cpu, ms(500));
    check(callbacks.size() == 2 && callbacks[1].a0 == 0xFFFFFFFDu, "and nothing more comes of either");

    // ---- DVDCancelAsync: a waiting or ended block at once, the read's own callback hearing -3, then the
    // cancel's 0; the read in flight when the drive has stopped, the same two in the same order (801DCECC)
    callbacks.clear();
    avf::g_with_interrupts_off = 0;
    std::memset(rt::guest_ptr(buffer), 0, 0x1000);
    std::memset(rt::guest_ptr(buffer2), 0, 0x1000);
    dvd("DVDReadAsyncPrio", file1, buffer, 0x1000, 0, cb, 2);
    dvd("DVDReadAsyncPrio", file2, buffer2, 0x1000, 0, cb + 4, 2);
    check(dvd("DVDCancelAsync", file2, cb + 12) == 1 && rt::peek32(file2 + 0x0C) == 10 && callbacks.size() == 2 &&
              callbacks[0] == Callback{cb + 4, 0xFFFFFFFDu, file2, now} && callbacks[1] == Callback{cb + 12, 0, file2, now} &&
              avf::g_with_interrupts_off == 2 && avf::g_enabled,
          "a waiting read cancelled asynchronously: TRUE, state 10, its read's callback hears -3, then the cancel's 0, at once, interrupts off");
    check(dvd("DVDCancelAsync", file2, cb + 16) == 1 && callbacks.size() == 3 && callbacks[2] == Callback{cb + 16, 0, file2, now},
          "a block already cancelled: the callback hears 0 at once");
    check(dvd("DVDCancelAsync", file1, cb + 20) == 1 && rt::peek32(file1 + 0x0C) == 1 && callbacks.size() == 3 &&
              dvd("DVDGetDriveStatus") == 1,
          "the read in flight: TRUE, but it stays busy, and nobody hears anything, until the drive stops");
    check(dvd("DVDCancelAsync", file1, cb + 24) == 0 && dvd("DVDCancel", file1) == 0xFFFFFFFFu && dvd("DVDClose", file1) == 1 &&
              rt::peek32(file1 + 0x0C) == 1 && callbacks.size() == 3,
          "while it stops, another DVDCancelAsync is FALSE, DVDCancel -1 (801DEAE8) and DVDClose leaves it be");
    advance(cpu, 1);
    check(callbacks.size() == 5 && callbacks[3] == Callback{cb, 0xFFFFFFFDu, file1, now} && callbacks[4] == Callback{cb + 20, 0, file1, now} &&
              rt::peek32(file1 + 0x0C) == 10 && dvd("DVDGetDriveStatus") == 0,
          "then the block reads as cancelled, its read's callback hears -3, then the cancel's own 0, together");
    advance(cpu, ms(500));
    check(callbacks.size() == 5 && *rt::guest_ptr(buffer) == 0 && *rt::guest_ptr(buffer2) == 0, "and neither read delivers anything");
    // ---- the next read starts after the finished one's callback, as the SDK's stateReady comes after
    // it (801DDF94): a better read queued from the callback runs before one that was waiting.
    callbacks.clear();
    harness::on_callback = [&](rt::Cpu&, Callback done) {
        if (done.fn == cb + 28) dvd("DVDReadAsyncPrio", file3, buffer2 + 0x50000, 96, 0, cb + 8, 1);
    };
    dvd("DVDReadAsyncPrio", file1, buffer, 0x1000, 0, cb + 28, 2);
    dvd("DVDReadAsyncPrio", file2, buffer2, 0x1000, 0, cb + 4, 3);
    advance(cpu, ms(500));
    harness::on_callback = nullptr;
    check(callbacks.size() == 3 && callbacks[0].fn == cb + 28 && callbacks[1].fn == cb + 8 && callbacks[2].fn == cb + 4 &&
              holds(buffer2 + 0x50000, kA, 96),
          "a read queued from a finished read's callback, with the better priority, runs before the one waiting");
    // ---- the reader thread: the bytes are fetched while the drive's time passes, but reach the
    // guest only when the read completes; a read cancelled after its fetch finished leaves none.
    callbacks.clear();
    std::memset(rt::guest_ptr(buffer), 0, 0x8000);
    dvd("DVDReadAsyncPrio", file2, buffer, 0x8000, 0x20000, cb, 2);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));  // (the test's clock stands still: the fetch is long done)
    check(*rt::guest_ptr(buffer) == 0 && rt::peek32(file2 + 0x0C) == 1, "a fetched read is still busy, its buffer untouched");
    dvd("DVDCancel", file2);
    advance(cpu, ms(500));
    check(callbacks.size() == 1 && callbacks[0].a0 == 0xFFFFFFFDu && *rt::guest_ptr(buffer) == 0 && *rt::guest_ptr(buffer + 0x7FFF) == 0,
          "cancelled after its fetch: nothing lands in guest memory");
    // The host's disc slower than the drive: the read isn't done, and nothing waits for it: the
    // game's clock and its other timers run on. Then the reader wakes the game, and it is whole.
    callbacks.clear();
    avf::g_disc_held = true;
    std::memset(rt::guest_ptr(buffer), 0, 0x8000);
    dvd("DVDReadAsyncPrio", file2, buffer, 0x8000, 0x20000, cb, 2);
    const uint64_t slow_from = now;
    advance(cpu, ms(200));  // (0x8000 bytes take 16 ms)
    check(now == slow_from + ms(200) && callbacks.empty() && rt::peek32(file2 + 0x0C) == 1 && *rt::guest_ptr(buffer + 1) == 0,
          "with the host's disc slow the game runs on, the read still busy");
    const unsigned wakes = avf::g_wakes;
    avf::g_disc_held = false;
    for (int i = 0; i < 2000 && avf::g_wakes == wakes; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(avf::g_wakes != wakes && callbacks.empty(), "the bytes come: the game's thread is woken");
    advance(cpu, ms(1));
    check(callbacks.size() == 1 && callbacks[0].fn == cb && callbacks[0].a0 == 0x8000 && holds(buffer, kBig + 0x20000, 0x8000),
          "and the read ends within a millisecond, whole");
    avf::g_disc_held = true;
    dvd("DVDReadAsyncPrio", file2, buffer, 0x8000, 0x20000, cb, 2);
    advance(cpu, ms(100));
    check(dvd("DVDCancel", file2) == 0 && callbacks.size() == 2 && callbacks[1].a0 == 0xFFFFFFFDu, "a late read can be cancelled");
    avf::g_disc_held = false;
    // A frame the GPU was given before the bytes come may still read what they replace.
    callbacks.clear();
    std::memset(rt::guest_ptr(buffer), 0xEE, 0x8000);
    avf::g_gpu_reading = true;
    dvd("DVDReadAsyncPrio", file2, buffer, 0x8000, 0x20000, cb, 2);
    advance(cpu, ms(300));
    check(callbacks.empty() && rt::peek32(file2 + 0x0C) == 1 && *rt::guest_ptr(buffer) == 0xEE && *rt::guest_ptr(buffer + 0x7FFF) == 0xEE,
          "a read into memory the GPU may still read hasn't written, nor ended");
    const unsigned kept = avf::g_loads_kept;
    avf::g_gpu_reading = false;
    advance(cpu, ms(1));
    check(callbacks.size() == 1 && callbacks[0].a0 == 0x8000 && holds(buffer, kBig + 0x20000, 0x8000) && avf::g_loads_kept == kept + 1,
          "it does both once the GPU has read what it was given before");
    avf::g_gpu_reading = true;
    dvd("DVDReadAsyncPrio", file2, buffer, 0x8000, 0x20000, cb, 2);
    advance(cpu, ms(300));
    check(dvd("DVDCancel", file2) == 0 && callbacks.size() == 2 && callbacks[1].a0 == 0xFFFFFFFDu, "and can be cancelled before");
    avf::g_gpu_reading = false;
    // Three queued back to back, each completing as soon as the clock allows and its bytes are here:
    // all whole, in their queue's order.
    callbacks.clear();
    check(open("/Course/big.bin", file1) == 1 && open("/Course/big.bin", file3) == 1, "two more files on big.bin");
    const uint32_t blocks[] = {file1, file2, file3};
    for (uint32_t k = 0; k < 3; ++k) dvd("DVDReadAsyncPrio", blocks[k], buffer2 + k * 0x10000, 0x10000, k * 0x10000, cb + 4 * k, 2);
    advance(cpu, ms(1000));
    bool whole = callbacks.size() == 3;
    for (uint32_t k = 0; whole && k < 3; ++k)
        whole = callbacks[k].fn == cb + 4 * k && callbacks[k].a0 == 0x10000 && holds(buffer2 + k * 0x10000, kBig + k * 0x10000, 0x10000);
    check(whole, "back-to-back reads all arrive whole, in order");
    // ---- the player's disc speed: asked as each read starts, and even the fastest ends no read before
    // half a millisecond has passed, so its caller has gone on by then
    uint64_t took[3] = {};
    const unsigned speeds[] = {1, 4, 0};
    for (int k = 0; k < 3; ++k) {
        callbacks.clear();
        std::memset(rt::guest_ptr(buffer2), 0, 0x40000);
        avf::g_disc_speed.store(speeds[k]);
        const uint64_t from = now;
        dvd("DVDReadAsyncPrio", file2, buffer2, 0x40000, 0, cb, 2);
        check(callbacks.empty() && rt::peek32(file2 + 0x0C) == 1, "at every disc speed a read returns busy, its callback still to come");
        advance(cpu, ms(1) / 4);
        check(callbacks.empty() && rt::peek32(file2 + 0x0C) == 1, "and is still busy a quarter of a millisecond on");
        std::this_thread::sleep_for(std::chrono::milliseconds(50));  // (the fetch, on the host's clock)
        advance(cpu, ms(1000));
        check(callbacks.size() == 1 && callbacks[0].a0 == 0x40000 && holds(buffer2, kBig, 0x40000), "then ends once, whole");
        if (callbacks.size() == 1) took[k] = callbacks[0].at - from;
    }
    avf::g_disc_speed.store(1);
    check(took[0] >= ms(60) && took[1] >= took[0] / 5 && took[1] <= took[0] / 3 && took[2] >= ms(1) / 2 && took[2] <= ms(2),
          "4x takes a quarter of the console's time; as fast as the device reads, next to none");
    check(dvd("DVDCheckDisk") == 1 && dvd("DVDGetCurrentDiskID") == 0x80000000u, "the disc is in; its ID is where the boot ROM read it");

    // ---- what only some of the games link: Super Monkey Ball's table has the directories and the streams
    qilin::set_running_build(*qilin::region_for("GMBE8P", 0));
    const auto with_path = [&](const char* name, const char* p, uint32_t b = 0) {
        std::strcpy(reinterpret_cast<char*>(rt::guest_ptr(text)), p);
        return dvd(name, text, b);
    };
    check(with_path("DVDChangeDir", "/Course") == 1 && entry("Luigi.arc") == 3 && entry("/a.bin") == 1 && entry("a.bin") == -1 &&
              entry("../a.bin") == 1,
          "DVDChangeDir: paths without a leading '/' start there");
    check(with_path("DVDChangeDir", "big.bin") == 0 && with_path("DVDChangeDir", "none") == 0 && entry("Luigi.arc") == 3,
          "a file or a missing folder is refused, and the current one stays");
    check(with_path("DVDChangeDir", "..") == 1 && entry("a.bin") == 1, "and back up to the root");
    check(dvd("DVDFastOpen", 3, file1) == 1 && rt::peek32(file1 + 0x30) == kLuigi && dvd("DVDFastOpen", 2, file1) == 0 &&
              dvd("DVDFastOpen", 99, file1) == 0 && dvd("DVDFastOpen", 0xFFFFFFFFu, file1) == 0,
          "DVDFastOpen opens by entry number; a folder or a bad number is refused");
    constexpr uint32_t dir = 0x80100400, found = 0x80100420, table = 0x80180000;
    const auto fst_bytes = disc->fst();
    std::memcpy(rt::guest_ptr(table), fst_bytes.data(), fst_bytes.size());
    rt::poke32(0x80000038u, table);
    const auto name_found = [&] { return std::string(reinterpret_cast<const char*>(rt::guest_ptr(rt::peek32(found + 8)))); };
    check(with_path("DVDOpenDir", "/", dir) == 1 && dvd("DVDReadDir", dir, found) == 1 && rt::peek32(found) == 1 && rt::peek32(found + 4) == 0 &&
              name_found() == "a.bin",
          "DVDReadDir gives the first file of the root");
    check(dvd("DVDReadDir", dir, found) == 1 && rt::peek32(found) == 2 && rt::peek32(found + 4) == 1 && name_found() == "Course" &&
              dvd("DVDReadDir", dir, found) == 0 && dvd("DVDCloseDir", dir) == 1,
          "then the folder, whose own files aren't the root's, and no more");
    check(with_path("DVDOpenDir", "/a.bin", dir) == 0, "a file isn't opened as a directory");

    callbacks.clear();
    avf::g_stream_ready = false;
    check(open("/Course/big.bin", file2) == 1 && dvd("DVDPrepareStreamAsync", file2, 0, 0x8000, cb) == 1 && rt::peek32(file2 + 0x0C) == 1 &&
              callbacks.empty() && !avf::g_stream_playing,
          "preparing a stream takes the drive a moment");
    advance(cpu, ms(20));
    check(callbacks.empty() && !avf::g_stream_playing && avf::g_stream_expected == kBig + 0x8000,
          "and, however long the host's disc takes, isn't done before the first bytes have come");
    avf::g_stream_ready = true;
    advance(cpu, ms(1));
    check(callbacks.size() == 1 && callbacks[0].fn == cb && callbacks[0].a0 == 0 && callbacks[0].a1 == file2 && rt::peek32(file2 + 0x0C) == 0 &&
              avf::g_stream_at == kBig + 0x8000 && avf::g_stream_bytes == kBigSize - 0x8000,
          "then it plays, from the place asked to the file's end (a length of 0), and the callback hears 0");
    constexpr uint32_t block = 0x80100500, block2 = 0x80100540;
    const auto ask = [&](const char* name) {
        callbacks.clear();
        dvd(name, block, cb);
        advance(cpu, ms(1));
        return callbacks.size() == 1 && callbacks[0].a1 == block ? callbacks[0].a0 : 0xDEADu;
    };
    check(ask("DVDGetStreamErrorStatusAsync") == 1 && ask("DVDGetStreamPlayAddrAsync") == kBig + 0x10000, "its status is playing; its address is the audio layer's");
    check(ask("DVDStopStreamAtEndAsync") == 0 && avf::g_stream_stops == 1, "it is told to stop at its end");
    callbacks.clear();
    dvd("DVDPrepareStreamAsync", file2, 0x8000, 0, cb);
    advance(cpu, ms(1));
    check(callbacks.size() == 1 && callbacks[0].a0 == 0xFFFFFFFEu && rt::peek32(file2 + 0x0C) == 9 && avf::g_stream_at == kBig + 0x8000,
          "another isn't taken until it has: state 9, result -2");
    avf::g_stream_playing = false;
    callbacks.clear();
    dvd("DVDPrepareStreamAsync", file2, 0x8000, 0, cb);
    advance(cpu, ms(1));
    check(callbacks.size() == 1 && callbacks[0].a0 == 0 && avf::g_stream_at == kBig && avf::g_stream_bytes == 0x8000, "and is once it has");
    // A stream's commands wait behind a read, ahead of reads of lesser priority; a waiting one can be cancelled.
    callbacks.clear();
    dvd("DVDReadAsyncPrio", file1, buffer, 0x20, 0, cb + 4, 2);
    dvd("DVDReadAsyncPrio", file2, buffer, 0x20, 0, cb + 8, 2);
    dvd("DVDCancelStreamAsync", block, cb + 12);
    dvd("DVDGetStreamErrorStatusAsync", block2, cb + 16);
    check(rt::peek32(block + 0x0C) == 2 && dvd("DVDCancel", block2) == 0 && callbacks.size() == 1 && callbacks[0].a0 == 0xFFFFFFFDu,
          "a waiting stream command is cancelled like a read");
    advance(cpu, ms(500));
    check(callbacks.size() == 4 && callbacks[1].fn == cb + 4 && callbacks[2].fn == cb + 12 && callbacks[3].fn == cb + 8 && avf::g_stream_cancels == 1 &&
              dvd("DVDGetStreamErrorStatusAsync", block) == 1 && dvd("DVDCancel", block) == 0 && dvd("DVDGetDriveStatus") == 0,
          "streams' commands run by priority among the reads; the one running is cancelled too");
    uint8_t streamed[16];
    bool same = avf::g_stream_reader && avf::g_stream_reader(kBig + 5, streamed, sizeof streamed);
    for (uint32_t i = 0; same && i < sizeof streamed; ++i) same = streamed[i] == byte_at(kBig + 5 + i);
    check(same && avf::take_dvd_problem().empty(), "the audio layer reads the disc's bytes");
    check(!avf::g_stream_reader(uint64_t{1} << 40, streamed, sizeof streamed), "and hears when it can't");
    bool stays = true;
    const std::string silent = avf::take_dvd_problem(&stays);
    check(silent.contains("music") && silent.contains(path.filename().string()) && !stays, "of which the player is told, for a while");
    check(!avf::g_stream_reader(uint64_t{1} << 40, streamed, sizeof streamed) && avf::take_dvd_problem().empty(), "but once");

    // F-Zero AX reads the disc's own header, by its place on the disc.
    qilin::set_running_build(*qilin::region_for("GFZJ8P", 0));
    callbacks.clear();
    check(dvd("DVDReadAbsAsyncPrio", block, buffer, 0x20, 0, cb, 2) == 1 && (advance(cpu, ms(500)), callbacks.size()) == 1 &&
              callbacks[0].a0 == 0x20 && std::memcmp(rt::guest_ptr(buffer), "GTSE01", 6) == 0,
          "DVDReadAbsAsyncPrio reads from the start of the disc");

    // A damaged image: a read of the bad part ends as the drive's fatal error, and so does all after it.
    // (The drive's state is asked 30 times and more, as F-Zero GX's
    // message does: else the runtime stops the game after 10 s, and this test with it.)
    qilin::set_running_build(*qilin::region_for("GFZE01", 0));
    disc.reset();
    {
        const Bytes image = damaged_gcz(build(), kBig + 0x10000);
        std::ofstream(path, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
    }
    auto hurt = qilin::disc::Disc::open(path);
    check(hurt.has_value(), "an image damaged in the middle opens");
    if (hurt) {
        disc.emplace(std::move(*hurt));
        callbacks.clear();
        dvd("DVDReadAsyncPrio", file2, buffer, 0x20, 0, cb, 2);
        advance(cpu, ms(500));
        check(callbacks.size() == 1 && callbacks[0].a0 == 0x20 && dvd("DVDGetDriveStatus") == 0, "what isn't damaged reads as ever");
        callbacks.clear();
        dvd("DVDReadAsyncPrio", file2, buffer, 0x20, 0x10000, cb, 2);
        dvd("DVDReadAsyncPrio", file1, buffer2, 0x20, 0, cb + 4, 2);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (callbacks.empty() && std::chrono::steady_clock::now() < until) advance(cpu, ms(1));
        check(!callbacks.empty() && callbacks[0].fn == cb && callbacks[0].a0 == 0xFFFFFFFFu && rt::peek32(file2 + 0x0C) == 0xFFFFFFFFu &&
                  dvd("DVDGetDriveStatus") == 0xFFFFFFFFu,
              "the damaged part: result -1, state -1, and the drive's state -1");
        const std::string problem = avf::take_dvd_problem(), name = path.filename().string();
        check(problem.contains("The disc image " + name) && problem.contains("qilin-disc verify \"" + name) && avf::take_dvd_problem().empty(),
              "the player is told once which image, and how to check it");
        check(!avf::g_stream_reader(uint64_t{1} << 40, streamed, sizeof streamed) && avf::take_dvd_problem().empty(),
              "music that can't be read after it takes nothing of that off the screen");
        check(avf::g_bytes_kept.load() >= 0x20, "what is read is offered to the modules' keeper");
        advance(cpu, ms(1));
        check(callbacks.size() == 2 && callbacks[1].fn == cb + 4 && callbacks[1].a0 == 0xFFFFFFFFu && dvd("DVDReadPrio", file1, buffer, 0x20, 0, 2) == 0xFFFFFFFFu,
              "the read waiting behind it and the next one fail too");
        for (int i = 0; i < 40; ++i) dvd("DVDGetDriveStatus");
        advance(cpu, ms(20'000));
        check(dvd("DVDGetDriveStatus") == 0xFFFFFFFFu, "a game that shows its own message isn't stopped");
    }

    disc.reset();
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
