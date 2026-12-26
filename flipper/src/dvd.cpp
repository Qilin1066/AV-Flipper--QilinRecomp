// The DVD library's replacements (dolphin/dvd): the disc's file system and its
// data from the disc the port was started with (an image or an extracted
// folder, qilin/disc: every read is by disc offset), and the drive's
// one-at-a-time command queue with a drive's timing.
//
// Two of the games play their music by streaming it from the disc (Super Monkey Ball 1 and 2: the
// drive decodes it and feeds the audio interface). Its commands go through the same queue; the
// sound itself is the audio layer's (audio.hpp, disc_stream_*).
//
// Guest structures, from GEZE8P's code and the same in the games' SDKs (DVDReadAbsAsyncPrio, 801DE2A0;
// DVDReadPrio, 801DC50C): a DVDCommandBlock is 0x30
// bytes, with the command at +0x08, the state at +0x0C (0 done, 1 busy,
// 2 waiting, 10 cancelled, -1 fatal error), the disc offset at +0x10, the
// length at +0x14, the buffer at +0x18, the bytes transferred at +0x20 and the
// callback at +0x28; a DVDFileInfo is a command block, then the file's start
// on the disc in bytes at +0x30, its length at +0x34 and the callback for
// asynchronous reads at +0x38.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "audio.hpp"
#include "build.hpp"
#include "boot.hpp"
#include "gpu.hpp"
#include "qilin/disc/disc.hpp"
#include "qilin/rt/options.hpp"
#include "qilin/rt/report.hpp"
#include "qilin/rt/thread.hpp"
#include "dvd_retry.hpp"
#include "later.hpp"
#include "load_trace.hpp"
#include "os.hpp"
#include "priority.hpp"
#include "threads.hpp"

namespace avf {
namespace rt = qilin::rt;
using rt::Cpu;

namespace {

// The file table, as the disc library decodes it: an entry's index is the
// SDK's entry number. Paths start at the current directory: the root until the
// game's DVDChangeDir.
const std::vector<qilin::disc::Entry>& fst() { return game_disc().entries(); }
uint32_t g_current_dir = 0;  // an entry number

bool same_name(const std::string& a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

// The SDK's lookup: from the current directory, or the root after a leading
// '/'; "." and ".." step in place and up; names compare without case. (Long
// names are allowed: OSInit sets the flag for it, 801D2254.)
int32_t path_to_entry(std::string_view path) {
    const auto& entries = fst();
    uint32_t dir = g_current_dir;
    if (!path.empty() && path[0] == '/') {
        dir = 0;
        path.remove_prefix(1);
    }
    while (!path.empty()) {
        const size_t slash = path.find('/');
        const std::string_view part = path.substr(0, slash);
        path = slash == std::string_view::npos ? std::string_view{} : path.substr(slash + 1);
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            dir = entries[dir].parent;
            continue;
        }
        bool found = false;
        for (uint32_t i = dir + 1; i < entries[dir].end;) {
            if (same_name(entries[i].name, part)) {
                if (!entries[i].directory && !path.empty()) return -1;  // a file used as a directory
                dir = i;
                found = true;
                break;
            }
            i = entries[i].directory ? entries[i].end : i + 1;
        }
        if (!found) return -1;
    }
    return static_cast<int32_t>(dir);
}

// ---- the drive: one command at a time, the rest waiting by priority, each
// finishing as an interrupt after the time a drive takes. The game's own
// bookkeeping counts on reads taking time (a completion callback that runs
// before the call that started the read has returned finds it half done).
constexpr uint32_t kCommand = 0x08, kState = 0x0C, kOffset = 0x10, kLength = 0x14, kAddr = 0x18, kTransferred = 0x20,
                   kCallback = 0x28;
constexpr uint32_t kFileStart = 0x30, kFileLength = 0x34, kFileCallback = 0x38;
enum : uint32_t { kEnd = 0, kBusy = 1, kWaiting = 2, kIgnored = 9, kCancelled = 10, kFatal = 0xFFFFFFFFu };
// The commands at +0x08 (Super Monkey Ball's stateBusy, 800CD374).
enum : uint32_t { kRead = 1, kPrepareStream = 6, kCancelStream = 7, kStopStreamAtEnd = 8, kStreamErrorStatus = 9, kStreamPlayAddress = 10 };
constexpr uint32_t kSyncQueue = 0x00000200u;  // threads in DVDReadPrio (a key of our own)

// The host's side of a read: the disc's bytes, fetched by the reader thread while the drive's
// time passes, into a buffer of their own. They reach guest memory only when the read
// completes, so a read cancelled meanwhile leaves nothing behind; its fetch is dropped.
struct Fetch {
    uint64_t offset;
    uint32_t length;
    std::vector<uint8_t> data;
    std::string error;  // empty: read
    std::atomic<bool> dropped{false};
    std::mutex lock;
    std::condition_variable ready;
    std::atomic<bool> done{false};  // set under lock
};

// One reader thread, one fetch at a time in the order the drive starts them. A read that
// fails is tried again for a few seconds: a disc image on a network or USB drive can stop
// answering for a moment (a drive spinning up, a network hiccup). The game waits, as the
// console's drive retries a bad sector; only then does the read fail (fail_drive).
// Never destroyed: the thread is detached and may be waiting at exit (see os.cpp's clock).
struct Reader {
    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::shared_ptr<Fetch>> queue;  // under lock
};
Reader& reader() {
    static Reader& r = [] () -> Reader& {
        Reader& made = *new Reader;
        rt::needed_thread("reading the disc", [&made] {
            // Ahead of background work: on a loaded machine (shader compiles on every core) a
            // fetch behind them would make complete() wait, and the game's thread with it.
            set_this_thread_priority(Priority::high);
            const unsigned first_ms = dvd_retry::first_ms();
            for (;;) {
                std::shared_ptr<Fetch> f;
                {
                    std::unique_lock l(made.lock);
                    made.wake.wait(l, [&] { return !made.queue.empty(); });
                    f = std::move(made.queue.front());
                    made.queue.pop_front();
                }
                if (!f->dropped.load(std::memory_order_relaxed)) {
                    f->data.resize(f->length);
                    auto read = game_disc().read(f->offset, std::span(f->data));
                    unsigned retries = 0;
                    for (; !read && retries < dvd_retry::kTimes && !f->dropped.load(std::memory_order_relaxed); ++retries) {
                        rt::log("DVD read of %u bytes at %08llX failed (%s): trying again", f->length,
                                static_cast<unsigned long long>(f->offset), read.error().c_str());
                        std::this_thread::sleep_for(dvd_retry::wait(retries, first_ms));  // 0.1 s, then twice as long: 6.3 s in all
                        read = game_disc().read(f->offset, std::span(f->data));
                    }
                    if (read) keep_module_bytes(f->offset, f->data);
                    if (!read) f->error = read.error();
                    // Said too when a retry got the bytes: the log then shows a passing hiccup (the drive
                    // the image is on), not only the failures, which read as if the game had stopped there.
                    else if (retries)
                        rt::log("DVD read of %u bytes at %08llX read on retry %u: the game carries on", f->length,
                                static_cast<unsigned long long>(f->offset), retries);
                }
                {
                    std::lock_guard l(f->lock);
                    f->done = true;
                }
                f->ready.notify_all();
                wake_idle();  // (the game's thread may be looking for exactly this: poll_drive)
            }
        }).detach();
        return made;
    }();
    return r;
}
std::shared_ptr<Fetch> fetch(uint64_t offset, uint32_t length) {
    auto f = std::make_shared<Fetch>();
    f->offset = offset, f->length = length;
    Reader& r = reader();
    {
        std::lock_guard l(r.lock);
        r.queue.push_back(f);
    }
    r.wake.notify_one();
    return f;
}

struct Command {
    uint32_t block;
    uint32_t callback;  // guest (result, block), or 0
    int32_t priority;
    uint32_t kind = kRead;  // the block's command
};
std::deque<Command> g_waiting;
Command g_executing{};
std::shared_ptr<Fetch> g_fetch;  // the executing command's bytes
bool g_busy = false, g_completion_posted = false;
// While the finished command's callbacks run, the SDK's executing block is its dummy (a read's end:
// 801DDF6C, its callback at 801DDF90): a read queued from them waits (issueCommand starts one only
// with the drive idle), and the best one waiting starts after them (stateReady, 801DD718, at 801DDF94).
bool g_finishing = false;
uint64_t g_serial = 0;   // of the command running: a completion posted for one cancelled since finds another
uint64_t g_done_at = 0;  // time base
uint64_t g_given = 0;     // a read's bytes are here: what the GPU had been given then (gpu.hpp)
uint64_t g_given_at = 0;  // when that was
bool g_given_set = false;
uint64_t g_look_at = 0;  // past g_done_at and the host's bytes not here: when to look again
uint64_t g_head = 0;     // where the last read ended on the disc
// DVDCancelAsync of the command running (801DE8B8): the SDK's Canceling flag (-23256(r13)) and
// CancelCallback (-23252(r13)). The drive is told to stop; the command stays busy until its next
// interrupt, which ends it as cancelled.
bool g_canceling = false;
uint32_t g_cancel_callback = 0;
// Whether the stream playing was told to stop at its end (the SDK's AutoFinishing).
bool g_stream_finishing = false;
// A read that failed for good leaves the drive in the SDK's fatal state (its FatalErrorFlag, set in
// 80017958 of F-Zero GX and read by DVDGetDriveStatus): every command from then on fails too, and
// DVDGetDriveStatus says -1. Super Monkey Ball 1 and 2 and F-Zero GX ask it while they wait for a
// read, and show their own message of a disc error until the console is turned off.
bool g_failed = false;
uint64_t g_failed_at = 0;     // time base
uint32_t g_failed_heard = 0;  // how often the game has been told
std::string g_failure;        // what failed, and the image's name
std::mutex g_problem_lock;
std::string g_problem;  // take_dvd_problem's, under the lock
bool g_problem_stays = false;
std::atomic<void (*)(const char*)> g_show_lost{nullptr};  // on_dvd_lost
// The end of a game that shows no message of its own: the log and, with a window, a message box.
[[noreturn]] void disc_lost(Cpu* c) {
    if (const auto show = g_show_lost.load()) rt::on_fatal(show);
    rt::fatal(c, "%s", g_failure.c_str());
}
constexpr uint64_t kFailedUnheard = 10;  // seconds

// How long a read takes. The drive turns at a constant rate, so data passes
// faster towards the outer edge: 2 MiB/s at the start of the disc to 3.125
// MiB/s at the end of a full one (Dolphin's figures for the GameCube's drive),
// taken here as linear in the offset. Moving the head costs a seek: 20 ms and
// up to 100 ms more with the distance. The player's disc speed (os.hpp's
// g_disc_speed, asked as each read starts), or AVF_DVD_SPEED=<n> (for tests),
// divides both; 0: no time but the host's. Faster than the console's, a read
// still takes half a millisecond: its caller goes on for a few instructions
// after asking (it notes the read as under way), and none may end before that.
constexpr uint64_t kLeastRead = kTimerHz / 2000;
double drive_speed() {
    static const double asked = [] {
        const auto value = rt::env_finite_real("AVF_DVD_SPEED");
        return value && *value >= 0.0 ? *value : -1.0;
    }();
    return asked >= 0.0 ? asked : double(g_disc_speed.load(std::memory_order_relaxed));
}
uint64_t read_deadline(uint64_t now, uint64_t offset, uint32_t length) {
    const double speed = drive_speed();
    if (speed == 0.0) return now + kLeastRead;
    constexpr double kFullDisc = double(qilin::disc::kDiscSize), kMiB = 1048576.0;
    const double rate = (2.0 + 1.125 * std::min(1.0, double(offset) / kFullDisc)) * kMiB;
    const double distance = offset > g_head ? double(offset - g_head) : double(g_head - offset);
    const double seek = distance < 32768.0 ? 0.0 : 0.020 + 0.100 * std::min(1.0, distance / kFullDisc);
    const double normal_ticks = (seek + double(length) / rate) * double(kTimerHz);
    const double adjusted_ticks = speed > 1.0 ? std::max(normal_ticks / speed, double(kLeastRead)) : normal_ticks / speed;
    const uint64_t available = UINT64_MAX - now;  // UINT64_MAX means no pending timer.
    if (adjusted_ticks < 0x1p64) {
        const auto ticks = static_cast<uint64_t>(adjusted_ticks);
        if (ticks < available) return now + ticks;
    }
    const auto fallback = static_cast<uint64_t>(normal_ticks);
    return fallback < available ? now + fallback : UINT64_MAX - 1;
}

void start_next() {
    if (g_busy || g_finishing || g_waiting.empty()) return;
    g_executing = g_waiting.front();
    g_waiting.pop_front();
    g_busy = true;
    g_completion_posted = false, g_given_set = false;
    ++g_serial;
    const uint32_t b = g_executing.block;
    rt::poke32(b + kState, kBusy);
    if (g_failed) {
        g_fetch.reset();
        g_done_at = time_base() + ticks_from_us(500);  // (complete() fails it; no data moves)
    } else if (g_executing.kind == kRead) {
        g_fetch = fetch(rt::peek32(b + kOffset), rt::peek32(b + kLength));
        g_done_at = read_deadline(time_base(), rt::peek32(b + kOffset), rt::peek32(b + kLength));
    } else {
        g_fetch.reset();
        g_done_at = time_base() + ticks_from_us(500);  // a command that moves no data: an estimate, not measured
        if (g_executing.kind == kPrepareStream) disc_stream_expect(rt::peek32(b + kOffset), rt::peek32(b + kLength));
    }
    note_deadline(g_done_at);  // the poll clock
    wake_idle();
}

// `drive`: the command the drive was running, whose end starts the next one after the callbacks
// (the read's, then a cancel's), as the SDK's stateReady comes after them.
void finish(Cpu& c, const Command& cmd, uint32_t state, int32_t result, bool drive, uint32_t cancel_callback = 0) {
    rt::poke32(cmd.block + kState, state);
    if (cmd.callback || cancel_callback) {
        // The SDK calls it from the drive's interrupt, interrupts off. A cancel
        // comes here from the caller's own thread: off for the callback there
        // too, so nothing is delivered (and no thread switched to) inside it.
        const bool enabled = interrupts_enabled();
        set_interrupts_enabled(false);
        g_finishing = drive;
        if (cmd.callback) guest_callback(c, cmd.callback, static_cast<uint32_t>(result), cmd.block);
        if (cancel_callback) guest_callback(c, cancel_callback, 0, cmd.block);
        g_finishing = false;
        set_interrupts_enabled(enabled);
    }
    if (drive) start_next();
    wake_all(c, kSyncQueue);
}

// A streaming command's end (cbForStateBusy, 800CD634).
void complete_stream(Cpu& c, const Command& cmd) {
    uint32_t state = kEnd;
    int32_t result = 0;
    switch (cmd.kind) {
    case kPrepareStream:
        // While a stream told to stop at its end still plays, the next one isn't taken: the game asks again.
        if (g_stream_finishing && disc_stream_playing()) {
            state = kIgnored, result = -2;
            break;
        }
        g_stream_finishing = false;
        disc_stream_prepare(rt::peek32(cmd.block + kOffset), rt::peek32(cmd.block + kLength));
        break;
    case kCancelStream: disc_stream_cancel(); break;
    case kStopStreamAtEnd:
        g_stream_finishing = true;
        disc_stream_stop_at_end();
        break;
    case kStreamErrorStatus: result = disc_stream_playing() ? 1 : 0; break;
    case kStreamPlayAddress: result = static_cast<int32_t>(disc_stream_address()); break;
    default: rt::fatal(&c, "DVD: the drive was given command %u, which isn't one of the library's", cmd.kind);
    }
    if (devices_log()) rt::log("DVD: stream command %u = %d", cmd.kind, result);
    g_busy = false;
    finish(c, cmd, state, result, true);
}

std::string image_name() {
    const auto name = game_disc().path().filename().u8string();
    return std::string(name.begin(), name.end());
}
std::string how_to_check([[maybe_unused]] const std::string& image) {
#if defined(QILIN_ANDROID)  // (no command line here, and the image is the app's own copy: LauncherActivity's button)
    return "Close the game and choose your disc image again.";
#elif defined(QILIN_IOS)
    return "Copy the image to this device again.";
#else
    return "To check it: qilin-disc verify \"" + image + "\"";
#endif
}

// A read that can't be had, however often it was tried: the drive's fatal error (cbForStateError's end).
void fail_drive(Cpu& c, uint32_t length, uint32_t offset, const std::string& why) {
    const std::string image = image_name();
    std::string problem = "The disc image " + image + " can't be read.\nIt is damaged, or was removed, or the drive it is on stopped answering.\n";  // (whole sentences: each is a phrase of menu_phrases.inc)
    problem += how_to_check(image);
    char where[64];
    std::snprintf(where, sizeof where, " (%u bytes at %08X: ", length, offset);
    g_failure = problem + where + why + ")";
    std::replace(g_failure.begin(), g_failure.end(), '\n', ' ');
    // F-Zero AX has the same question in its loading, but nothing to show for the answer (80007160):
    // it would wait for ever on a still picture.
    if (build::current().triforce()) disc_lost(&c);
    rt::log("DVD: %s. The game is told of a fatal disc error, as by the console's drive", g_failure.c_str());
    g_failed = true, g_failed_at = time_base();
    const std::lock_guard lock(g_problem_lock);
    g_problem = std::move(problem), g_problem_stays = true;
}

// The streamed music's bytes (the audio layer's own thread). Tried again for less long than the
// game's reads (0.7 s: the bytes read ahead last a little longer than that); what stays unread plays
// as silence, and the game goes on. The player is told, once a run.
constexpr unsigned kStreamTries = 3;
bool read_stream(uint64_t offset, uint8_t* out, size_t bytes) {
    const std::span to(out, bytes);
    auto read = game_disc().read(offset, to);
    // (One run of tries for the whole of a damaged track, not one for each part of it.)
    static std::atomic<bool> gave_up{false}, told{false};
    const unsigned first_ms = dvd_retry::first_ms();
    unsigned retries = 0;
    for (; !read && !gave_up.load(std::memory_order_relaxed) && retries < kStreamTries; ++retries) {
        rt::log("streamed music: %zu bytes at %08llX can't be read (%s): trying again", bytes, static_cast<unsigned long long>(offset),
                read.error().c_str());
        std::this_thread::sleep_for(dvd_retry::wait(retries, first_ms));
        read = game_disc().read(offset, to);
    }
    if (read) {
        gave_up.store(false, std::memory_order_relaxed);
        return true;
    }
    gave_up.store(true, std::memory_order_relaxed);
    if (told.exchange(true)) return false;
    const std::string image = image_name();
    rt::log("streamed music: %zu bytes at %08llX of %s can't be read (%s): silence in their place", bytes,
            static_cast<unsigned long long>(offset), image.c_str(), read.error().c_str());
    const std::lock_guard lock(g_problem_lock);
    if (g_problem.empty() && !g_problem_stays)  // (a failed read's word is the weightier one, and stays on the screen once taken)
        g_problem_stays = false, g_problem = "A part of the music can't be read from the disc image " + image + ".\nIt is silent there, and the game goes on.\n" + how_to_check(image);
    return false;
}
// Whether the game has taken note, so its own message is up. Super Monkey Ball asks once and then
// only shows it (800ACB10); the others ask again at each frame of it, and F-Zero GX's music library
// asks now and then without looking at the answer.
bool failure_shown() { return g_failed_heard >= (build::current().disc_id.starts_with("GMB") ? 1u : 30u); }

void stop_cancelled(Cpu& c);
void complete(Cpu& c, uint64_t serial) {  // as an interrupt
    if (!g_busy || serial != g_serial) return;  // cancelled since
    if (g_canceling) return stop_cancelled(c);
    g_completion_posted = false;
    const Command cmd = g_executing;
    if (g_failed) {
        g_busy = false;
        return finish(c, cmd, kFatal, -1, true);
    }
    if (cmd.kind != kRead) return complete_stream(c, cmd);
    const uint32_t b = cmd.block, offset = rt::peek32(b + kOffset), length = rt::peek32(b + kLength), addr = rt::peek32(b + kAddr);
    if (addr < 0x80000000u || uint64_t{addr} + length > uint64_t{0x80000000u} + build::current().memory_size) rt::fatal(&c, "DVD read of %u bytes to %08X, outside memory", length, addr);
    // The bytes, which the reader thread has fetched (poll_drive ends no read before).
    const std::shared_ptr<Fetch> f = std::move(g_fetch);
    {
        std::unique_lock l(f->lock);
        f->ready.wait(l, [&] { return f->done.load(); });
    }
    if (f->offset != offset || f->length != length)
        rt::fatal(&c, "DVD read: its block (%08X) changed in flight, from %u bytes at %08llX to %u at %08X", b, f->length,
                  static_cast<unsigned long long>(f->offset), length, offset);
    if (!f->error.empty()) {
        fail_drive(c, length, offset, f->error);
        g_busy = false;
        return finish(c, cmd, kFatal, -1, true);
    }
    std::memcpy(rt::guest_ptr(addr), f->data.data(), length);
    g_load_trace.note(time_base(), addr, length, true, offset);
    g_head = uint64_t{offset} + length;
    rt::poke32(b + kTransferred, length);
    g_busy = false;
    finish(c, cmd, kEnd, static_cast<int32_t>(length), true);
}

void poll_drive() {
    // A game that isn't waiting for its reads where it asks the drive would stand still, or run on
    // without what it wanted, with nothing said: stopped, with the reason.
    if (g_failed && !failure_shown() && time_base() - g_failed_at >= kFailedUnheard * kTimerHz) disc_lost(nullptr);
    if (g_busy && !g_completion_posted && time_base() >= g_done_at) {
        // A stream starts with its first bytes in the drive's buffer: the host's disc may be busy
        // with a read of the game's, and the music would start silent.
        if (g_executing.kind == kPrepareStream && !g_failed && !g_canceling && !disc_stream_ready()) {
            g_done_at = time_base() + ticks_from_us(500);
            note_deadline(g_done_at);
            return;
        }
        // A read whose bytes the host's own disc hasn't given yet takes longer, as one from a
        // scratched disc does: the game runs on, its loading picture moving and its music playing.
        // (Waited for here, it would stop the whole game.)
        const uint64_t now = time_base();
        if (g_executing.kind == kRead && !g_canceling && g_fetch && !g_fetch->done.load(std::memory_order_acquire)) {
            g_look_at = now + ticks_from_us(500);  // (the reader thread wakes the game before that)
            note_deadline(g_look_at);
            return;
        }
        // Nor does it end while the GPU may still read what the bytes replace.
        if (g_executing.kind == kRead && !g_canceling) {
            if (!g_given_set) g_given = gpu_given(), g_given_set = true, g_given_at = now;
            if (!gpu_has_read(g_given)) {
                g_look_at = now + ticks_from_us(250);
                note_deadline(g_look_at);
                return;
            }
            if (now != g_given_at) gpu_kept_load(now - g_given_at);
        }
        if (const uint64_t late = g_given_set ? g_given_at - g_done_at : 0; g_executing.kind == kRead && late >= kTimerHz / 4) {
            static unsigned said = 0;
            if (++said <= 20)
                rt::log("DVD: the drive the disc image is on took %llu ms longer than the console's for %u bytes at %08X: the game ran on meanwhile",
                        static_cast<unsigned long long>(late * 1000 / kTimerHz), rt::peek32(g_executing.block + kLength),
                        rt::peek32(g_executing.block + kOffset));
        }
        g_completion_posted = true;
        post_interrupt([serial = g_serial](Cpu& c) { complete(c, serial); });
    }
}

// Queue a command whose block is filled in, first come first served within a priority.
void enqueue(const Command& cmd) {
    rt::poke32(cmd.block + kCommand, cmd.kind);
    rt::poke32(cmd.block + kCallback, cmd.callback);
    rt::poke32(cmd.block + kState, kWaiting);
    auto at = g_waiting.begin();
    while (at != g_waiting.end() && at->priority <= cmd.priority) ++at;
    g_waiting.insert(at, cmd);
    start_next();
}

// Queue a read by disc offset.
void queue_read(uint32_t block, uint32_t addr, uint32_t length, uint32_t offset, uint32_t callback, int32_t priority) {
    rt::poke32(block + kAddr, addr);
    rt::poke32(block + kLength, length);
    rt::poke32(block + kOffset, offset);
    rt::poke32(block + kTransferred, 0);
    enqueue({block, callback, priority});
}

// The bounds DVDReadPrio and DVDReadAsyncPrio check (they panic outside them):
// the offset inside the file, the end within the file rounded up to the
// drive's 32 bytes.
void check_bounds(Cpu& c, const char* who, uint32_t fi, uint32_t length, uint32_t offset) {
    const uint32_t size = rt::peek32(fi + kFileLength);
    if (offset >= size) rt::fatal(&c, "%s: offset %u is outside the file (%u bytes)", who, offset, size);
    if (uint64_t{offset} + length >= uint64_t{size} + 32) rt::fatal(&c, "%s: %u bytes at %u run past the file's end (%u bytes)", who, length, offset, size);
}

// ---- the API
void DVDInit(Cpu&) {  // OSInit calls it, and the game again
    static bool done = false;
    if (done) return;
    done = true;
    // (Called from the audio's thread: the disc's reads may come from several at once.)
    set_disc_stream_reader(read_stream);
    add_timer_source(poll_drive, [] {
        if (g_busy && !g_completion_posted) return std::max(g_done_at, g_look_at);
        return g_failed && !failure_shown() ? g_failed_at + kFailedUnheard * kTimerHz : UINT64_MAX;
    });
}

void DVDConvertPathToEntrynum(Cpu& c) {
    c.r[3] = static_cast<uint32_t>(path_to_entry(reinterpret_cast<const char*>(rt::guest_ptr(c.r[3]))));
}

// The last file opened and when (steady clock, ns), for the watchdog's report of a game that
// stands still (dvd_last_open: any thread).
std::atomic<int32_t> g_last_opened{-1};
std::atomic<int64_t> g_last_opened_ns{0};
int64_t steady_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool open_entry(uint32_t n, uint32_t fi) {
    const auto& entries = fst();
    if (n >= entries.size() || entries[n].directory) return false;
    static const bool say = std::getenv("AVF_DVD_LOG") != nullptr;  // development: which files the game opens, and when
    static const uint64_t first = time_base();
    if (say) rt::log("DVD: %.2f s: opens %s (%u bytes)", double(time_base() - first) / double(kTimerHz), entries[n].path.c_str(), entries[n].size);
    g_last_opened_ns.store(steady_ns(), std::memory_order_relaxed);
    g_last_opened.store(static_cast<int32_t>(n), std::memory_order_release);
    rt::poke32(fi + kFileStart, entries[n].offset);
    rt::poke32(fi + kFileLength, entries[n].size);
    rt::poke32(fi + kTransferred, 0);
    rt::poke32(fi + kFileCallback, 0);
    rt::poke32(fi + kState, kEnd);
    return true;
}
void DVDOpen(Cpu& c) {  // (path, fileInfo) -> TRUE, or FALSE if there's no such file
    const char* path = reinterpret_cast<const char*>(rt::guest_ptr(c.r[3]));
    const int32_t n = path_to_entry(path);
    if (n < 0) rt::log("DVDOpen: there's no %s on the disc", path);
    else if (fst()[static_cast<uint32_t>(n)].directory) rt::log("DVDOpen: %s is a folder on the disc, not a file", path);
    c.r[3] = n >= 0 && open_entry(static_cast<uint32_t>(n), c.r[4]);
}

// The executing read's bytes never reach the guest (a streaming command has none).
void drop_fetch() {
    if (g_fetch) g_fetch->dropped.store(true, std::memory_order_relaxed);
    g_fetch.reset();
}

void DVDFastOpen(Cpu& c) {  // (entry number, fileInfo) -> TRUE, or FALSE for a directory or a bad number
    c.r[3] = static_cast<int32_t>(c.r[3]) >= 0 && open_entry(c.r[3], c.r[4]);
}

// ---- directories
int32_t directory_at(uint32_t path) {  // its entry number, or -1
    const int32_t n = path_to_entry(reinterpret_cast<const char*>(rt::guest_ptr(path)));
    return n >= 0 && fst()[static_cast<uint32_t>(n)].directory ? n : -1;
}
void DVDChangeDir(Cpu& c) {  // (path) -> TRUE, or FALSE if it isn't a directory
    const int32_t n = directory_at(c.r[3]);
    if (n < 0) rt::log("DVDChangeDir: there's no folder %s on the disc", reinterpret_cast<const char*>(rt::guest_ptr(c.r[3])));
    else g_current_dir = static_cast<uint32_t>(n);
    c.r[3] = n >= 0;
}
// DVDDir: the directory's entry, the next entry to give, the first past it.
void DVDOpenDir(Cpu& c) {  // (path, dir) -> TRUE, or FALSE if it isn't a directory
    const int32_t n = directory_at(c.r[3]);
    if (n >= 0) {
        const uint32_t dir = c.r[4], entry = static_cast<uint32_t>(n);
        rt::poke32(dir, entry);
        rt::poke32(dir + 4, entry + 1);
        rt::poke32(dir + 8, fst()[entry].end);
    }
    c.r[3] = n >= 0;
}
// (dir, entry) -> TRUE, or FALSE past the last. DVDDirEntry: the entry's number, whether it is a
// directory, and its name: in the file table's strings, which the boot placed in guest memory.
void DVDReadDir(Cpu& c) {
    const uint32_t dir = c.r[3], out = c.r[4], next = rt::peek32(dir + 4);
    const auto& entries = fst();
    if (next <= rt::peek32(dir) || next >= rt::peek32(dir + 8) || next >= entries.size()) {
        c.r[3] = 0;
        return;
    }
    const uint32_t table = rt::peek32(0x80000038u);
    if (!table) rt::fatal(&c, "DVDReadDir: the disc's file table isn't in memory");
    const uint32_t names = table + 12 * static_cast<uint32_t>(entries.size());
    rt::poke32(out, next);
    rt::poke32(out + 4, entries[next].directory);
    rt::poke32(out + 8, names + (rt::peek32(table + 12 * next) & 0x00FFFFFFu));
    rt::poke32(dir + 4, entries[next].directory ? entries[next].end : next + 1);
    c.r[3] = 1;
}
void DVDCloseDir(Cpu& c) { c.r[3] = 1; }

// The drive's interrupt after DVDCancelAsync stopped the command running, as the SDK's
// (801DCECC): the block reads as cancelled, its callback hears -3, then the cancel's 0.
void stop_cancelled(Cpu& c) {
    const Command cmd = g_executing;
    const uint32_t cancel_callback = g_cancel_callback;
    g_busy = false;
    g_canceling = false;
    g_cancel_callback = 0;
    drop_fetch();
    finish(c, cmd, kCancelled, -3, true, cancel_callback);
}

// DVDCancel: take a command out of the queue, or stop the one running; its
// callback hears -3. Done at once, so there's nothing to wait for.
void cancel(Cpu& c, uint32_t block) {
    const uint32_t state = rt::peek32(block + kState);
    if (state == kWaiting) {
        for (auto it = g_waiting.begin(); it != g_waiting.end(); ++it)
            if (it->block == block) {
                const Command cmd = *it;
                g_waiting.erase(it);
                finish(c, cmd, kCancelled, -3, false);
                return;
            }
    } else if (state == kBusy && g_busy && g_executing.block == block && !g_canceling) {  // (else DVDCancelAsync's stop ends it)
        const Command cmd = g_executing;
        g_busy = false;
        drop_fetch();
        finish(c, cmd, kCancelled, -3, true);
    }
}
bool running(uint32_t block) { return rt::peek32(block + kState) == kBusy && g_busy && g_executing.block == block; }
void DVDCancel(Cpu& c) {  // (block) -> 0, or -1 while an asynchronous cancel of it is under way (801DEAE8)
    if (g_canceling && running(c.r[3])) {
        c.r[3] = 0xFFFFFFFFu;
        return;
    }
    cancel(c, c.r[3]);
    c.r[3] = 0;
}
// (block, callback(result, block)) -> TRUE. The read in flight is stopped at the drive's next
// interrupt (a moment later here): only then does its block read as cancelled, its callback hear
// -3 and the cancel's callback 0, in that order, as the SDK ends it (801DCECC); FALSE if a cancel of
// it is already under way (801DE8B8). Any other block at once, the callback hearing 0 interrupts
// off, as the game's DVDCancelAsync calls it (801DE898 for an ended, failed or cancelled block,
// 801DE928 after taking a waiting one out of the queue).
void DVDCancelAsync(Cpu& c) {
    const uint32_t block = c.r[3], callback = c.r[4];
    if (running(block)) {
        if (g_canceling) {
            c.r[3] = 0;
            return;
        }
        g_canceling = true;
        g_cancel_callback = callback;
        run_after(1, [serial = g_serial](Cpu& cc) {
            if (g_busy && g_canceling && serial == g_serial) stop_cancelled(cc);
        });
        c.r[3] = 1;
        return;
    }
    cancel(c, block);
    if (callback) {
        const bool enabled = interrupts_enabled();
        set_interrupts_enabled(false);
        guest_callback(c, callback, 0, block);
        set_interrupts_enabled(enabled);
    }
    c.r[3] = 1;
}
// (block) -> the bytes moved so far. A read here moves its bytes at once when it's done, so
// what the block says (0 until then) is what the drive's length register would leave.
void DVDGetTransferredSize(Cpu& c) { c.r[3] = rt::peek32(c.r[3] + kTransferred); }
void DVDClose(Cpu& c) {  // (fileInfo) -> TRUE: cancels what the file still has going
    cancel(c, c.r[3]);
    c.r[3] = 1;
}

void DVDReadAsyncPrio(Cpu& c) {  // (fileInfo, addr, length, offset, callback, prio) -> TRUE
    const uint32_t fi = c.r[3];
    check_bounds(c, "DVDReadAsync", fi, c.r[5], c.r[6]);
    rt::poke32(fi + kFileCallback, c.r[7]);  // the SDK's own callback passes the result on to it: here it's called directly
    queue_read(fi, c.r[4], c.r[5], rt::peek32(fi + kFileStart) + c.r[6], c.r[7], static_cast<int32_t>(c.r[8]));
    c.r[3] = 1;
}

// (block, addr, length, disc offset, callback, prio) -> TRUE: a read of the disc itself, its header
// too. F-Zero AX's media board answers offsets from 0x80000000 with its own memory: there is none here.
void DVDReadAbsAsyncPrio(Cpu& c) {
    const uint32_t length = c.r[5], offset = c.r[6];
    if (offset >= 0x80000000u)
        rt::fatal(&c, "DVDReadAbsAsyncPrio: %u bytes of the arcade media board's memory at %08X, which isn't provided", length, offset);
    queue_read(c.r[3], c.r[4], length, offset, c.r[7], static_cast<int32_t>(c.r[8]));
    c.r[3] = 1;
}

// ---- streaming. The SDK queues each command at priority 1; the results go to callback(result, block).
void queue_stream(uint32_t block, uint32_t kind, uint32_t callback) { enqueue({block, callback, 1, kind}); }
void prepare_stream(uint32_t block, uint32_t length, uint32_t offset, uint32_t callback) {
    rt::poke32(block + kLength, length);
    rt::poke32(block + kOffset, offset);
    queue_stream(block, kPrepareStream, callback);
}
// (fileInfo, length, offset, callback) -> TRUE; a length of 0: to the file's end. The SDK stops
// for a place or length that isn't whole 32 KiB blocks, or outside the file (800CC04C).
void DVDPrepareStreamAsync(Cpu& c) {
    const uint32_t fi = c.r[3], offset = c.r[5], callback = c.r[6], start = rt::peek32(fi + kFileStart), size = rt::peek32(fi + kFileLength);
    const uint32_t length = c.r[4] ? c.r[4] : size - offset;
    if ((start + offset) % 0x8000 || length % 0x8000)
        rt::fatal(&c, "DVDPrepareStreamAsync: %u bytes at %08X aren't whole 32 KiB blocks", length, start + offset);
    if (offset >= size || uint64_t{offset} + length > size)
        rt::fatal(&c, "DVDPrepareStreamAsync: %u bytes at %u run past the file's end (%u bytes)", length, offset, size);
    rt::poke32(fi + kFileCallback, callback);
    prepare_stream(fi, length, start + offset, callback);
    c.r[3] = 1;
}
void DVDPrepareStreamAbsAsync(Cpu& c) {  // (block, length, disc offset, callback) -> TRUE
    prepare_stream(c.r[3], c.r[4], c.r[5], c.r[6]);
    c.r[3] = 1;
}
template <uint32_t kKind>
void stream_command(Cpu& c) {  // (block, callback) -> TRUE
    queue_stream(c.r[3], kKind, c.r[4]);
    c.r[3] = 1;
}

void DVDReadPrio(Cpu& c) {  // (fileInfo, addr, length, offset, prio) -> bytes read, -1 on a fatal error, -3 if cancelled
    const uint32_t fi = c.r[3];
    check_bounds(c, "DVDRead", fi, c.r[5], c.r[6]);
    queue_read(fi, c.r[4], c.r[5], rt::peek32(fi + kFileStart) + c.r[6], 0, static_cast<int32_t>(c.r[7]));
    for (;;) {
        const uint32_t state = rt::peek32(fi + kState);
        if (state == kEnd) {
            c.r[3] = rt::peek32(fi + kTransferred);
            return;
        }
        if (state == kFatal || state == kCancelled) {
            c.r[3] = state == kFatal ? 0xFFFFFFFFu : 0xFFFFFFFDu;
            return;
        }
        wait_on(c, kSyncQueue);
    }
}

void DVDGetCommandBlockStatus(Cpu& c) {
    status_poll(c, c.r[3]);  // a polling loop: let a pending completion arrive, or wait for it
    const uint32_t s = rt::peek32(c.r[3] + kState);
    c.r[3] = s == 3 ? 1 : s;  // DVD_STATE_COVER_CLOSED reads as busy
}

void DVDGetDriveStatus(Cpu& c) {
    // Only a busy drive is worth waiting for. F-Zero AX asks before each of the 98,304 pieces of
    // the media board's memory it clears at a first start: a wait of up to a millisecond each made
    // that a minute and more of black picture.
    if (g_busy) status_poll(c);
    else deliver_interrupts(c);
    if (g_failed) ++g_failed_heard;
    c.r[3] = g_failed ? kFatal : g_busy ? kBusy : kEnd;
}
void DVDCheckDisk(Cpu& c) { c.r[3] = 1; }  // the game's disc is in the drive
void DVDGetCurrentDiskID(Cpu& c) { c.r[3] = 0x80000000u; }  // where the boot ROM read it to

}  // namespace

std::string take_dvd_problem(bool* stays) {
    const std::lock_guard lock(g_problem_lock);
    if (stays) *stays = g_problem_stays;
    return std::exchange(g_problem, {});
}
void on_dvd_lost(void (*show)(const char*)) { g_show_lost = show; }

std::string dvd_last_open() {
    const int32_t n = g_last_opened.load(std::memory_order_acquire);
    if (n < 0) return "the game has opened no file on the disc yet";
    char text[512];
    std::snprintf(text, sizeof text, "the last file the game opened: %s, %.1f s ago", fst()[static_cast<size_t>(n)].path.c_str(),
                  double(steady_ns() - g_last_opened_ns.load(std::memory_order_relaxed)) / 1e9);
    return text;
}

void log_dvd_state() {
    if (!g_busy) {
        rt::log("DVD: the drive is idle, %zu reads waiting", g_waiting.size());
        return;
    }
    const uint32_t b = g_executing.block;
    const uint64_t now = time_base();
    if (g_executing.kind != kRead) {
        rt::log("DVD: the drive runs stream command %u; %zu more waiting", g_executing.kind, g_waiting.size());
        return;
    }
    rt::log("DVD: the drive reads %u bytes at %08X, due %s%.3f s%s; %zu more waiting", rt::peek32(b + kLength), rt::peek32(b + kOffset),
            g_done_at >= now ? "in " : "", double(g_done_at >= now ? g_done_at - now : now - g_done_at) / double(kTimerHz),
            g_done_at >= now ? "" : " ago", g_waiting.size());
}

namespace {

const build::Native kReplacements[] = {
    // dvdfs.c
    {"DVDConvertPathToEntrynum", DVDConvertPathToEntrynum},
    {"DVDOpen", DVDOpen},
    {"DVDFastOpen", DVDFastOpen},
    {"DVDClose", DVDClose},
    {"DVDChangeDir", DVDChangeDir},
    {"DVDOpenDir", DVDOpenDir},
    {"DVDReadDir", DVDReadDir},
    {"DVDCloseDir", DVDCloseDir},
    {"DVDPrepareStreamAsync", DVDPrepareStreamAsync},
    {"DVDReadAsyncPrio", DVDReadAsyncPrio},
    {"DVDReadPrio", DVDReadPrio},
    // dvd.c
    {"DVDInit", DVDInit},
    {"DVDReadAbsAsyncPrio", DVDReadAbsAsyncPrio},
    {"DVDPrepareStreamAbsAsync", DVDPrepareStreamAbsAsync},
    {"DVDCancelStreamAsync", stream_command<kCancelStream>},
    {"DVDStopStreamAtEndAsync", stream_command<kStopStreamAtEnd>},
    {"DVDGetStreamErrorStatusAsync", stream_command<kStreamErrorStatus>},
    {"DVDGetStreamPlayAddrAsync", stream_command<kStreamPlayAddress>},
    {"DVDGetCommandBlockStatus", DVDGetCommandBlockStatus},
    {"DVDGetDriveStatus", DVDGetDriveStatus},
    {"DVDCancel", DVDCancel},
    {"DVDCancelAsync", DVDCancelAsync},
    {"DVDGetTransferredSize", DVDGetTransferredSize},
    {"DVDGetCurrentDiskID", DVDGetCurrentDiskID},
    {"DVDCheckDisk", DVDCheckDisk},
};

}  // namespace

std::span<const rt::Provided> dvd_replacements() {
    static std::vector<rt::Provided> at;  // (the running build's addresses)
    return build::resolve(kReplacements, at);
}

}  // namespace avf
