// The recompiled game: one program for each (game.hpp), this file the same in all.
//
//   <exe> [--headless | --offscreen] <the disc: an image (.iso, .gcm, .ciso, .gcz, .wia, .rvz) or an extracted folder (sys/, files/)>
//
// The guest runs on threads of its own (threads.cpp); this thread owns the
// window and the GPU: it handles the window's events, draws the frames the
// guest records (renderer.cpp) and shows the frame buffer VI names.
// --headless runs without a window, GPU or sound; --offscreen draws without a
// window (with AVF_DUMP=<folder>, every 60th frame shown is saved there as
// PPM; AVF_DUMP_EVERY=n changes the 60, AVF_DUMP_FROM=s starts at s seconds of game time,
// AVF_DUMP_COUNT=n closes the game after n captures and any scripted menu).
// <exe>.ini in the game's data folder holds the settings (settings.hpp),
// which the settings menu (F1 or Esc, menu.hpp) changes; AVF_SCALE
// overrides the render resolution.
// AVF_INPUT plays the first controller port on a schedule, for runs without
// a player (AVF_INPUT2 to AVF_INPUT4 the others; a port with a script is
// connected from the start): "Start@12,A@14.5,Stick:-100:0@20+3" holds each
// for a fifth of a second, or for the seconds after a +, from that many
// seconds of game time (the game's frames over 60, so a slow GPU doesn't
// shift them); input_map.hpp has the whole of it.
#if defined(__ANDROID__)
#include <malloc.h>
#endif
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include "background.hpp"
#include "tuning.hpp"
#include "boot.hpp"
#include "qilin/disc/disc.hpp"
#include "audio.hpp"
#include "hw.hpp"
#include "gx.hpp"
#include "gpu.hpp"
#include "cabinet_pad.hpp"
#include "triforce/triforce.hpp"
#include "../games/blend_states.hpp"
#include "region.hpp"
#include "../games/game.hpp"
#include "qilin/host/later.hpp"
#include "enhance.hpp"
#include "held.hpp"
#include "hud.hpp"
#include "interp.hpp"
#include "between_load.hpp"
#include "input.hpp"
#include "input_map.hpp"
#include "latency.hpp"
#include "card.hpp"
#include "menu.hpp"
#include "menu_text.hpp"
#include "music_ring.hpp"
#include "os.hpp"
#include "priority.hpp"
#include "profile.hpp"
#include "settings.hpp"
#include "save_history.hpp"
#include "sleep_watch.hpp"
#include "build.hpp"
#include "qilin/host/paths.hpp"
#include "qilin/host/player_language.hpp"
#include "qilin/path.hpp"
#include "qilin/rt/pause.hpp"
#include "qilin/rt/file.hpp"
#include "qilin/rt/options.hpp"
#include "qilin/rt/report.hpp"
#include "qilin/rt/thread.hpp"
#include "renderer.hpp"
#include "recorder.hpp"
#include "texture.hpp"
#include "qilin/host/audio.hpp"
#include "qilin/host/display.hpp"
#include "qilin/host/file_worker.hpp"
#include "qilin/host/motion.hpp"
#include "qilin/host/pacing.hpp"
#include "qilin/host/phone_motor.hpp"
#include "qilin/host/power_saving.hpp"
#include "qilin/host/screen_rest.hpp"
#include "qilin/host/pad.hpp"
#include "qilin/host/session_end.hpp"
#include "qilin/host/thread_priority.hpp"
#include "qilin/host/wheel_force.hpp"
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_cpuinfo.h>
#include <SDL3/SDL_messagebox.h>
#include <SDL3/SDL_power.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>
#include "threads.hpp"
#include "video.hpp"
#if defined(QILIN_IOS)
// iPadOS and iOS: SDL's own main starts UIKit and calls this file's main
// (renamed SDL_main) on the main thread; the disc comes from the app's
// Documents (disc_in_documents, at the end).
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cctype>
#include <exception>
#include "qilin/host/ios.hpp"
#include "qilin/rt/memory.hpp"
#endif
#if defined(QILIN_ANDROID)
// Android: SDL's Java activity (the kit's GameActivity) loads the app's library
// and calls this file's main (renamed SDL_main), which runs the game on a
// thread of its own (at the end); the touch controller (android_touch.hpp).
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <exception>
#include <pthread.h>
#include "android_touch.hpp"
#endif
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <timeapi.h>
#endif
#if !defined(_WIN32) && !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
#include <signal.h>
#include <unistd.h>
#endif

#ifndef AVF_VERSION  // (CMake's project version)
#define AVF_VERSION "?"
#endif

// The lifted code's tables (qilin lift's table.cpp and replaced.cpp), declared
// here rather than through its functions.hpp, so this file builds without the
// lifted code (the Windows download's prebuilt part, tools/player-kit).
namespace qilin::gen {
extern const ::qilin::rt::FunctionEntry kFunctions[];
extern const unsigned kFunctionCount;
extern const ::qilin::rt::ReplacedEntry kReplaced[];
extern const unsigned kReplacedCount;
extern const ::qilin::rt::FunctionEntry kWrapped[];
extern const unsigned kWrappedCount;
}  // namespace qilin::gen

namespace {
// The host asking the program to end other than at the window's close button: Ctrl+C, Ctrl+Break, the
// console window closed, the session ending (Windows), or SIGINT, SIGTERM or SIGHUP where SDL doesn't
// turn them into its quit event. They ended the process on the spot: a save under way and the
// pipelines made were lost, a pad was left rumbling. Counted here, and taken by the main loop as the
// window's close is. `g_host_quit_soon`: the system ends the process itself in about 5 s.
std::atomic<int> g_host_quit{0};
std::atomic<bool> g_host_quit_soon{false};
static_assert(std::atomic<int>::is_always_lock_free);  // (a signal handler's)
#if defined(_WIN32)
BOOL WINAPI on_console_event(DWORD event) {
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT) {
        g_host_quit.fetch_add(1);
        return TRUE;  // (handled: the main loop ends the program)
    }
    g_host_quit_soon.store(true);
    g_host_quit.fetch_add(1);
    // Windows ends the process as soon as this returns: wait for the main loop to end it (it doesn't
    // return from that), within the 5 s the system gives.
    Sleep(4800);
    return TRUE;
}
#elif !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
void on_quit_signal(int) {
    if (g_host_quit.fetch_add(1) >= 2) _exit(130);  // a third: the main loop isn't answering
}
void catch_quit_signal(int number) {
    struct sigaction action {};
    action.sa_handler = on_quit_signal;
    sigemptyset(&action.sa_mask);
    struct sigaction before {};
    // (nohup's, or a shell's for a program in the background: left ignored)
    if (sigaction(number, nullptr, &before) == 0 && before.sa_handler == SIG_IGN) return;
    sigaction(number, &action, nullptr);
}
#endif

bool g_display_locked = false;  // the retraces run at the display's refresh (or a whole fraction of it)
double g_retrace_hz = 59.94;    // (the main thread's: report_timing)

// Vblank steering (Beat the Beat's, Windows): with the retraces locked to the
// display, nudge their speed (within 0.2%) so each frame is presented a few
// ms before a vblank, every frame alike: shown as soon after it's drawn as the
// display allows, without the slow drift between the two clocks bringing
// spells where a frame waits most of a refresh. A PI loop on the time from
// the present to the next vblank (the slack), against a target of 1 ms plus
// four standard deviations of its spread, at least 3 ms.
struct VblankSteer {
    double mean = 0, var = 0, integral = 0, delta = 0;
    uint64_t last = 0, frames = 0, late = 0, slack_count = 0;
    double slack_sum = 0, target = 0;
} g_vbl;
void steer_to_vblank() {
    uint64_t vblank = 0, period = 0;
    if (!g_display_locked || !avf::display_vblank(vblank, period)) return;
    const auto now = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    const double dt = g_vbl.last ? double(now - g_vbl.last) : 0;
    g_vbl.last = now;
    if (dt <= 0 || dt > 4.1 * avf::tick_ns()) {  // a long gap (loading, the menu): start the averages again
        g_vbl.frames = 0;
        return;
    }
    const double p = double(period);
    double since = std::fmod(double(int64_t(now - vblank)), p);
    if (since < 0) since += p;
    const double slack = p - since;  // to the next vblank
    // (Above 166 Hz half a refresh is under the 3 ms floor: half a refresh then. std::clamp with
    // its floor above its ceiling is undefined.)
    g_vbl.target = std::clamp(1e6 + 4.0 * std::sqrt(g_vbl.var), std::min(3.0e6, p / 2), p / 2);
    double e = slack - g_vbl.target;
    if (e > p / 2) e -= p;
    if (e < -p / 2) e += p;
    if (g_vbl.frames >= 16 && std::abs(g_vbl.mean) < 0.5e6 && slack > p - 0.5e6) ++g_vbl.late;  // just missed one
    ++g_vbl.frames;
    constexpr double a = 1.0 / 16;  // about a quarter of a second
    if (g_vbl.frames == 1) g_vbl.mean = e, g_vbl.var = 0;
    const double d = e - g_vbl.mean;
    g_vbl.mean += a * d;
    g_vbl.var = (1 - a) * (g_vbl.var + a * d * d);
    if (g_vbl.frames < 16) return;
    g_vbl.slack_sum += slack, ++g_vbl.slack_count;
    // Presenting early (slack above the target) slows the game a little. Kp 1/s, Ki 0.25/s^2.
    const double es = g_vbl.mean / 1e9, dts = dt / 1e9;
    g_vbl.integral = std::clamp(g_vbl.integral + 0.25 * es * dts, -0.001, 0.001);
    g_vbl.delta = std::clamp(-(1.0 * es + g_vbl.integral), -0.002, 0.002);
    if (g_vbl.frames % 4 == 0) avf::set_retrace_speed(1.0 + g_vbl.delta);
}

// The retrace rate for the display the window is on (video.hpp's
// set_retrace_rate), as host/pacing.hpp chooses it: the display's refresh, or
// a whole fraction of it, when that is the console's 59.94 Hz to within half
// a percent; otherwise, without vsync and on a variable-refresh display
// (which follows the game on its own), the console's own 59.94 Hz by the
// clock. Logged when it changes.
void match_retrace_to_display(qilin::host::Display& display) {
    namespace rt = qilin::rt;
    static uint64_t chosen = 0;  // num << 32 | den
    uint32_t n = 0, d = 0;
    auto* window = static_cast<SDL_Window*>(display.sdl_window());
    if (const SDL_DisplayMode* m = window ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window)) : nullptr) {
        n = static_cast<uint32_t>(m->refresh_rate_numerator), d = static_cast<uint32_t>(m->refresh_rate_denominator);
        if (n == 0 || d == 0) n = static_cast<uint32_t>(std::lround(m->refresh_rate * 1000.0)), d = 1000;
    }
    const double display_hz = n && d ? double(n) / double(d) : 0;
    const bool at50 = avf::at_50();
    static bool was_50 = false;
    if (std::exchange(was_50, at50) != at50) {  // PAL's 50 Hz, or its 60: another refresh is the even one
        qilin::host::Picture p = display.picture();
        p.at_50 = at50;
        display.set_picture(p);
        if (window && display.fullscreen() && p.match_refresh && p.vsync && !p.variable_refresh) display.set_fullscreen(true);
        chosen = 0;
    }
    const qilin::host::RetraceRate r = qilin::host::retrace_rate(n, d, display.picture().vsync, display.picture().variable_refresh, at50);
    g_display_locked = r.locked;
    g_retrace_hz = r.hz();
    avf::g_display_hz.store(display_hz, std::memory_order_relaxed);
    const uint64_t key = uint64_t(r.num) << 32 | r.den;
    if (key == chosen) return;
    chosen = key;
    avf::set_retrace_rate(r.num, r.den, at50);
    if (r.locked)
        rt::log("retraces at %.3f Hz, matching the display's %.3f Hz refresh (a frame every %u)", r.hz(), display_hz, r.every);
    else
        rt::log("retraces at %.3f Hz, the console's own%s", r.hz(),
                !display.picture().vsync              ? " (no vsync)"
                : display.picture().variable_refresh ? " (variable refresh)"
                : display_hz > 0                     ? " (the display's refresh isn't near a multiple of it: frames are uneven)"
                                                     : "");
}
#if defined(QILIN_ANDROID)
// Once a second: tells GameActivity the rate the screen is asked to follow (host/pacing.hpp's wished_refresh), when it changed.
static void wish_refresh(bool between_frames, double own_hz, double game_hz) {
    static int told = 0;
    if (const int rate = qilin::host::wished_refresh(between_frames, own_hz, game_hz); rate != told && SDL_SendAndroidMessage(0x8001, rate)) {
        told = rate;
        qilin::rt::log("display: asked Android for %d pictures a second (0: as the screen does)", rate);
    }
}
#endif
}  // namespace

// Passes of the main loop, for the watchdog, and what the loop is doing (a phrase that lives
// for the program), for its report of a loop that has stopped.
static std::atomic<uint64_t> g_main_passes{0};
static std::atomic<const char*> g_main_doing{"starting"};
// The program's name, told to the host layer (the data folder, its lock) and the settings.
static void name_program() {
    qilin::host::set_program(avf::game().exe, avf::game().title);
    avf::set_settings_name(avf::game().exe);
}
static void main_doing(const char* what) { g_main_doing.store(what, std::memory_order_relaxed); }

// A thread that only watches: says in the log when the game draws no new
// frame for 10 s while not paused (stuck, or a long load), and when the main
// loop (input, drawing, presenting) stops for 5 s, and when each goes again.
// It changes nothing: the log is for working out what happened.
static void start_watchdog() {
    std::thread watch;
    if (!qilin::rt::try_thread(watch, [] {
        namespace rt = qilin::rt;
        avf::set_this_thread_priority(avf::Priority::background);
        rt::set_thread_role("the watchdog");
        uint32_t frames = avf::frame_count();
        uint64_t passes = g_main_passes.load(std::memory_order_relaxed);
        unsigned game_still = 0, main_still = 0;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            const uint32_t f = avf::frame_count();
            if (f != frames || avf::game_parked()) {
                if (game_still >= 10) rt::log("watchdog: the game draws again, after %u s without a new frame", game_still);
                frames = f, game_still = 0;
            } else if (++game_still == 10 || game_still == 60) {
                // With what the game was doing: its threads and the drive at the next retrace
                // (vi.cpp), the last file it opened, and the main loop's state. (The line alone
                // said nothing of where a player's game had stopped.)
                rt::log("watchdog: the game has drawn no new frame for %u s (stuck, or a long load); %s; the main loop: %s", game_still,
                        avf::dvd_last_open().c_str(), g_main_doing.load(std::memory_order_relaxed));
                avf::request_stuck_report();
            }
            const uint64_t p = g_main_passes.load(std::memory_order_relaxed);
            if (p != passes) {
                if (main_still >= 5) rt::log("watchdog: the main loop runs again, after %u s stopped", main_still);
                passes = p, main_still = 0;
            } else if (++main_still == 5) {
                rt::log("watchdog: the main loop (input, drawing, presenting) has been stopped for 5 s, at: %s",
                        g_main_doing.load(std::memory_order_relaxed));
            }
        }
    })) return;  // (the game does without it)
    watch.detach();
}

// Pictures presented (the game's frames, and those between them), for the readout.
static std::atomic<uint64_t> g_pictures_shown{0};
// The file a start leaves in the data folder until the game's first picture (<exe>.starting). The start
// after one that never got there leaves other programs' Vulkan overlays out. Empty: none left.
static std::filesystem::path g_starting_file;
static void start_over() {  // the first picture, or an end that has nothing to do with drawing
    if (g_starting_file.empty()) return;
    std::error_code ec;
    std::filesystem::remove(std::exchange(g_starting_file, {}), ec);
}
static void picture_presented() {
    if (g_pictures_shown.fetch_add(1, std::memory_order_relaxed) == 0) {
        qilin::rt::log("first game picture presented");
        start_over();
    }
}

// The F3 readout's details (each second) and the timing log (each 5 s).
// The paced presents (pictures between frames without vsync): how long before the present the wait
// for a frame gives up, its timeout being coarse (a condition variable's wait on Windows ends on
// the 1 ms timer tick, up to 2 ms late; elsewhere within about 0.1 ms), and the wait for the rest.
#if defined(_WIN32)
constexpr uint64_t kPresentSlackNs = 2'000'000;
#else
constexpr uint64_t kPresentSlackNs = 250'000;
#endif
// Until `target_ns` (steady_clock's nanoseconds), as closely as the OS allows, looking for a frame
// every quarter of a millisecond: one that comes is handed back at once (null: the time came), so
// that its arrival is timed as before. On Windows the slices are a high-resolution waitable timer's
// (Windows 10 1803 on; within about 0.1 ms, where a plain sleep ends on the 1 ms tick), elsewhere
// OS sleeps; the last 0.3 ms is spun (yielded, the core may come back milliseconds late). A present on time to a fraction of a millisecond is a
// picture whose phase is what is seen, not one up to 2 ms off.
static std::unique_ptr<avf::gx::Frame> present_wait_until(uint64_t target_ns) {
    const auto now_ns = [] {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    };
    constexpr uint64_t kSliceNs = 250'000, kSpinNs = 300'000;
#if defined(_WIN32)
    struct Timer {
        HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        ~Timer() {
            if (h) CloseHandle(h);
        }
    };
    static Timer timer;  // (the main thread's alone)
#endif
    for (uint64_t now = now_ns(); now < target_ns; now = now_ns()) {
        if (auto f = avf::gx::next_frame_us(0)) return f;
        if (now + kSpinNs >= target_ns) {
            qilin::rt::cpu_pause();
            continue;
        }
        const uint64_t slice = std::min(kSliceNs, target_ns - kSpinNs - now);
#if defined(_WIN32)
        LARGE_INTEGER due;
        due.QuadPart = -static_cast<LONGLONG>(std::max<uint64_t>(1, slice / 100));
        if (!timer.h || !SetWaitableTimer(timer.h, &due, 0, nullptr, nullptr, FALSE) || WaitForSingleObject(timer.h, INFINITE) != WAIT_OBJECT_0)
            std::this_thread::yield();
#else
        std::this_thread::sleep_for(std::chrono::nanoseconds(slice));
#endif
    }
    return nullptr;
}

// Main-thread statistics for deciding how many optional pictures to submit.
static avf::interp::BetweenLoad between_load;
static double requested_picture_hz = 0.0;
static uint64_t between_ns_before = 0, between_timed_before = 0;

static void report_timing(qilin::host::Display* display, avf::Menu* menu, qilin::host::AudioOut* audio, avf::Renderer* renderer = nullptr) {
    namespace rt = qilin::rt;
    using clock = std::chrono::steady_clock;
    static auto next = clock::now() + std::chrono::seconds(1);
    static unsigned seconds = 0;
    const auto t = clock::now();
    if (t < next) return;
    next = t + std::chrono::seconds(1);
    // Per frame over the last second: the game's recording, the main thread's
    // drawing, the GPU's own time, and waiting to present.
    struct Totals {
        uint64_t frames, record, rendered, render, gpu_ns, gpu_timed;
    };
    const avf::gx::RecorderStats& g = avf::gx::recorder_stats();
    const auto rd = [](const std::atomic<uint64_t>& v) { return v.load(std::memory_order_relaxed); };
    const Totals now{rd(g.frames), rd(g.record_ns), rd(g.rendered), rd(g.render_ns), rd(g.gpu_ns), rd(g.gpu_timed)};
    static Totals last = now;
    const auto per = [](uint64_t a, uint64_t b, uint64_t n) { return n ? double(a - b) / 1e6 / double(n) : 0.0; };
    const double record = per(now.record, last.record, now.frames - last.frames);
    const double draw = per(now.render, last.render, now.rendered - last.rendered);
    const double gpu_ms = per(now.gpu_ns, last.gpu_ns, now.gpu_timed - last.gpu_timed);
    const unsigned logic_fps = unsigned(now.rendered - last.rendered);  // the game's frames drawn in this second
    last = now;
    // Pictures between frames: how many were shown, and what the newest frame's matrices paired with.
    static uint64_t shown_last = 0;
    const uint64_t shown_now = g_pictures_shown.load(std::memory_order_relaxed);
    const unsigned shown_fps = unsigned(shown_now - shown_last);
    shown_last = shown_now;
    const uint64_t between_ns = renderer ? renderer->between_gpu_ns() : 0;
    const uint64_t between_timed = renderer ? renderer->between_timed() : 0;
    const uint64_t ns_before = std::exchange(between_ns_before, between_ns);
    const uint64_t timed_before = std::exchange(between_timed_before, between_timed);
    avf::interp::BetweenLoad::Second sample;
    sample.between = renderer && requested_picture_hz > 0 && between_ns >= ns_before && between_timed >= timed_before;
    sample.frames = logic_fps;
    sample.tick_hz = g_retrace_hz;
    sample.picture_hz = requested_picture_hz;
    sample.pictures = shown_fps;
    // The primary renderer's timestamps exclude synthesis for the pictures between frames.
    if (sample.between && logic_fps && gpu_ms > 0) sample.gpu_ms = gpu_ms + double(between_ns - ns_before) / 1e6 / logic_fps;
    if (sample.between && between_timed > timed_before) sample.picture_ms = double(between_ns - ns_before) / 1e6 / double(between_timed - timed_before);
    if (between_load.second(sample)) {
        if (between_load.off()) rt::log("GPU load: using the game's own frame rate for now");
        else rt::log("GPU load: showing one picture in %u at the requested display rate", between_load.share());
    }
    const bool between = renderer && avf::interp::between_frames();
    const avf::interp::Blender::Counts pairs = between ? renderer->pairing() : avf::interp::Blender::Counts{};
    double present_wait = 0.0;
    if (display) {
        const auto ps = display->take_present_stats();
        present_wait = ps.presents ? ps.wait_ms / ps.presents : 0.0;
    }
    // Sound: kept over the 5 s for the log.
    static qilin::host::AudioOut::Stats sound{};
    static uint64_t sound_pushes = 0;
    static double sound_sum = 0;
    double sound_now = 0;
    if (audio) {
        const auto a = audio->take_stats();
        sound_now = a.average_ms;
        sound_sum += a.average_ms * a.pushes, sound_pushes += a.pushes;
        sound.max_ms = std::max(sound.max_ms, a.max_ms);
        sound.empty += a.empty, sound.dropped += a.dropped, sound.dropped_ms += a.dropped_ms, sound.ratio = a.ratio;
    }
    if (menu && menu->frame_times_shown()) {
        char a[96], b[96];
        std::snprintf(a, sizeof a, "game %.1f ms  draw %.1f ms  GPU %.1f ms", record, draw, gpu_ms);
        std::snprintf(b, sizeof b, "present wait %.1f ms  sound %.0f ms queued", present_wait, sound_now);
        char c[128];
        if (between)
            std::snprintf(c, sizeof c, "logic %u fps  shown %u fps  matrices: %u of %u paired, %u alone, %u jumped; %u cuts", logic_fps,
                          shown_fps, pairs.paired, pairs.loads, pairs.alone, pairs.jumped, pairs.cuts);
        else
            std::snprintf(c, sizeof c, "logic %u fps  shown %u fps", logic_fps, shown_fps);
        std::vector<std::string> lines{a, b, c};
        if (const auto l = avf::what_limits(logic_fps, g_retrace_hz, gpu_ms, record, draw); l != avf::Limit::none)
            lines.emplace_back(avf::limit_text(l));
        menu->set_frame_details(std::move(lines));
    }
    static unsigned logic_sum = 0, shown_sum = 0;
    logic_sum += logic_fps, shown_sum += shown_fps;
    if (++seconds % 5) return;
    const auto ft = display ? display->frame_times().summary() : qilin::host::FrameTimes::Summary{};
    if (ft.frames)
        rt::log("  frame times (last %.0f s): %.1f fps (%.2f ms), 1%% low %.1f fps, 0.1%% low %.1f fps, worst %.1f ms; waiting to present %.2f ms a frame",
                ft.average_ms * double(ft.frames) / 1000.0, ft.fps, ft.average_ms, ft.low1_fps, ft.low01_fps, ft.worst_ms, present_wait);
    if (between)
        rt::log("  pictures between frames: logic %.1f fps, shown %.1f fps; the newest frame's matrices: %u of %u paired, %u alone, %u jumped; "
                "%u views, %u cuts; %.2f ms of GPU a picture",
                logic_sum / 5.0, shown_sum / 5.0, pairs.paired, pairs.loads, pairs.alone, pairs.jumped, pairs.views, pairs.cuts,
                renderer->between_gpu_ms());
    logic_sum = shown_sum = 0;
    if (g_vbl.slack_count) {
        rt::log("  vblank steering: presented %.2f ms before the vblank on average (target %.2f), %llu just missed; game clock %+.3f%%",
                g_vbl.slack_sum / double(g_vbl.slack_count) / 1e6, g_vbl.target / 1e6, static_cast<unsigned long long>(g_vbl.late),
                g_vbl.delta * 100.0);
        g_vbl.slack_sum = 0, g_vbl.slack_count = 0, g_vbl.late = 0;
    }
    // (Said whenever the device ran dry, pushes or not: a game stalled for the whole 5 s too.)
    if (audio && (sound_pushes || sound.empty || sound.dropped)) {
        const double queued = sound_pushes ? sound_sum / double(sound_pushes) : 0.0;
        rt::log("  sound: %.1f ms queued on average (aiming for %.0f), %.1f at most, then the device's %.1f ms: about %.0f ms behind the game; "
                "played at %.4fx; ran dry %u times, dropped %.0f ms in %u times%s",
                queued, audio->target_ms(), sound.max_ms, audio->device_period_ms(), queued + audio->device_period_ms(), sound.ratio,
                sound.empty, sound.dropped_ms, sound.dropped, sound.empty ? " (ran dry: a gap heard each time; a larger [sound] latency avoids them)" : "");
        sound = {}, sound_sum = 0, sound_pushes = 0;
    }
}

#if defined(QILIN_IOS)
static std::filesystem::path g_ios_log;  // <exe>.log, where ios::start put stderr (empty: kept on stderr)
#endif
#if defined(QILIN_IOS) || defined(QILIN_ANDROID)
static int run(int argc, char** argv) {  // (main is at the end: iOS's disc from Documents, both on a big stack)
#else
int main(int argc, char** argv) {
#endif
    namespace rt = qilin::rt;
    // The build (rt::build: the game, its version and the platform), first in the log and on a
    // command-line error, and named in a fatal error's or a crash's report from here on (which may be
    // sent on its own, or be all that is left of a log past its 64 MiB).
    name_program();
    const std::string exe = avf::game().exe, title = avf::game().title;
    rt::set_build(("AV-Flipper QilinRecomp " AVF_VERSION ": " + title).c_str());
    avf::set_command_line(argc, argv);  // for the game's reset
    avf::start_profiler();              // AVF_PROFILE, for development
#if defined(_WIN32)
    // Windows' timers tick every 15.6 ms unless a program asks for finer: then a
    // sleep to a retrace could end a whole frame late. Ended with the process.
    timeBeginPeriod(1);
#endif
    avf::tune_process();  // Windows 11: no throttling when the window is hidden or covered
    qilin::host::raise_through_desktop();  // (Linux: where the player has no right to one)
    // The main loop presents frames: ahead of shader compiles and cache saves.
    avf::set_this_thread_priority(avf::Priority::high);
    bool headless = false, offscreen = false;
    const auto scale_override = rt::env_integer<int>("AVF_SCALE");
    const char* folder = nullptr;
    // --bench-record <file.dff> [times]: time the recorder on a captured frame (gpu.hpp).
    const char* bench_dff = nullptr;
    unsigned bench_times = 200;
    if (argc >= 3 && std::strcmp(argv[1], "--bench-record") == 0) {
        bench_dff = argv[2];
        if (argc >= 4) {
            const auto times = rt::parse_integer<int>(argv[3]);
            if (!times) {
                std::fprintf(stderr, "%s\n--bench-record: invalid count: %s\n", rt::build(), argv[3]);
                return 2;
            }
            bench_times = static_cast<unsigned>(std::max(1, *times));
        }
        folder = argv[2];
        argc = 1;  // nothing else to read
    }
    // --render-dff <file.dff> <out.ppm> [loops]: draw a captured frame with our renderer (below).
    const char* render_dff = nullptr;
    const char* render_out = nullptr;
    unsigned render_loops = 1;
    if (argc >= 4 && std::strcmp(argv[1], "--render-dff") == 0) {
        render_dff = argv[2], render_out = argv[3];
        if (argc >= 5) {
            const auto loops = rt::parse_integer<int>(argv[4]);
            if (!loops) {
                std::fprintf(stderr, "%s\n--render-dff: invalid count: %s\n", rt::build(), argv[4]);
                return 2;
            }
            render_loops = static_cast<unsigned>(std::max(1, *loops));
        }
        folder = argv[2];
        argc = 1;
    }
    const std::string usage =
        "usage: " + exe + " [--headless | --offscreen] <the disc: an image (.iso, .gcm, .ciso, .gcz, .wia, .rvz) or an extracted folder (sys/, files/)>\n"
        "       " + exe + " --bench-record <file.dff> [times] | --render-dff <file.dff> <out.ppm> [loops]\n"
        "       " + exe + " --help | --version\n";
    // What is wrong with the command line, said before the usage (empty: only the usage).
    std::string usage_error;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--headless") headless = true;
        else if (arg == "--offscreen") offscreen = true;
        else if (arg == "--help" || arg == "-h") {
            // (Asked for: on stdout, and not an error. Before, --help was taken for the disc's name.)
            std::printf("%s\n%s", rt::build(), usage.c_str());
            return 0;
        } else if (arg == "--version") {
            std::printf("%s\n", rt::build());
            return 0;
        } else if (std::error_code exists_ec; arg.size() > 1 && arg[0] == '-' && !std::filesystem::exists(qilin::native_path(arg), exists_ec)) {
            // An option this program hasn't (a typing mistake, an emulator's): said as such, rather than
            // looked for as a disc image called "--fullscreen". (A file that is called so is still taken.)
            usage_error = arg == "--bench-record" || arg == "--render-dff" ? std::string(arg) + " needs its file names"
                                                                           : "unknown option " + std::string(arg);
            folder = nullptr;
            break;
        } else if (!folder) folder = argv[i];
        else {
            usage_error = "one disc at a time: " + std::string(folder) + " and " + std::string(arg) + " were both given";
            folder = nullptr;
            break;
        }
    }
    if (usage_error.empty() && headless && offscreen) usage_error = "--headless and --offscreen are one or the other";
    if (!folder || !usage_error.empty()) {
        std::fprintf(stderr, "%s\n", rt::build());
        if (!usage_error.empty()) std::fprintf(stderr, "%s: %s\n", exe.c_str(), usage_error.c_str());
        std::fprintf(stderr, "%s", usage.c_str());
        return 2;
    }
#if !defined(QILIN_IOS)
    // One copy of the game to a data folder (paths.hpp), taken before the log is turned over. A
    // copy started again by the game's reset (restart.cpp) waits for the old one to let go.
    // (Side-by-side test runs give each its own folder: AVF_SAVE_DIR.)
    if (!bench_dff && !render_dff && !qilin::host::lock_user_folder(3000)) {
        const std::string text = title + " is already running with the data folder " + qilin::utf8_path(qilin::host::user_folder()) +
                                 ". Close it first: two copies would overwrite each other's saves and settings.";
        std::fprintf(stderr, "%s\n%s: %s\n", rt::build(), exe.c_str(), text.c_str());
        if (!headless && !offscreen) {
            avf::choose_menu_language(0);  // (the system's: the settings are the other copy's)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, title.c_str(), avf::text::say(text).c_str(), nullptr);
        }
        return 3;
    }
    avf::g_before_restart = [] { qilin::host::unlock_user_folder(); };
#endif
    // The log, beside the settings: <exe>.log for this run, <exe>.old.log
    // the run before. On Windows the console closes with the game, so after
    // a crash the file is what's left to read (or send).
    rt::install_crash_handler();
    rt::set_thread_role("the main thread (the window, drawing, presenting)");
    // The host layer's fatal errors (Vulkan, SDL, the sound device) go through rt::fatal: into the log too.
    qilin::host::set_fatal_handler([](const char* message) { rt::fatal(nullptr, "%s", message); });
    qilin::host::set_log_handler([](const char* line) { rt::log("%s", line); });
#if defined(QILIN_IOS)
    // stderr is the log already (ios::start: <exe>.log in the data folder).
    static const std::string ios_log = qilin::utf8_path(g_ios_log);
    if (!ios_log.empty()) rt::set_log_path(ios_log.c_str());
#else
    if (!bench_dff && !render_dff) {  // (a benchmark or a replay leaves the game's log alone)
        const std::filesystem::path dir = qilin::host::user_folder(), log = dir / (exe + ".log"), old_log = dir / (exe + ".old.log");
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        // The run before's log is kept even when that run is still ending: a reset (restart.cpp)
        // starts this copy before the old one has closed its log, and a rename then fails while it
        // is open (SHARING_VIOLATION), so the "w" below emptied the old run's log, the reset's
        // reason with it. rename_file waits up to a second for it to be let go.
        qilin::rt::rename_file(log, old_log, ec);
        // Held longer than that (a log viewer, a virus scanner), the old log is added to rather than
        // emptied: it may be the crash report the player is about to send. (Not a large one.)
        std::error_code size_ec;
        const bool append = ec && std::filesystem::file_size(log, size_ec) < (uint64_t{32} << 20) && !size_ec;
        static const std::string log_path = qilin::utf8_path(log);
        errno = 0;
        if (std::FILE* f = qilin::rt::open_file(log, append ? "a" : "w")) {
            rt::set_log_file(f);  // open until the process ends
            rt::set_log_path(log_path.c_str());
            if (append)
                std::fprintf(f, "\n---- the run before's log (above) couldn't be kept as %s.old.log (held by another program); "
                             "this run's follows\n\n", exe.c_str());
        } else {
            const int error = errno ? errno : EIO;
            std::fprintf(stderr, "%s: the log %s can't be written (%s): only here\n", exe.c_str(), log_path.c_str(),
                         std::generic_category().message(error).c_str());
        }
    }
#endif
    rt::log("%s", rt::build());  // (the build, first in the log)
    // AVF_SCALE overrides the render resolution (1 to 8): a value that isn't one was used without
    // a word (ignored, or clamped), and the picture wasn't what was asked for.
    // (One that isn't a number at all is said by env_integer.)
    if (const char* text = std::getenv("AVF_SCALE"); text && scale_override && (*scale_override < 1 || *scale_override > 8))
        rt::log("AVF_SCALE=%s isn't a render resolution from 1 to 8: %s", text, *scale_override < 1 ? "1 is used" : "8 is used");
    rt::init({std::span(qilin::gen::kFunctions, qilin::gen::kFunctionCount),
              std::span(qilin::gen::kReplaced, qilin::gen::kReplacedCount),
              std::span(qilin::gen::kWrapped, qilin::gen::kWrappedCount)});
    // AVF_SPEED=n: the game's clock at n times the host's, for scripted test runs (os.hpp); never with a window or sound.
    if (const auto speed = rt::env_finite_real("AVF_SPEED"); speed && (headless || offscreen) && !std::getenv("AVF_AUDIO"))
        avf::set_clock_speed(*speed);
    avf::init_hardware();
    // A recording replayed with no disc is read with this game's places (its matrix tags name
    // them); with the disc, the build is chosen by its main.dol (load_game).
    if (bench_dff || render_dff) {
        std::string report, problem;
        const qilin::Build* b = qilin::added_region(report, problem);
        if (b || (b = qilin::region_for(avf::game().disc_id, 0)) != nullptr) qilin::set_running_build(*b);
    }
    if (bench_dff) {  // then out at once: the GPU thread is waiting, and exit's destructors would wait for it
        const int code = avf::bench_recording(bench_dff, bench_times);
        qilin::rt::flush_log();
        std::fflush(nullptr);
        std::_Exit(code);
    }
    if (render_dff) {
        // The read back's size: the largest frame buffer a GameCube has (640x528, PAL's), so any
        // picture fits at its own size.
        constexpr uint32_t kReadW = 640, kReadH = 528;
        // A frame captured with AVF_DFF, replayed through the recorder and drawn by the
        // renderer with no game running: our picture of the very commands Dolphin's FIFO player
        // draws from the same file (tools/check/picture_check.py compares the two), starting as
        // the player starts and looping as it loops (replay_dff).
        qilin::host::Display::Options o;
        o.title = avf::game().window_title;
        o.headless = true;
        o.width = kReadW, o.height = kReadH;
        o.picture.scaling = qilin::host::Scaling::integer;  // a pixel for a pixel
        o.picture.smooth = false;
        qilin::host::Display display(o);
        unsigned scale = 1;
        if (scale_override) scale = static_cast<unsigned>(std::clamp(*scale_override, 1, 8));
        avf::Renderer renderer(display.gpu(), scale, 1);
        renderer.set_true_color(std::getenv("AVF_TRUE_COLOR") != nullptr);  // (the console's 18 bits unless asked)
        // Shown at its own size, a pixel for a pixel (the game's frame buffer, in the middle of the
        // read back), and written so: Dolphin dumps the same pixels at its raw resolution, and the
        // two compare without either being resampled.
        uint32_t shown_w = 0, shown_h = 0;
        avf::replay_dff(render_dff, render_loops, [&](avf::gx::Frame& f) {
            f.captured = true;  // (AVF_PROBE follows a pixel through a replayed frame too)
            renderer.render(f);
            for (const auto& c : f.copies)
                if (const qilin::host::Image* x = c.to_xfb ? renderer.xfb(c.dest) : nullptr) {
                    shown_w = x->width / scale, shown_h = x->height / scale;
                    display.present_image(x->image, x->view, x->width, x->height, float(shown_w) / float(shown_h), shown_h);
                }
        });
        if (!shown_w) rt::fatal(nullptr, "--render-dff: %s has no copy to the screen", render_dff);
        // The GPU's own time a frame, of those whose times have come back (a benchmark: [loops]).
        if (const uint64_t timed = avf::gx::recorder_stats().gpu_timed.load(std::memory_order_relaxed))
            rt::log("--render-dff: the GPU's own time %.3f ms a frame (%llu frames timed)",
                    double(avf::gx::recorder_stats().gpu_ns.load(std::memory_order_relaxed)) / 1e6 / double(timed),
                    static_cast<unsigned long long>(timed));
        if (shown_w > kReadW || shown_h > kReadH)
            rt::fatal(nullptr, "--render-dff: a %ux%u picture doesn't fit the %ux%u read back", shown_w, shown_h, kReadW, kReadH);
        const std::vector<uint8_t> px = display.read_back();
        if (!rt::write_ppm(qilin::native_path(render_out), px, kReadW, kReadH, shown_w, shown_h))
            rt::fatal(nullptr, "--render-dff: %s can't be written", render_out);
        qilin::rt::flush_log();
        std::fflush(nullptr);
        std::_Exit(0);
    }
    // A save restore chosen in the menu, done before anything reads the card. One that can't be done
    // stopped the game with it (and every start after, when its request couldn't be set aside
    // either): the saves on the card are untouched by a failed restore, so the game plays on with
    // them, and says so on screen with the settings' notes (below).
    std::string restore_error;
    std::vector<std::string> start_notes;
    if (!avf::apply_save_restore(qilin::host::user_folder(), restore_error)) {
        rt::log("save recovery: %s: the saves stay as they were", restore_error.c_str());
        start_notes.push_back("The save chosen to restore couldn't be restored (" + restore_error + "): the saves are as they were.");
    }
    const std::filesystem::path data = qilin::host::user_folder();
    std::vector<std::string> settings_problems = std::move(start_notes);  // (the settings file's lines that didn't read: said on screen once the menu is there)
    avf::Settings settings = avf::load_settings(data, &settings_problems);
    std::unique_ptr<qilin::host::Display> display;
    if (!headless) avf::choose_menu_language(settings.menu_language);
    {
        int percent = -1;
        const SDL_PowerState power = SDL_GetPowerInfo(nullptr, &percent);
        rt::log("computer: %s, %d threads, %d MB of memory%s", rt::platform(), SDL_GetNumLogicalCPUCores(), SDL_GetSystemRAM(),
                power == SDL_POWERSTATE_ON_BATTERY ? ", on battery" : "");
        avf::log_settings(settings);
    }
    // A start that never shows the game's first picture leaves <exe>.starting in the data folder. The
    // start after one leaves other programs' Vulkan overlays out of the game, as QILIN_VULKAN_LAYERS=off
    // always does (=on: never): an implicit layer that misbehaves (an overlay, a recorder) can stop the
    // game as it starts, or keep its window black, with nothing said.
    std::string layers_note;
    if (!headless && !offscreen) {
        const char* asked = std::getenv("QILIN_VULKAN_LAYERS");
        if (asked && std::strcmp(asked, "on") != 0 && std::strcmp(asked, "off") != 0) rt::fatal(nullptr, "QILIN_VULKAN_LAYERS is on or off, not \"%s\"", asked);
        const std::filesystem::path mark = data / (exe + ".starting");
        std::error_code ec;
        if (asked && std::strcmp(asked, "off") == 0) {
            qilin::host::Gpu::leave_out_overlays();
            layers_note = "QILIN_VULKAN_LAYERS=off";
        } else if (!asked && std::filesystem::exists(mark, ec)) {
            qilin::host::Gpu::leave_out_overlays();
            layers_note = "the last start didn't get as far as the game's first picture";
            settings_problems.push_back("The last start didn't get as far as the game's first picture, so this one leaves other programs' overlays "
                                        "(Steam's, OBS's, RivaTuner's...) out of the game. If this start works, one of those was the cause.");
        }
        if (std::FILE* f = qilin::rt::open_file(mark, "w")) {
            std::fputs("The game started and hasn't shown its first picture yet (or it never did: then the next start leaves other programs' "
                       "Vulkan overlays out of the game). It deletes this file at its first picture.\n", f);
            std::fclose(f);
            g_starting_file = mark;
        }
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)  // (these show every end already)
        // A crash, or a fatal error once the game runs, in a box of the system's where nobody would see it otherwise.
        rt::tell_stops(avf::game().title, avf::text::say("The game had to stop. What was saved before is safe. The log in the data folder has the "
                                                         "details; please send it with a report.").c_str());
#endif
    }
    // For a report of a start that goes wrong: the GPU's driver, and what layers Vulkan loads with the game.
    const auto log_driver = [&] {
        const qilin::host::Gpu& gpu = display->gpu();
        rt::log("graphics driver: %s", gpu.driver.c_str());
        std::string offered;
        for (const std::string& layer : gpu.layers) offered += (offered.empty() ? "" : "; ") + layer;
        rt::log("Vulkan layers the loader offers (another program's implicit ones load into the game unasked): %s", offered.empty() ? "none" : offered.c_str());
        for (const char* variable : {"VK_INSTANCE_LAYERS", "VK_LOADER_LAYERS_ENABLE", "VK_LOADER_LAYERS_DISABLE"})
            if (const char* value = std::getenv(variable); value && *value) rt::log("Vulkan: %s=%s", variable, value);
        if (qilin::host::Gpu::overlays_left_out())
            rt::log("Vulkan: other programs' overlay layers (Steam's, OBS's, RivaTuner's...) are left out of this run: %s", layers_note.c_str());
    };
    avf::enhance::set_draw_distance(settings.draw_distance);
    // What the system's sound mixer and the like call the game (before SDL starts its video or sound).
    SDL_SetHint(SDL_HINT_APP_NAME, avf::game().window_title);
    // The picture's shape (enhance.hpp: the cameras' aspect widened); 4:3 by default.
    float aspect = 4.0f / 3.0f;
    std::unique_ptr<avf::Renderer::WindowCache> window_cache;
    std::unique_ptr<avf::Renderer> renderer;
    std::unique_ptr<avf::Menu> menu;
    constexpr int kOffscreenW = 1280, kOffscreenH = 960;
    // The window and the menu, at the start and after a lost device (`again`). A window shows
    // "Starting..." from here on.
    const auto open_window = [&](bool again) {
        qilin::host::Gpu::prefer(settings.gpu);
        qilin::host::Display::Options o;
        o.title = avf::game().window_title;
        o.headless = offscreen;
        if (!offscreen) o.controller_history = data / "controller-paths";
        if (!offscreen && settings.window_w && settings.window_h) o.width = settings.window_w, o.height = settings.window_h;  // as last left
        if (offscreen) o.width = kOffscreenW, o.height = kOffscreenH;  // what AVF_DUMP saves: the picture as shown (4:3, the game's frame filling it), 960 lines
        o.x = settings.window_x == avf::kWindowCentered ? o.kCentered : settings.window_x;
        o.y = settings.window_y == avf::kWindowCentered ? o.kCentered : settings.window_y;
        o.maximized = settings.window_maximized;
        o.fullscreen = settings.fullscreen;
        o.monitor = settings.monitor;
        o.picture = avf::picture_of(settings);
        rt::log("starting Vulkan (%s)", offscreen ? "offscreen" : "windowed output");
        display = std::make_unique<qilin::host::Display>(o);
        if (!again) log_driver();
        if (!display->mode_note().empty()) rt::log("%s", display->mode_note().c_str());
        if (auto* w = static_cast<SDL_Window*>(display->sdl_window())) {
            if (const char* backend = SDL_GetCurrentVideoDriver()) rt::log("SDL video driver: %s", backend);
            if (const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(w)))
                rt::log("display: %dx%d at %.2f Hz%s", m->w, m->h, double(m->refresh_rate), settings.variable_refresh ? " (variable refresh)" : "");
            window_cache = avf::Renderer::load_window_cache(display->gpu());
            display->set_pipeline_cache(window_cache->handle);
            menu = std::make_unique<avf::Menu>(*display, settings, data, window_cache->handle);
            if (menu->ok()) {
                menu->set_starting(!again);
                menu->tick();
                display->present_again();  // Give the window a picture before the disc is opened, and the renderer and audio start.
            }
        }
    };
    // With a window, it comes before the disc: the drive the image is on may be asleep, and for the
    // seconds it takes to wake there was nothing to see, as if the program hadn't started. (The rest
    // of the drawing waits for main.dol, which chooses the build.)
    if (!headless && !offscreen) {
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)  // (these show every fatal error already)
        // A window that closed again without a word would be worse than none: what is wrong with the disc is said in a box.
        const auto show = [](const char* message) {
            start_over();  // (the disc's fault, not the drawing's)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, avf::game().title, avf::text::say(message).c_str(), nullptr);
        };
#endif
        open_window(false);
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
        rt::on_fatal(show);
#endif
        const auto began = std::chrono::steady_clock::now();
        avf::load_game(folder, [&] {
            if (!display->poll()) {
                rt::log("window closed while the disc was being opened");
                start_over();
                qilin::rt::flush_log();
                std::fflush(nullptr);
                std::_Exit(0);  // (the thread that opens it may be waiting for its drive)
            }
#if defined(QILIN_IOS) || defined(QILIN_ANDROID)
            if (display->in_background()) {  // (the system allows no drawing there)
                SDL_Delay(50);
                return;
            }
#endif
            if (menu && menu->ok()) {
                if (const int percent = avf::unpacking_percent(); percent >= 0)
                    menu->notify(avf::text::filled("Unpacking the disc image, this once: {0}%", {std::to_string(percent)}), 500);
                else if (std::chrono::steady_clock::now() - began > std::chrono::seconds(2))
                    menu->notify("Opening the disc image. A drive that was asleep takes a while.", 500);
                menu->tick();
                display->present_again();
            }
            SDL_Delay(10);
        });
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
        rt::on_fatal(nullptr);
        avf::on_dvd_lost(show);
#endif
    } else {
        avf::load_game(folder);
    }
    // The natives, at the places of the build main.dol has chosen (load_game; build.hpp).
    rt::provide(avf::os_replacements());
    rt::provide(avf::dvd_replacements());
    rt::provide(avf::vi_replacements());
    rt::provide(avf::thread_replacements());
    rt::provide(avf::pad_replacements());
    avf::g_card_off_thread = true;
    rt::provide(avf::card_replacements());
    rt::provide(avf::exi_replacements());
    rt::provide(avf::ar_replacements());
    rt::provide(avf::rel_replacements());  // the disc's modules, wherever the game links them
    rt::provide(avf::enhance::replacements());  // the cameras' aspect (a wider picture)
    rt::provide(avf::mtxtag::replacements());   // tagged matrix loads (pictures between frames)
    rt::provide(avf::music_ring::replacements());  // the streamed music, right again after a gap
    if (avf::game().hooks) {  // the game's own (game.hpp)
        rt::provide(avf::game().hooks());  // (those of another region's build whose places were found)
        if (!avf::build::hand_described()) rt::log("%s: its own code isn't described: no wider picture, and no motion control", std::string(avf::build::current().disc_id).c_str());
    }
    if (avf::build::current().triforce()) {  // an arcade game: its cabinet's memories, controls and card reader
        rt::provide(avf::triforce_replacements());
        // (Another revision, which the project hasn't tried, keeps its cabinet's memories apart from the known one's.)
        const qilin::Build& running = avf::build::current();
        const std::filesystem::path cabinet = running.like.empty() ? data : data / (std::string(running.disc_id) + "-" + std::string(running.sha256.substr(0, 8)));
        std::error_code cabinet_error;
        std::filesystem::create_directories(cabinet, cabinet_error);  // (a folder that can't be made is said as its files are opened)
        avf::triforce::start(cabinet);
        avf::triforce::set_input_source(avf::cabinet_inputs);
        avf::g_before_exit = [] {
            qilin::host::g_force_guard.end();
            if (!avf::triforce::flush()) rt::log("the cabinet's memories couldn't all be written to the data folder");
        };
        rt::on_end([] { qilin::host::g_force_guard.end(); });
    }
    // Settings still waiting to be written are, also where the program ends in the middle of play.
    avf::g_before_exit_files = [] { (void)qilin::host::file_writes().wait(std::chrono::seconds(10)); };
    avf::build::check_described();

    // No settings yet: the game in the computer's own language, if this disc has it.
    if (settings.first_start && !headless && !offscreen) {
        const qilin::Build& disc = avf::build::current();
        const int own = qilin::host::players_language({"en", "de", "fr", "es", "it", "nl"}, [&](unsigned code) { return disc.offers_language(code); });
        if (own >= 0 && unsigned(own) != settings.language) {
            settings.language = unsigned(own);
            avf::save_settings(data, settings);
            rt::log("settings: the first start, in this computer's language (%d)", own);
        }
    }
    // SRAM's language and sound mode; progressive scan always on an NTSC build (its flag on, a component
    // cable in: vi.cpp takes the yes), the saved 50 or 60 Hz on a PAL one.
    avf::set_console(settings.language, settings.sound != 0, true, settings.eu_rgb60);
    avf::g_disc_speed.store(settings.disc_speed, std::memory_order_relaxed);
    // Texture packs (texture.hpp): textures/load and textures/dump in the data folder, as the settings
    // say; told again only when they change or `again` (the menu's Reload): telling reads the load folder again.
    auto apply_texture_packs = [&, told = -1](bool again = false) mutable {
        const int now = (settings.texture_load ? 1 : 0) | (settings.texture_dump ? 2 : 0);
        if (!renderer || (now == told && !again)) return;
        told = now;
        avf::gx::set_texture_packs(settings.texture_load ? data / "textures" / "load" : std::filesystem::path{},
                                     settings.texture_dump ? data / "textures" / "dump" : std::filesystem::path{});
    };
    unsigned renderer_scale = 1;
    // What was compiled since the last save, kept for next time (before_exit, from any thread).
    static std::atomic<avf::Renderer*> pipelines_of{nullptr};
    // The window (if it isn't there yet), the device and what draws with it: at the start, and again after the device was
    // lost (below), when `again`.
    const auto start_drawing = [&](bool again) {
        if (!display) open_window(again);
        // The render resolution: auto is the smallest whole multiple whose 480 picture lines fill the
        // window as it is now (full screen: the screen). The renderer keeps it for the run.
        int window_w = 0, window_h = 0;
        if (auto* w = static_cast<SDL_Window*>(display->sdl_window())) SDL_GetWindowSizeInPixels(w, &window_w, &window_h);
        else window_w = kOffscreenW, window_h = kOffscreenH;  // offscreen: its picture's (2x for 960 lines, not the 3x of no size)
        unsigned scale = avf::render_scale(settings, window_h, window_w,
                                           avf::aspect_ratio(settings, window_h > 0 ? float(window_w) / float(window_h) : 4.0f / 3.0f));
        if (settings.scale == 0) rt::log("render resolution auto: %ux for a window %d pixels high", scale, window_h);
        if (avf::enhance::aspect_supported()) {
            aspect = avf::aspect_ratio(settings, window_h > 0 ? float(window_w) / float(window_h) : 4.0f / 3.0f);
            avf::enhance::set_aspect(aspect, settings.hud);
        }
        {  // the HUD moved in from the screen's edges (a custom placement)
            float across = 0, down = 0;
            avf::hud_insets(settings, across, down);
            avf::hud::set_insets(across, down);
        }
        if (avf::enhance::frame_rate_supported()) avf::enhance::set_frame_rate(settings.frame_rate, 0);
        else rt::log("frame rate: the game's own (pictures between frames aren't in this build)");
        if (scale_override) scale = static_cast<unsigned>(std::clamp(*scale_override, 1, 8));
        rt::log("initialising the renderer on %s", display->device_name().c_str());
        renderer = std::make_unique<avf::Renderer>(display->gpu(), scale, settings.anisotropy, settings.msaa,
                                                   std::move(window_cache));
        pipelines_of = renderer.get();
        display->set_pipeline_cache(renderer->pipeline_cache());  // (the window's own pipelines kept with the game's)
        if (offscreen && std::getenv("AVF_MENU")) {
            menu = std::make_unique<avf::Menu>(*display, settings, data, renderer->pipeline_cache());
            if (!menu->ok()) menu.reset();
        }
        if (!again) {
            static void (*before)() = nullptr;  // (an arcade game's, set above)
            before = avf::g_before_exit;
            avf::g_before_exit = [] {
                if (before) before();
                if (avf::Renderer* r = pipelines_of) r->save_now();
            };
        }
        avf::gx::set_rendering(true);
        scale = renderer->scale();  // (lower than asked where the GPU can't make an EFB that large)
        rt::log("drawing with %s, the EFB at %ux%s%s", display->device_name().c_str(), scale,
                display->gpu().dynamic_blend ? "; blend state set per draw (no pipeline to build for a new one)" : "",
                display->gpu().present_wait ? "; waits for each frame to reach the screen" : "");
        renderer_scale = scale;
        if (menu) {
            menu->set_running_scale(scale);
            // Another region's or revision's release, described by its likeness (region.hpp): said at the start.
            std::string report, problem, untried;
            if (const qilin::Build* b = again ? nullptr : qilin::added_region(report, problem)) {
                using Then = qilin::Unfound::Then;
                const auto lacks = [&](Then then) { return std::any_of(b->unfound.begin(), b->unfound.end(), [&](const qilin::Unfound& u) { return u.then == then; }); };
                untried = "This release isn't officially supported: the game may show errors, or stop.";
                if (lacks(Then::before_save)) untried += "\nParts of the memory card's code weren't found in it: the game can't save, and stops if it tries.";
                if (lacks(Then::stops)) untried += "\nSome of its library code wasn't found: the game stops if it needs that. The log names what is missing.";
                menu->notify(untried, 20'000);
            }
            std::vector<std::string> also = settings_problems;
            if (!again && display->gpu().properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU)
                also.push_back("The processor draws the game, slowly: the graphics card's Vulkan 1.3 driver is missing. Install the driver from the card's maker.");
            if (!also.empty()) {
                std::string text = untried;
                for (const std::string& line : also) text += (text.empty() ? "" : "\n") + line;
                menu->notify(text);
            }
        }
        if (!again) apply_texture_packs();
    };
    avf::Renderer::known_states(avf::games::blend_states(avf::game().exe));
    if (!headless) start_drawing(false);
    std::unique_ptr<qilin::host::AudioOut> audio;
    // (AVF_AUDIO=1: sound without a window too, to test its queue; SDL_AUDIO_DRIVER=dummy plays to nowhere.)
    if ((!headless && !offscreen) || std::getenv("AVF_AUDIO")) {
        // (With no window nothing reads SDL's events, so SDL mustn't turn Ctrl+C or a kill into one.)
        if (headless) SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
        qilin::host::AudioOut::Options ao;
        ao.device = settings.sound_device, ao.output = settings.sound_output, ao.latency_ms = settings.sound_latency_ms;
        ao.exclusive = settings.sound_exclusive;
        rt::log("opening the sound device");
        audio = std::make_unique<qilin::host::AudioOut>(ao);
        rt::log("sound: %s, %s; %.0f ms queued ahead of a %.1f ms device period%s", audio->device_name().c_str(),
                audio->surround() ? "5.1 decoded from Dolby Surround" : "stereo", audio->target_ms(), audio->device_period_ms(),
                audio->latency_raised() ? " (the latency asked for is less than this device can be kept fed with: raised)" : "");
        avf::set_audio_sink([](const int16_t* lr, size_t frames, unsigned rate, void* out) {
            static_cast<qilin::host::AudioOut*>(out)->push(lr, frames, rate);
        }, audio.get());
    }
    // The host's other ways of asking the program to end (g_host_quit): from now, the main loop takes them.
#if defined(_WIN32)
    SetConsoleCtrlHandler(on_console_event, TRUE);
    // Signing out and shutting down come to a program with windows as a message instead.
    if (!headless) qilin::host::watch_session_end([] { g_host_quit_soon.store(true), g_host_quit.fetch_add(1); });
#elif !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
    // With a window SDL makes SIGINT and SIGTERM its quit event, the window's close; without one, here.
    if (headless || offscreen) catch_quit_signal(SIGINT), catch_quit_signal(SIGTERM);
    catch_quit_signal(SIGHUP);  // (the terminal it was started from closing)
#endif
    avf::run_on_host_thread([](void*) { avf::start_game(); }, nullptr);

    // Each port's controls, with each key's name looked up once (again when the menu changes them).
    avf::BoundControls bound[avf::kPlayers];
    uint32_t bound_for[avf::kPlayers] = {};  // the controller each is fitted to (fit_controls), by its id
    std::vector<avf::BoundInput> bound_reset;  // the console's reset button
    std::vector<avf::BoundInput> bound_level;  // motion control's Set level
    std::vector<avf::BoundInput> bound_mute;   // the sound off and on
    bool mute_was_held = false;
    bool level_held[avf::kPlayers] = {};
    bool stick_wins[avf::kPlayers] = {};       // apply_motion's
    uint8_t pedals_held = 0;                   // apply_wheel's
    uint32_t force_packets = 0;                // the arcade board's exchanges when last looked at, and when they last went on
    uint64_t force_at = 0;
    // An arcade game's: its cabinet's controls instead (cabinet_pad.hpp), of the first player's
    // keyboard and controller, with where its keys' steering has got to and when that was.
    const bool arcade = avf::build::current().triforce();
    avf::CabinetControls cabinet;
    avf::CabinetRamp cabinet_ramp;
    std::chrono::steady_clock::time_point cabinet_sampled = std::chrono::steady_clock::now();
    const auto look_up_controls = [&] {
        if (arcade)
            cabinet = avf::cabinet_controls([&](const char* key) { return display && display->sdl_window() ? display->key_code(key) : -1; });
        // A wheel's button is looked up as a key is, connected or not (Display::joystick_code).
        const auto wheel_input = [&](const avf::Binding& b) {
            return avf::BoundInput{avf::Binding::kKey, 0, display && display->sdl_window() ? display->joystick_code(b.key, b.pad) : -1};
        };
        if (arcade)
            for (size_t i = 0; i < avf::kWheelButtonNames.size(); ++i)
                for (const avf::Binding& b : settings.wheel.buttons[i]) cabinet.controls[avf::kCabPaddleLeft + i].push_back(wheel_input(b));
        const auto look_up_shared = [&](const std::vector<avf::Binding>& from, const char* name, std::vector<avf::BoundInput>& to) {
            to.clear();
            for (const avf::Binding& b : from) {
                if (b.kind == avf::Binding::kWheel) {
                    to.push_back(wheel_input(b));
                    continue;
                }
                int key = -1;
                if (b.kind == avf::Binding::kKey && display && display->sdl_window() && (key = display->key_code(b.key.c_str())) < 0) {
                    // (A key this keyboard layout or SDL version doesn't name: left out, not a reason to stop.)
                    rt::log("%s: [controls] %s = key:%s, but there's no key called '%s' here: left out", avf::settings_name().c_str(), name, b.key.c_str(), b.key.c_str());
                    continue;
                }
                to.push_back({b.kind, b.pad, key});
            }
        };
        look_up_shared(settings.reset, "reset", bound_reset);
        look_up_shared(settings.mute, "mute", bound_mute);
        look_up_shared(settings.motion_set_level, "motion_set_level", bound_level);
        for (unsigned p = 0; p < avf::kPlayers; ++p) {
            bound[p] = {};
            for (unsigned c = 0; c < avf::kControlCount; ++c)
                for (const avf::Binding& b : settings.players[p].controls[c]) {
                    int key = -1;
                    if (b.kind == avf::Binding::kKey && display && display->sdl_window() && (key = display->key_code(b.key.c_str())) < 0) {
                        rt::log("%s: [player%u] %s = key:%s, but there's no key called '%s' here: left out", avf::settings_name().c_str(), p + 1,
                                avf::control_name(static_cast<avf::Control>(c)), b.key.c_str(), b.key.c_str());
                        continue;
                    }
                    if (b.kind != avf::Binding::kPad) bound[p].has_keys = true;
                    if (b.kind == avf::Binding::kWheel) {
                        bound[p].controls[c].push_back(wheel_input(b));
                        continue;
                    }
                    bound[p].controls[c].push_back({b.kind, b.pad, key});
                }
            if (SDL_Gamepad* const g = bound_for[p] ? SDL_GetGamepadFromID(bound_for[p]) : nullptr) {
                // (An arcade stick for a console reports a stick at rest that isn't there.)
                avf::fit_controls(bound[p], {SDL_GetJoystickTypeForID(bound_for[p]) != SDL_JOYSTICK_TYPE_ARCADE_STICK && SDL_GamepadHasAxis(g, SDL_GAMEPAD_AXIS_LEFTX),
                                              SDL_GamepadHasAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) || SDL_GamepadHasAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER)});
            }
        }
    };
    look_up_controls();
    // AVF_INPUT, AVF_INPUT2 ... AVF_INPUT4: a script for each port (input_map.hpp).
    std::vector<avf::ScriptStep> scripts[avf::kPlayers];
    bool scripted[avf::kPlayers] = {};
    for (unsigned p = 0; p < avf::kPlayers; ++p) {
        const std::string variable = p ? "AVF_INPUT" + std::to_string(p + 1) : std::string("AVF_INPUT");
        const char* text = std::getenv(variable.c_str());
        std::string error;
        scripted[p] = text != nullptr;
        if (text && !avf::parse_input_script(text, scripts[p], error)) rt::fatal(nullptr, "%s: %s", variable.c_str(), error.c_str());
    }

    const auto dump = offscreen ? rt::environment_path("AVF_DUMP") : std::filesystem::path{};
    std::ofstream dump_index;
    if (!dump.empty()) {
        // (The error_code form: the throwing one ended the program with an uncaught exception, no
        // message, for a folder that can't be made: a read-only drive, a file of that name.)
        std::error_code dump_ec;
        std::filesystem::create_directories(dump, dump_ec);
        if (dump_ec)
            rt::fatal(nullptr, "AVF_DUMP: can't make the folder %s: %s", qilin::utf8_path(dump).c_str(), dump_ec.message().c_str());
        dump_index.open(dump / "frames.csv", std::ios::trunc);
        if (!dump_index) rt::fatal(nullptr, "AVF_DUMP: can't write %s", qilin::utf8_path(dump / "frames.csv").c_str());
        dump_index << "file,vi_retrace\n";
    }
    // The dumps' files are written beside the main loop, which a slow disk held for a third of a
    // second a picture (eight pictures wait at most, 5 MB each: past that the loop waits, by name).
    qilin::host::Later dump_writer(8);
    const uint64_t every = std::max<uint64_t>(1, rt::env_integer<uint64_t>("AVF_DUMP_EVERY").value_or(60));
    // Convert game seconds to frame indices without overflowing uint32_t.
    const uint64_t dump_count = rt::env_integer<uint64_t>("AVF_DUMP_COUNT").value_or(0);
    uint64_t dumped = 0;
    const double dump_seconds = rt::env_finite_real("AVF_DUMP_FROM").value_or(0.0);
    const uint32_t dump_from = static_cast<uint32_t>(std::clamp(dump_seconds * 60.0, 0.0, double(UINT32_MAX)));
    const uint32_t dump_w = 1280, dump_h = 960;  // the offscreen target's size (above)
    const uint32_t dump_burst = [] {  // AVF_DUMP_BURST=n: see the dump, at the end of the loop
        return static_cast<uint32_t>(std::clamp(rt::env_integer<int>("AVF_DUMP_BURST").value_or(1), 1, 16));
    }();
    // Pictures between frames (interp.hpp): when the newest frame came, what VI shows, and the
    // clock for presents that nothing else paces. AVF_PRESENT_HZ stands in for a display's
    // refresh where there is none (--offscreen), for tests.
    const double present_hz_override = [] {
        const auto hz = rt::env_finite_real("AVF_PRESENT_HZ");
        return hz ? std::clamp(*hz, 1.0, 1000.0) : 0.0;
    }();
    const auto clock_ns = [] {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    };
    uint64_t arrived_ns = 0, next_present_ns = 0;
    uint64_t waiting_since = 0;                        // when the waiting frame was taken
    qilin::host::SeenAt seen_at;                       // the vblank each picture between takes
    uint32_t vi_xfb = 0, vi_h = 0;
    bool was_between = false, was_unlimited = false;
    double shown_phase = 1.0;
    uint8_t trigger_clicks[avf::kPlayers] = {};
    avf::LetGo let_go;  // after the menu: what is held then isn't the game's
    bool reset_hangs = false;
    uint64_t sequence = 0, shown = 0;
    // The wait for a frame to draw ends at VI's next retrace too, which is then shown at once: a
    // retrace while the main thread waited showed its picture only when a frame came or the wait
    // ran out (4 ms, or the input's time before the next retrace), as Punch-Out!! Wii
    // QilinRecomp's did before the same change.
    static const uint64_t* vi_seen = nullptr;
    vi_seen = &sequence;
    const auto vi_ahead = +[] { return avf::xfb_sequence() != *vi_seen; };
    uint64_t taken = 0;                                // frames taken from the recorder, numbered as it hands them over
    std::unordered_map<uint32_t, uint64_t> xfb_frame;  // the frame that last copied to each XFB (AVF_LATENCY)
    uint32_t newest_xfb = 0;                           // the frame buffer the newest frame copied to
    std::unique_ptr<avf::gx::Frame> waiting_frame;    // taken while waiting to present, drawn next pass
    bool first_held = false;                          // it is the first with draws, its pipelines not built yet (Renderer::ready)
    bool newest_foretold = false;                      // the newest frame's copy is foretold, its real one not yet come
    bool vi_pending = false;                           // a retrace waiting for that real copy, until confirm_by
    uint32_t pending_xfb = 0, pending_w = 0, pending_h = 0;
    uint64_t confirm_by = 0;
    bool window_closed = false;                        // (seen by a look at the input between passes)
    // Quitting (the window closed, the menu's Quit) while the game writes to a memory card: the
    // write is committed when the card's time is up, in game time, which stands still while the game
    // is parked or once the program has ended, so leaving at once dropped the save. The game runs on
    // (the menu closed, frames shown) until the card has been quiet a moment, a few seconds at most.
    std::optional<std::chrono::steady_clock::time_point> quit_by;
    constexpr uint64_t kCardQuietNs = 500'000'000;
    // The window's size and place into the settings as they are now; saved as the game is left.
    bool window_moved = false;
    const auto remember_window_size = [&] {
        if (display && avf::remember_window(*display, settings)) window_moved = true;
    };
    const auto leave = [&](const char* why) {
        // An app swiped away while it is in the background (Android) is given some five seconds, as a session that ends.
        // Its game is parked there by then, and runs no more: what it had under way is made whole at once.
        const bool put_away = display && display->in_background(), still = put_away && avf::game_parked();
        const bool soon = g_host_quit_soon || put_away;
        if (still) (void)avf::card_finish_now();
        if (!still && !quit_by && avf::card_saving(kCardQuietNs)) {
            rt::log("%s while the game is saving: it finishes first", why);
            if (menu) menu->drop_restart();  // (one waiting for the same save would start the game again at its end)
            quit_by = std::chrono::steady_clock::now() + std::chrono::seconds(soon ? 3 : 5);
            if (menu && menu->is_open()) menu->close_now();
            return;
        }
        if (!still && quit_by && avf::card_saving(kCardQuietNs)) {
            const auto now = std::chrono::steady_clock::now();
            if (now < *quit_by) {
                if (menu && menu->is_open()) menu->close_now();  // (opened again meanwhile: the save would stand still)
                return;
            }
            // A change to the card still under way (a large save) is made whole with the game parked, as a
            // restart from the menu does it: left so, it was dropped.
            avf::request_background_pause(true);
            if (!avf::game_parked() && now < *quit_by + std::chrono::milliseconds(soon ? 700 : 2000)) return;
            const unsigned made = avf::game_parked() ? avf::card_finish_now() : 0;
            rt::log("the save didn't finish in time: leaving anyway (%u memory card change%s under way made first)", made, made == 1 ? "" : "s");
        } else if (quit_by) {
            rt::log("the save is done");
        } else {
            rt::log("%s", why);
        }
        start_over();
        // The window's size and place kept for the next start.
        remember_window_size();
        if (window_moved && !(menu && menu->is_open())) avf::save_settings_later(data, settings);  // (before_exit waits for it)
        // The menu's changes saved, as its own Close saves them: the menu's Quit and the window
        // closed with the menu open lost them.
        if (menu && menu->is_open()) menu->close_now();
        dump_writer.finish();
        if (menu) menu->finish_pending_capture(), menu->finish_screenshots();
        if (display) display->rumble_off(), display->wheel_force_end();
        // Closed for the player now: the pipelines' last save goes on behind it.
        if (audio) audio->set_paused(true);
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
        if (display && display->sdl_window()) SDL_HideWindow(static_cast<SDL_Window*>(display->sdl_window()));
#endif
        avf::before_exit();
        qilin::rt::flush_log();
        std::fflush(nullptr);
        std::_Exit(0);  // guest threads are parked on host threads: no static destructors
    };
    // Put away, the app may be ended without another word (iPadOS, Android): the menu's changes and the log's last lines
    // are written before the system hears that it is ready for it, and iPadOS is asked for the time a save under way needs.
    const auto put_away_step = [&] {
#if defined(QILIN_IOS)
        qilin::host::ios::background_time(true);
#endif
        if (menu && menu->is_open()) menu->save_now();
        (void)qilin::host::file_writes().wait(std::chrono::seconds(1));  // (the file thread's: an app ended here lost them)
        rt::flush_log();
    };
    if (display) display->set_background_step(put_away_step);
    const uint64_t input_lead_ns = [] {
        return uint64_t(std::max(0, rt::env_integer<int>("AVF_INPUT_LEAD_US").value_or(2000))) * 1000;
    }();
    std::vector<uint8_t> rgba;
    if (display) start_watchdog();
    // The device lost while the game runs (the driver stopped or reset the GPU: a driver's fault or
    // update, a graphics card overheating, the PC woken from sleep). Any call that draws throws
    // host::DeviceLost on this thread, which ends the loop's pass; here the game is parked at its
    // next retrace, a save under way let finish first, everything that drew made again on a new
    // device, and the game goes on. Its textures are decoded again; pictures it had copied from the
    // EFB before are gone until it copies them again. While no card is there, the window waits
    // for one. Lost again and again (kLosses in two minutes): the player is told, and the program ends.
    constexpr size_t kLosses = 3;
    std::vector<std::chrono::steady_clock::time_point> losses;
    uint32_t drawing_again_at = 0;  // the retrace it went on at
    const bool windowed = display && display->sdl_window();
    const auto drop_frames = [] { while (auto f = avf::gx::next_frame(0)) avf::gx::frame_dropped(*f), avf::gx::recycle_frame(std::move(f)); };
    std::function<void()> live_step;        // the window held by the mouse (below)
    const char* lost_while_held = nullptr;  // the device lost during it
    bool focus_paused = false;  // Settings::pause_unfocused: the game parked while the window hasn't the focus
    const auto draw_again = [&](const char* call) {
        const auto now = std::chrono::steady_clock::now();
        std::erase_if(losses, [now](auto t) { return now - t > std::chrono::minutes(2); });
        losses.push_back(now);
        rt::log("%s: VK_ERROR_DEVICE_LOST: the graphics driver stopped or reset the GPU (%zu in the last two minutes)", call, losses.size());
        main_doing("starting to draw again after the graphics device was lost");
        if (display) display->wheel_force_off();
        qilin::host::throw_lost(false);  // (no second one is caught while what is left of the first is cleared)
        avf::gx::set_rendering(false);   // the game's frames are dropped, so nothing of it waits here
        waiting_frame.reset(), first_held = false;
        if (menu && menu->is_active()) menu->close_now();  // (also one asked for and not open yet: its pause outlived it)
        const auto pass_until = [&](std::chrono::seconds most, const auto& done) {
            const auto end = std::chrono::steady_clock::now() + most;
            while (!done() && std::chrono::steady_clock::now() < end) {
                drop_frames();
                g_main_passes.fetch_add(1, std::memory_order_relaxed);
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        };
        pass_until(std::chrono::seconds(5), [] { return !avf::card_saving(kCardQuietNs); });
        avf::request_background_pause(true);
        if (audio) audio->set_paused(true);
        pass_until(std::chrono::seconds(2), [] { return avf::game_parked(); });
        // (One that takes longer is made now: the program may end below. Its callback still comes in its time.)
        if (avf::game_parked()) avf::card_finish_now();
        drop_frames();
        pipelines_of = nullptr;  // (its pipelines stay as last saved: the driver that lost them isn't asked for more)
        if (menu) menu->restart_if_waiting();  // (the player asked for one: the program started next has a device of its own)
        menu.reset();
        if (display) display->set_pipeline_cache(VK_NULL_HANDLE);
        renderer.reset();
        window_cache.reset();
        between_load.reset();
        between_ns_before = between_timed_before = 0;
        // The driver may be away for a while (being updated): the window waits for it, and can be closed.
        if (display && losses.size() < kLosses) {
            main_doing("waiting for a graphics card after the device was lost");
            unsigned told = 0;
            const auto waited = display->wait_for_card([&](unsigned none_yet) {
                drop_frames();
                g_main_passes.fetch_add(1, std::memory_order_relaxed);
                if (none_yet && !std::exchange(told, none_yet)) rt::log("no graphics card can be drawn with just now: the game waits until one can");
                return g_host_quit.load() == 0;
            });
            if (waited == qilin::host::Display::CardWait::Closed) {
                rt::log("closed, or asked to end, while waiting for the graphics driver");
                for (;; SDL_Delay(20)) leave("the game ends here (saves are kept)");  // (doesn't return, once the memory card is quiet)
            }
            if (waited == qilin::host::Display::CardWait::None) rt::log("no graphics card in 90 seconds");
        }
        remember_window_size();  // (the window made again as large; saved with the settings as ever)
        if (display) display->leave_pads();  // (the players keep their controllers and places)
        display.reset();
        static const std::string told = std::string("The graphics driver stopped, and ") + avf::game().title +
                                        " can't go on drawing. Your saves are safe: start the game again. If it keeps happening, update the graphics "
                                        "driver, or lower the render resolution in the settings.";
        if (losses.size() >= kLosses) {
            rt::log("the graphics device was lost %zu times in two minutes: the game ends here (saves are kept)", losses.size());
            dump_writer.finish();
            avf::before_exit();
            qilin::rt::flush_log();
            std::fflush(nullptr);
            if (windowed) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, avf::game().title, avf::text::say(told).c_str(), nullptr);
            std::_Exit(1);
        }
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)  // (these show every fatal error already)
        // No device, or one lost as it is made: the end, by rt::fatal; the player sees why.
        if (windowed) rt::on_fatal([](const char*) { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, avf::game().title, avf::text::say(told).c_str(), nullptr); });
#endif
        start_drawing(true);
        avf::gx::textures_lost();  // (after it, so that no frame bringing the textures anew is dropped before frames are taken again)
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
        rt::on_fatal(nullptr);
#endif
        if (windowed) display->set_live_resize(live_step);
        display->set_background_step(put_away_step);
        lost_while_held = nullptr;
        look_up_controls();
        xfb_frame.clear();
        newest_xfb = 0, newest_foretold = vi_pending = was_between = was_unlimited = false;
        avf::interp::restart_cadence(), arrived_ns = next_present_ns = 0, seen_at.forget();
        drawing_again_at = avf::frame_count();
        if (audio && !focus_paused) audio->set_paused(false);
        avf::request_background_pause(false);
        if (menu) menu->notify("The graphics driver stopped and was started again. The game goes on where it was.");
        rt::log("drawing again after the lost device, %.1f s later",
                std::chrono::duration<double>(std::chrono::steady_clock::now() - now).count());
        qilin::host::throw_lost(true);
    };
    // AVF_TEST_DEVICE_LOST=<seconds of game time> (tests): there, the driver's answer to a frame is taken for a lost device.
    double lose_at = rt::env_finite_real("AVF_TEST_DEVICE_LOST").value_or(-1.0);
    if (display) qilin::host::throw_lost(true);
#if defined(QILIN_IOS) || defined(QILIN_ANDROID)
    avf::Background background;  // the app in the background: the game's sound paused, and the game parked
#endif
    // Nothing is held for the game, every controller still plugged in (it mustn't see them go).
    const auto let_go_controls = [&] {
        avf::g_reset_button.store(false, std::memory_order_relaxed);
        for (unsigned p = 0; p < avf::kPlayers; ++p) {
            avf::GcPad rest = avf::gc_pad(int(p));
            rest = avf::GcPad{rest.connected, 0, 0, 0, 0, 0, 0, 0};
            avf::set_gc_pad(int(p), rest);
        }
        if (arcade) avf::set_cabinet({});
    };
    // While the window is moved or resized (Display::set_live_resize: Windows holds poll meanwhile), the
    // frames the game sends are drawn in order and what VI shows is presented, as a pass would: the game,
    // its pictures and its sound stood still for as long as the window was held. Run from inside SDL's
    // event pump, which no exception may cross: a lost device waits for the poll's end.
    live_step = [&] {
        if (!display || !renderer || first_held || lost_while_held) return;
        g_main_passes.fetch_add(1, std::memory_order_relaxed);
        try {
            if ((menu && menu->is_open()) || avf::game_parked()) {
                display->present_again();
                return;
            }
            for (int i = 0; i < 2; ++i) {
                std::unique_ptr<avf::gx::Frame> f = waiting_frame ? std::move(waiting_frame) : avf::gx::next_frame(0);
                if (!f) break;
                if (f->textures_age != avf::gx::textures_age()) {
                    avf::gx::frame_dropped(*f);
                    avf::gx::recycle_frame(std::move(f));
                    continue;
                }
                if (!renderer->ready(*f)) {  // (the game's first: the loop's pass waits for it)
                    waiting_frame = std::move(f);
                    return;
                }
                if (!f->confirming) ++taken;
                avf::enhance::frame_taken(f->serial);
                for (const auto& c : f->copies)
                    if (c.to_xfb) xfb_frame[c.dest & 0x1FFFFFFFu] = taken, newest_xfb = c.dest, newest_foretold = f->foretold;
                if (was_between) {
                    renderer->render_held(std::move(f));
                    arrived_ns = avf::interp::frame_arrived(clock_ns());
                } else {
                    renderer->render(*f);
                    renderer->keep_for_motion(std::move(f));
                }
                avf::latency::frame_drawn(taken);
            }
            uint32_t live_xfb = 0, live_w = 0, live_h = 0;
            if (avf::take_xfb(&sequence, 0, live_xfb, live_w, live_h)) vi_xfb = live_xfb, vi_h = live_h;
            if (const qilin::host::Image* x = vi_xfb && !renderer->cpu_wrote_xfb(vi_xfb) ? renderer->xfb(vi_xfb) : nullptr) {
                renderer->set_shown(x);
                if (display->present_image(x->image, x->view, x->width, x->height, avf::enhance::shown_aspect(), vi_h ? vi_h : x->height / renderer->scale()))
                    picture_presented();
            }
        } catch (const qilin::host::DeviceLost& lost) {
            lost_while_held = lost.call;
        }
    };
    if (windowed) display->set_live_resize(live_step);
    [[maybe_unused]] avf::SleepWatch sleep_watch;  // Settings::pause_asleep
    int joined_pads = 0;                           // the controllers that have played (Display::joined_pads), as of the last pass
    int host_quits = 0;                            // of g_host_quit, those taken
    for (;;) try {
        g_main_passes.fetch_add(1, std::memory_order_relaxed);
        main_doing("the window's events, input and settings");
        if (lose_at >= 0 && renderer && avf::frame_count() / 60.0 >= lose_at) lose_at = -1.0, renderer->lose_device();
        {  // What the game itself set in SRAM (os.hpp) goes into the settings file, as the console keeps it.
            const int stereo = avf::g_game_set_stereo.exchange(-1, std::memory_order_relaxed);
            const bool sound_changed = stereo >= 0 && settings.sound != unsigned(stereo);
            if (sound_changed) {
                settings.sound = unsigned(stereo);
                rt::log("the game changed the console's sound mode: %s (saved)", settings.sound ? "stereo" : "mono");
                avf::save_settings_later(data, settings);  // (on the file thread: this one presents)
            }
            const int pal60 = avf::g_game_set_eurgb60.exchange(-1, std::memory_order_relaxed);  // (a PAL build's 50 or 60 Hz)
            if (pal60 >= 0 && settings.eu_rgb60 != (pal60 != 0)) {
                settings.eu_rgb60 = pal60 != 0;
                rt::log("the game changed the console's video mode: %s (saved)", settings.eu_rgb60 ? "60 Hz (EuRGB60)" : "50 Hz");
                avf::save_settings_later(data, settings);  // (on the file thread: this one presents)
            }
        }
        if (display) {
            std::array<std::string, qilin::host::kPlayerPlaces> chosen;
            for (unsigned p = 0; p < avf::kPlayers; ++p) chosen[p] = settings.players[p].controller;
            display->set_player_controllers(chosen);
            display->set_input_thresholds(settings.stick_threshold, settings.trigger_threshold);
            display->set_rumble_strength(settings.rumble_strength);
            // (Not in the background: a phone's and a wireless controller's sensors would go on using their batteries.)
            display->set_motion(settings.motion && avf::game().motion_steers && avf::build::hand_described() && !display->in_background());
        }
        avf::g_disc_speed.store(settings.disc_speed, std::memory_order_relaxed);  // (the menu's choice, live)
        if (audio) {
            audio->set_shape({settings.mono, settings.night, settings.balance});
            audio->set_volume(settings.volume, settings.muted || (settings.mute_unfocused && display && display->sdl_window() && !display->focused()));
        }
        if (audio)  // a sound device unplugged: on to the default one
            if (const std::string note = audio->keep_playing(); !note.empty()) rt::log("%s", note.c_str());
        if (display && (window_closed || !display->poll())) {
            window_closed = false;
            if (!quit_by) leave("window closed");
        }
        if (const char* lost = std::exchange(lost_while_held, nullptr)) {
            draw_again(lost);
            continue;
        }
        if (const int asked = g_host_quit.load(); asked != host_quits) {
            // (Asked again: no more waiting for the game's own time.)
            if (quit_by) quit_by = std::min(*quit_by, std::chrono::steady_clock::now());
            host_quits = asked;
            if (!quit_by) leave(g_host_quit_soon ? "the console window closed, or Windows is signing out or shutting down" : "asked to end (Ctrl+C or a signal)");
        }
        if (!quit_by && dump_count && dumped == dump_count && (!menu || menu->script_finished()))
            leave("AVF_DUMP_COUNT: the pictures asked for are dumped");
        if (quit_by) leave("");  // (gone once the save is)
#if defined(QILIN_IOS) || defined(QILIN_ANDROID)
        // (Android asks at each way into the background too, where the apps that keep the most are ended first.)
        if (display && display->take_low_memory()) {
            if (renderer) renderer->give_back_memory();
#if defined(QILIN_ANDROID)
            (void)mallopt(M_PURGE, 0);  // (what the game's own allocations left free)
#endif
        }
        // The app in the background (the display saw it at its poll): its sound
        // pauses, nothing is drawn (the system allows no GPU work there), and the
        // game parks at its next retrace with its time stopped (os.hpp), once a
        // save under way is done (background.hpp). In front again, it goes on
        // where it was (the display makes its images again at the next present).
        // The settings menu, if open, keeps its own pause.
        if (display) {
            const avf::Background::Act act = background.look({display->in_background(), avf::card_saving(kCardQuietNs), avf::game_parked(), SDL_GetTicks()});
            if (act.enter) {  // (the menu's changes are saved already: put_away_step)
                if (renderer) renderer->save_soon();
                if (audio) audio->set_paused(true);
                display->rumble_off();
                display->wheel_force_off();
            }
            if (act.go_on) {
                rt::log("the app is in the background while the game is saving: it finishes first");
                avf::gx::set_rendering(false);  // (its frames go nowhere, and it waits for none)
                if (waiting_frame) avf::gx::frame_dropped(*waiting_frame), avf::gx::recycle_frame(std::move(waiting_frame));
                first_held = false;
                let_go_controls();  // (what was held as the app was left would be held till the save's end)
#if defined(QILIN_ANDROID)
                avf::android_touch::update_ui(menu && menu->is_active(), true);
#endif
            }
            if (act.park) avf::request_background_pause(true);
            if (act.finish) {
                if (const unsigned made = avf::card_finish_now()) rt::log("in the background: %u memory card change%s under way made", made, made == 1 ? "" : "s");
                if (arcade && !avf::triforce::save_now()) rt::log("in the background: the cabinet's memories or card couldn't all be saved");
                if (avf::Renderer* r = pipelines_of) r->save_now();  // (what was compiled since the last save)
                rt::flush_log();
            }
#if defined(QILIN_IOS)
            // (Also with the app gone and back within one poll, which nothing here saw.)
            if (act.over || !display->in_background()) qilin::host::ios::background_time(false);
#endif
            if (act.back) {
                avf::request_background_pause(false);
                if (audio && !focus_paused) audio->set_paused(false);
                if (act.dropped && renderer) {
                    // The frames dropped had textures new to them: all are handed over again.
                    renderer->forget_textures();
                    avf::gx::set_rendering(true);
                    avf::gx::textures_lost();  // (after it: draw_again)
                    avf::interp::restart_cadence(), seen_at.forget(), arrived_ns = next_present_ns = 0, vi_pending = newest_foretold = false;
                }
            }
            if (display->in_background()) {
                if (background.going_on()) drop_frames();  // (those queued before, one of which the game may wait for)
                SDL_Delay(background.going_on() ? 5 : 50);  // the system suspends the app meanwhile: this only runs on the way in and out
                continue;
            }
        }
#endif
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
        if (display) {  // the window as it is left (before it was maximised, say), looked at once a second
            static auto next_look = std::chrono::steady_clock::time_point{};
            if (const auto t = std::chrono::steady_clock::now(); t >= next_look) {
                next_look = t + std::chrono::seconds(1);
                remember_window_size();
            }
        }
        if (sleep_watch.woke(avf::slept_ms()) && settings.pause_asleep && menu && menu->ok() &&
            !menu->is_active() && !quit_by && g_pictures_shown.load(std::memory_order_relaxed)) {
            rt::log("the computer slept: the settings menu opens (pause_asleep)");
            menu->request_toggle();
            menu->notify("The computer slept: the game is paused. Close this menu to go on.");
        }
#endif
        // A controller that was playing unplugged (its battery, a cable): the settings menu opens over the
        // paused game, rather than the race going on without the player.
        if (display && menu && menu->ok()) {
            const int joined = display->joined_pads();
            if (joined < joined_pads && settings.pause_on_disconnect && !menu->is_active() && !quit_by && !display->in_background() &&
                g_pictures_shown.load(std::memory_order_relaxed)) {
                rt::log("a controller that was playing was disconnected: the settings menu opens (pause_on_disconnect)");
                menu->request_toggle();
                menu->notify("A controller was disconnected: the game is paused. Connect it again, then close this menu.");
            }
            joined_pads = joined;
        }
        // Full screen as last left (F11, Alt+Enter), kept for the next start.
        if (display && display->take_fullscreen_changed() && display->fullscreen() != settings.fullscreen) {
            settings.fullscreen = display->fullscreen();
            avf::save_settings_later(data, settings);  // (on the file thread: this one presents)
        }
        if (menu) {
#if defined(QILIN_ANDROID)
            if (avf::android_touch::take_menu_request()) menu->request_toggle();  // (its Settings button)
#endif
            // No picture from the game yet: "Starting..." over the black (presented below).
            menu->set_starting(g_pictures_shown.load(std::memory_order_relaxed) == 0 || first_held);
            menu->tick();
#if defined(QILIN_ANDROID)
            // The touch controller gives the game nothing while the menu is up, nor until it is let go after.
            avf::android_touch::update_ui(menu->is_active(), menu->is_active() || let_go.waiting());
#endif
            // A save the host couldn't write (card.cpp): why, on screen, as the game says only that it failed.
            if (const std::string problem = avf::take_card_problem(); !problem.empty()) menu->notify(problem);
            if (arcade && avf::triforce::take_card_unsaved())
                menu->notify("The licence card couldn't be saved (a full disk?). It is kept while the game runs, and tried again as it closes.");
            if (arcade && avf::triforce::take_memory_unsaved())
                menu->notify("F-Zero AX's rankings or machine settings couldn't be saved (a full disk?). They are kept while the game runs, and tried again as it closes.");
            if (arcade && avf::triforce::take_card_refused())
                menu->notify("licence-card.bin in the data folder isn't a licence card (damaged, or another file). It is left as it is: move it away to play with a new card.");
            // The disc image couldn't be read (dvd.cpp): which, and how to check it. The game's own message
            // stays until the program is closed, so this does too, near enough.
            // (Music that couldn't be read is said for a while only: the game goes on.)
            bool stays = false;
            if (const std::string problem = avf::take_dvd_problem(&stays); !problem.empty()) menu->notify(problem, stays ? 3'600'000 : 20'000);
            if (menu->quit_requested() && !quit_by) leave("quit from the settings menu");
            if (menu->take_controls_changed()) look_up_controls();
            if (menu->take_reload_textures()) apply_texture_packs(true);  // (read now; drawn from once the menu closes)
            qilin::host::rest_screen(menu->is_open() || focus_paused);  // (the game and its sound wait: the screen may go off)
            if (menu->is_open()) {  // the game is parked: the last picture, with the menu over it
                if (renderer) renderer->save_soon();
                let_go.ask();
                let_go_controls();
                if (menu->trying_rumble()) {
                    for (unsigned p = 0; p < avf::kPlayers; ++p) display->rumble_pad(int(p), settings.players[p].rumble);
                } else {
                    display->rumble_off();
                }
                display->wheel_force_off();
                if (menu->resting()) {  // nothing to show anew: until the next input, or the menu's next look
                    display->rest(100);
                    continue;
                }
                display->present_again();
                // A scripted menu's picture (AVF_MENU's shot), beside AVF_DUMP's.
                if (const std::string shot = menu->take_shot(); !shot.empty()) {
                    const auto out = rt::environment_path("AVF_DUMP");
                    uint32_t sw = 0, sh = 0;
                    display->target_size(sw, sh);
                    const auto path = (out.empty() ? data : out) / ("menu_" + shot + ".ppm");
                    if (rt::write_ppm(path, display->read_back(), sw, sh, sw, sh)) rt::log("AVF_MENU: %s written", qilin::utf8_path(path).c_str());
                    else rt::log("AVF_MENU: can't write %s", qilin::utf8_path(path).c_str());
                }
                // Without vsync the menu needn't spin: the display's own (Unlimited turns it off whatever
                // the setting says, and the menu was drawn as fast as the GPU could).
                if (!display->picture().vsync) SDL_Delay(8);
                continue;
            }
        }
#if !defined(QILIN_IOS)  // (iPadOS: out of the front is the background, above)
        // [display] pause_unfocused: another window (Android: another app) has the focus, the game parks (its time stopped, its
        // sound paused) as for the menu, the last picture kept; back when this one has it again.
        if (display && display->sdl_window()) {
            const bool away = settings.pause_unfocused && !display->focused() && !quit_by && !(menu && menu->restart_waits()) && g_pictures_shown.load(std::memory_order_relaxed);
            if (away != focus_paused) {
                focus_paused = away;
                avf::request_focus_pause(away);
                if (audio) audio->set_paused(away);
                let_go.ask();
#if defined(QILIN_ANDROID)
                if (menu) menu->notify(away ? "Paused: another app is in front. Touch the picture to go on." : "", away ? uint64_t{1} << 40 : 0);
#else
                if (menu) menu->notify(away ? "Paused: another window is in front." : "", away ? uint64_t{1} << 40 : 0);
#endif
                rt::log(away ? "the window lost the focus: the game is paused (pause_unfocused)" : "the window has the focus: the game goes on");
            }
            if (focus_paused && avf::game_parked()) {
                let_go_controls();
                display->present_again();
                display->rest(500);  // (a still picture: twice a second, and at once when something comes)
                continue;
            }
        }
#endif
        if (renderer) renderer->set_anisotropy(settings.anisotropy);  // the menu's, once it's closed (unchanged: nothing to do)
        avf::enhance::set_draw_distance(settings.draw_distance);
        if (renderer) renderer->set_lod_bias(float(settings.lod_bias) / 4.0f);
        if (renderer) renderer->set_true_color(settings.true_color);
        apply_texture_packs();
        if (display && avf::enhance::aspect_supported()) {  // the picture's shape and the HUD's place, as they are now
            int ww = 0, wh = 0;
            if (auto* w = static_cast<SDL_Window*>(display->sdl_window())) SDL_GetWindowSizeInPixels(w, &ww, &wh);
            aspect = avf::aspect_ratio(settings, wh > 0 ? float(ww) / float(wh) : 4.0f / 3.0f);
            avf::enhance::set_aspect(aspect, settings.hud);
        }
        {
            float across = 0, down = 0;
            avf::hud_insets(settings, across, down);
            // A phone's notch, punch-hole camera or rounded corners (SDL's safe area; the whole
            // window on a desktop): the HUD at the picture's edges is moved in at least clear of
            // them where the picture reaches under them (a wide picture on a 20:9 screen).
            if (auto* w = display ? static_cast<SDL_Window*>(display->sdl_window()) : nullptr) {
                int ww = 0, wh = 0;
                SDL_Rect safe{};
                if (SDL_GetWindowSize(w, &ww, &wh) && ww > 0 && wh > 0 && SDL_GetWindowSafeArea(w, &safe) && safe.w > 0 && safe.h > 0 &&
                    (safe.x > 0 || safe.y > 0 || safe.w < ww || safe.h < wh)) {
                    // The picture's place in the window as Fit shows it (Stretch fills the window;
                    // Whole multiples sit further in, so this is the most they can need).
                    const float shape = aspect > 0 ? aspect : 4.0f / 3.0f;
                    float pw = float(ww), ph = float(ww) / shape;
                    if (settings.scaling == qilin::host::Scaling::stretch) ph = float(wh);
                    else if (ph > float(wh)) ph = float(wh), pw = float(wh) * shape;
                    const float px = (float(ww) - pw) / 2, py = (float(wh) - ph) / 2;
                    const float cut_x = std::max(float(safe.x) - px, (px + pw) - float(safe.x + safe.w));
                    const float cut_y = std::max(float(safe.y) - py, (py + ph) - float(safe.y + safe.h));
                    if (cut_x > 0) across = std::max(across, std::min(cut_x / pw, 0.25f));
                    if (cut_y > 0) down = std::max(down, std::min(cut_y / ph, 0.25f));
                }
            }
            avf::hud::set_insets(across, down);
        }
        const auto sample_input = [&] {  // (without a display, --headless: the scripts alone)
            // The four controller ports (input.hpp), each from its player's bindings: the controller
            // at its place (display.hpp: by name, or in the order the controllers joined), and the
            // keyboard and mouse where the player has keys. The first port is always connected, as a
            // console with a controller in it; the others while their controller is, or with keys or
            // a script.
            avf::KeySource keys;
            if (display && display->sdl_window()) {
                // (The keyboard looked at once a pass: each key asked of the display asks SDL
                // for the window's focus again.)
                int count = 0;
                const bool* down = display->keys_down(count);
                keys.key_down = [down, count, &shown = *display](int code) {
                    if (code >= qilin::host::Display::kJoystickCodes) return shown.key_down(code);  // a wheel's button
                    return down && code >= 0 && code < count && down[code];
                };
                keys.mouse = (display->buttons() & qilin::host::kPadClick) != 0;
            }
            const double now = avf::frame_count() / 60.0;  // game time: see the top
            avf::GcPad pads[avf::kPlayers];
            qilin::host::PadState states[avf::kPlayers];
            bool any = false, analog = false;
            // Held, for the gate after the menu, means past the player's own press thresholds (analog.hpp's
            // axis_pressed), as for a stick's direction or a trigger bound to a button: a stick drifting just
            // past its dead zone or a trigger resting a little in never reads as pressed. In the console's
            // units: a stick's travel past its dead zone (gc_stick), a trigger's from 0 (map_gc_pad).
            const float stick_zone = float(std::min(settings.stick_deadzone, 95u)) / 100.0f;
            const float stick_press = float(std::clamp(settings.stick_threshold, 5u, 95u)) / 100.0f;
            const float stick_held = std::max(0.0f, (stick_press - stick_zone) / (1.0f - stick_zone));
            const float trigger_held = float(std::clamp(settings.trigger_threshold, 5u, 95u)) / 100.0f;
            const auto stick_moved = [&](int8_t x, int8_t y, int full) {
                const float r = std::hypot(float(x), float(y));
                if (r <= 0.0f) return false;
                const float travel = (r - float(avf::kGcStickDead)) / float(full - avf::kGcStickDead);
                return std::max(std::fabs(float(x)), std::fabs(float(y))) / r * travel > stick_held;  // (its longer axis)
            };
            const auto trigger_moved = [&](uint8_t v) {
                return v && float(v - avf::kGcTriggerDead) / float(avf::kGcTriggerFull - avf::kGcTriggerDead) > trigger_held;
            };
            for (unsigned p = 0; p < avf::kPlayers; ++p) {
                const qilin::host::PadState pad = states[p] = display ? display->pad_state(int(p)) : qilin::host::PadState{};
                if (pad.id != bound_for[p]) bound_for[p] = pad.id, look_up_controls();
                pads[p] = avf::map_gc_pad(bound[p], pad, keys, settings.stick_deadzone, settings.trigger_threshold, trigger_clicks[p]);
                pads[p].connected = p == 0 || pad.connected || bound[p].has_keys || scripted[p];
                any = any || pads[p].buttons;
                analog = analog || stick_moved(pads[p].stick_x, pads[p].stick_y, avf::kGcStickFull) ||
                         stick_moved(pads[p].c_x, pads[p].c_y, avf::kGcCStickFull) ||
                         trigger_moved(pads[p].l) || trigger_moved(pads[p].r);
            }
            avf::triforce::Inputs at_cabinet;  // what the player holds there
            if (arcade) {
                const auto sampled = std::chrono::steady_clock::now();
                const double seconds = std::chrono::duration<double>(sampled - cabinet_sampled).count();
                cabinet_sampled = sampled;
                at_cabinet = avf::map_cabinet(cabinet, states[0], keys, settings.stick_deadzone, seconds, cabinet_ramp);
                const avf::triforce::Inputs& in = at_cabinet;
                any = any || in.paddle_left || in.paddle_right || in.boost || in.start || in.coin || in.service || in.test || in.card ||
                      std::any_of(in.view.begin(), in.view.end(), [](bool b) { return b; });
                analog = analog || std::max(std::fabs(in.steering), std::fabs(in.pitch)) > stick_held ||
                         std::max(in.accelerator, in.brake) > trigger_held;
            }
#if defined(QILIN_ANDROID)
            any = any || avf::android_touch::manual_held();  // (added to the first port at PADRead)
#endif
            // The reset button, held while its input is; the game's own reset (ResetAgent) does the rest.
            bool reset = avf::reset_held(bound_reset, states, avf::kPlayers, keys);
            for (unsigned p = 0; p < avf::kPlayers; ++p) {
                if (avf::update_script_marks(
                        scripts[p], now, [](uint32_t a) { return a >= 0x80000000u && a < 0x817FFFFCu ? rt::peek32(a) : 0u; },
                        [](uint32_t a, uint32_t v) {
                            if (a >= 0x80000000u && a < 0x817FFFFCu) rt::poke32(a, v);
                        }))
                    rt::log("input script %u: a mark came or a poke was written at %.2f s", p + 1, now);
                reset = reset || avf::script_reset(scripts[p], now);
            }
            const bool mute_held = avf::reset_held(bound_mute, states, avf::kPlayers, keys);
            if (mute_held && !mute_was_held && !let_go.waiting()) {
                settings.muted = !settings.muted;
                if (menu) menu->notify(settings.muted ? "Sound off" : "Sound on", 2000);
                avf::save_settings_later(data, settings);
            }
            mute_was_held = mute_held;
            any = any || reset || mute_held;
            // After the menu: nothing reaches the game until everything is let go (the press that closed it).
            // Only for so long (LetGo): a stick that rests off centre, or a key that hangs, would otherwise keep
            // every control from the game until the menu reopened. The reset button alone is never taken so.
            if (let_go.waiting()) {
                (void)let_go.look(any || analog, SDL_GetTicks());
                if (!let_go.waiting() && (any || analog)) rt::log("controls: one is still held after the menu: the game reads it as it is");
                reset_hangs = reset;
            }
            reset_hangs = reset_hangs && reset;
            if (let_go.waiting() || reset_hangs) reset = false;
            // Motion control and a wheel's axes, which are never at rest to be waited for: once the gate is open.
            if (display && !let_go.waiting() && settings.motion && avf::game().motion_steers && avf::build::hand_described()) {
                const bool steers = avf::game().motion_steers();
                for (unsigned p = 0; p < avf::kPlayers; ++p) {
                    // Set level: by a player's own controller, or by a key for everybody.
                    qilin::host::PadState alone[1] = {states[p]};
                    const bool held = avf::reset_held(bound_level, alone, 1, keys), pressed = held && !level_held[p];
                    level_held[p] = held;
                    const std::optional<qilin::host::Vec3> up = display->motion_up(int(p));
                    if (!up) continue;
                    if (pressed) {
                        settings.players[p].motion_level = avf::motion_level(*up);
                        rt::log("motion control: player %u's level set", p + 1);
                        avf::save_settings_later(data, settings);  // (on the file thread: this one presents)
                    }
#if defined(QILIN_ANDROID)
                    if (p == 0 && avf::android_touch::stick_held()) continue;  // (it is added at PADRead)
#endif
                    if (steers) avf::apply_motion(pads[p], *up, settings.players[p].motion_level, settings, stick_wins[p]);
                    else stick_wins[p] = false;
                }
            }
            if (display && !let_go.waiting()) {
                const avf::WheelState wheel = avf::read_wheel(settings.wheel, [&](const std::string& device, unsigned axis, int& value) {
                    return display->joystick_axis(device, axis, value);
                });
                if (arcade) at_cabinet = avf::merge_cabinet(at_cabinet, avf::cabinet_from_wheel(wheel));
                else avf::apply_wheel(pads[0], wheel, settings.wheel, settings.trigger_threshold, pedals_held);
            }
            if (display && arcade) {  // the cabinet's wheel motor, on the player's wheel
                std::optional<float> force;
                if (settings.wheel.force_feedback && !let_go.waiting()) {
                    const avf::triforce::Outputs out = avf::triforce::outputs();
                    const uint64_t at = SDL_GetTicks();
                    if (out.packets != force_packets) force_packets = out.packets, force_at = at;
                    if (out.wheel_motor && at - force_at < 200) force = out.wheel_force;  // (none from a game that stands still)
                }
                display->wheel_force(settings.wheel.force_feedback ? settings.wheel.steering.device : std::string(), force, settings.wheel.force_strength,
                                     settings.wheel.force_reverse);
            }
            if (avf::g_reset_button.exchange(reset, std::memory_order_relaxed) != reset)
                rt::log("the reset button %s", reset ? "pressed" : "let go");
            avf::ScriptWorld world;  // (a script's Walk and Goto)
            if (std::any_of(scripted, scripted + avf::kPlayers, [](bool s) { return s; })) {
                const avf::Game& g = avf::game();
                world.camera = g.camera_heading && g.camera_heading(world.heading[0], world.heading[1]);
                world.player = g.player_position && g.player_position(world.at[0], world.at[1]);
            }
            for (unsigned p = 0; p < avf::kPlayers; ++p) {
                if (let_go.waiting()) pads[p] = avf::GcPad{pads[p].connected, 0, 0, 0, 0, 0, 0, 0};
                avf::apply_input_script(scripts[p], now, pads[p], &world);
                if (p == 0) avf::latency::sample(pads[p], now);  // AVF_LATENCY: the probe's press
                avf::set_gc_pad(int(p), pads[p]);
                if (display) display->rumble_pad(int(p), settings.players[p].rumble && avf::gc_rumble_wanted(int(p)));
            }
#if defined(QILIN_ANDROID)
            // Played by touch, without a controller: the phone's own motor ([controls] phone_rumble).
            if (display)
                qilin::host::rumble_phone(settings.phone_rumble && !let_go.waiting() && avf::android_touch::enabled() && !display->pad_connected(0) && settings.players[0].rumble && avf::gc_rumble_wanted(0),
                                          settings.rumble_strength);
#endif
            if (arcade) {
                // The first port's script and the touch controls, which make a GameCube controller, are
                // read apart from pads[0]: that one has the player's own GameCube bindings in it too.
                avf::GcPad made{};
                made.connected = true;
                avf::apply_input_script(scripts[0], now, made, &world);
#if defined(QILIN_ANDROID)
                avf::android_touch::apply(made);
#endif
                if (let_go.waiting()) at_cabinet = {}, cabinet_ramp = {};
                avf::set_cabinet(avf::merge_cabinet(at_cabinet, avf::cabinet_from_pad(made)));
            }
        };
        sample_input();
        // The input again just before the next retrace, after which the game's pass reads the
        // pads (PADRead): what it reads is then at most about this old, rather than as old as
        // the main loop's last pass (AVF_INPUT_LEAD_US, 0: not). Waits below end there.
        const uint64_t input_due = input_lead_ns && renderer ? [&]() -> uint64_t {
            const uint64_t r = avf::next_retrace_ns();
            return r > input_lead_ns ? r - input_lead_ns : 0;
        }() : 0;
        const auto sample_late = [&] {
            if (display && !display->poll()) window_closed = true;
            sample_input();
        };
        if (!renderer) {  // headless: nothing shows the frames, so they're only waited for, not converted
            if (audio) report_timing(nullptr, nullptr, audio.get());  // (AVF_AUDIO: the sound queue's numbers)
            uint32_t xfb, w, h;
            avf::take_xfb(&sequence, 10, xfb, w, h);
            continue;
        }
        // AVF_SPECIALIZE_FROM=<seconds of game time>: the ubershader until
        // then (for comparing the two on the same scene).
        static const double specialize_from = [] {
            return rt::env_finite_real("AVF_SPECIALIZE_FROM").value_or(-1.0);
        }();
        if (specialize_from >= 0) renderer->set_specialization(avf::frame_count() / 60.0 >= specialize_from);
        // The frame rate (enhance.hpp): the game's own, or pictures between its frames at the
        // display's rate (or as fast as they draw, without vsync). The display's refresh as last
        // looked at (below), or the stand-in.
        // A frame rate of the player's own (custom) is the rate presents are made at instead.
        const double display_hz = present_hz_override > 0 ? present_hz_override : avf::g_display_hz.load(std::memory_order_relaxed);
        // (60 is each frame as it comes with the console's 60, and a rate of the player's own with PAL's 50.)
        // While the phone saves its battery or is hot, no pictures between the game's beyond 60 a second: each of its own as it comes.
        const bool saving = avf::g_saves_power.load(std::memory_order_relaxed);
        const avf::FrameRate requested_rate = saving && settings.frame_rate != avf::FrameRate::sixty && (settings.frame_rate != avf::FrameRate::custom || settings.frame_rate_hz > 60)
                                           ? avf::FrameRate::original : settings.frame_rate;
        const bool adaptive = display->sdl_window() && requested_rate != avf::FrameRate::unlimited &&
                              requested_rate != avf::FrameRate::original && avf::enhance::frame_rate_supported();
        double full_picture_hz = requested_rate == avf::FrameRate::custom ? double(settings.frame_rate_hz) : display_hz;
        if (requested_rate == avf::FrameRate::sixty && avf::at_50()) full_picture_hz = 60.0;
        else if (requested_rate == avf::FrameRate::sixty) full_picture_hz = 0.0;
        if (display->picture().vsync && display_hz > 0) full_picture_hz = std::min(full_picture_hz, display_hz);
        requested_picture_hz = adaptive && full_picture_hz > g_retrace_hz * 1.01 ? full_picture_hz : 0.0;
        const auto request = std::pair{requested_rate, requested_picture_hz};
        static auto previous_request = request;
        if (previous_request != request) {
            previous_request = request;
            between_load.reset();
            next_present_ns = 0;
            seen_at.forget();
        }
        const unsigned adaptive_share = requested_picture_hz > 0 && !between_load.off() ? between_load.share() : 1;
        static unsigned previous_share = 1;
        if (std::exchange(previous_share, adaptive_share) != adaptive_share) {
            next_present_ns = 0;
            seen_at.forget();
        }
        const bool reduced = adaptive_share > 1;
        const avf::FrameRate rate_now = requested_picture_hz > 0 && between_load.off() ? avf::FrameRate::original : requested_rate;
        const bool sixty = rate_now == avf::FrameRate::sixty && avf::at_50();
        const bool custom_rate = rate_now == avf::FrameRate::custom || sixty;
        const double chosen_hz = sixty ? 60.0 : custom_rate ? double(settings.frame_rate_hz) : display_hz;
        const double present_hz = reduced ? requested_picture_hz / adaptive_share : chosen_hz;
        if (avf::enhance::frame_rate_supported()) avf::enhance::set_frame_rate(sixty || reduced ? avf::FrameRate::custom : rate_now, present_hz);
        avf::interp::set_delay(settings.interpolation_delay / 100.0);
        // (At the display's rate on a display no faster than the game there is nothing to put
        // between: the frames as they come, with no tick of latency added.)
        const bool between = avf::interp::between_frames() && (avf::interp::unlimited() || avf::interp::custom() || avf::faster_than_game(present_hz));
        if (between != was_between) {
            // (The frames held before are no history for the pictures to come, nor are their times.)
            renderer->discard_held();
            avf::interp::restart_cadence(), arrived_ns = next_present_ns = 0, seen_at.forget();
            vi_pending = false;
            rt::log(between ? "frame rate: pictures between the game's frames (%s)" : "frame rate: the game's own%s",
                    !between ? "" : avf::interp::unlimited() ? "unlimited, no vsync" : avf::interp::custom() ? "a number of the player's own" : "the display's refresh rate");
            was_between = between;
        }
        {
            // AMD FSR 3 (renderer.hpp): at the game's own frame rate and a render resolution high
            // enough for its mode (settings.hpp's fsr3_in_effect), in MSAA's place; frame generation
            // with a display of twice the game's rate or more.
            const avf::Fsr3 fsr3 = between ? avf::Fsr3::off : avf::fsr3_in_effect(settings, renderer->scale());
            renderer->set_fsr3(avf::fsr3_ratio(fsr3), settings.fsr3_frame_generation && !saving && present_hz > 1.5 * double(avf::game_rate()), float(settings.sharpness) / 100.0f);
            renderer->set_msaa(fsr3 != avf::Fsr3::off ? 1 : settings.msaa);  // (applied between two frames, when changed)
        }
        if (avf::interp::unlimited() && display->picture().vsync) {  // unlimited presents without waiting for the retrace
            qilin::host::Picture p = display->picture();
            p.vsync = false;
            display->set_picture(p);
            was_unlimited = true;
        } else if (!avf::interp::unlimited() && was_unlimited) {  // and back to the settings' own
            display->set_picture(avf::picture_of(settings));
            was_unlimited = false;
        }
        bool frame_came = false;
        avf::gx::set_copy_kept(!between);  // (the game's own rate: the picture shown is always the real copy's)
        // Draw what the guest recorded, then show what VI shows.
        for (int i = 0; i < 2; ++i)  // what's queued (two at most), then on to showing
            if (auto f = waiting_frame ? std::move(waiting_frame) : avf::gx::next_frame_us(between ? 0 : i == 0 ? [&]() -> uint64_t {
                    // Up to 4 ms, ending at the input's time before the retrace if that comes first;
                    // at a retrace waiting for a foretold copy's real one, until that wait ends.
                    const uint64_t now = clock_ns();
                    if (vi_pending) return confirm_by > now ? (confirm_by - now) / 1000 : 0;
                    return input_due > now && input_due - now < 4'000'000 ? (input_due - now) / 1000 : 4000;
                }() : 0, vi_ahead)) {
                if (f->textures_age != avf::gx::textures_age()) {  // (recorded before the device was lost, with its textures)
                    avf::gx::frame_dropped(*f);  // (else the game waits a quarter of a second at each read of its copies, ever after)
                    avf::gx::recycle_frame(std::move(f));
                    continue;
                }
                first_held = !renderer->ready(*f);
                if (first_held) {
                    waiting_frame = std::move(f);
                    break;
                }
                if (!f->confirming) ++taken;  // (AVF_LATENCY numbers the passes' frames)
                main_doing("drawing a frame of the game (the GPU, or compiling a pipeline new to this run)");
                const avf::held::Wait drawing("the main thread", "a frame of the game to be drawn (above: what for)");
                // Timed from when it was taken, and held to the game's beat (interp.hpp's frame_arrived).
                const uint64_t came = !between || f->confirming ? 0 : avf::interp::frame_arrived(waiting_since ? waiting_since : clock_ns());
                waiting_since = 0;
                avf::enhance::frame_taken(f->serial);  // (its shape: 4:3, or wide with a scene in it)
                for (const auto& c : f->copies)
                    if (c.to_xfb) xfb_frame[c.dest & 0x1FFFFFFFu] = taken, newest_xfb = c.dest, newest_foretold = f->foretold;
                if (between) {  // drawn as ever, and kept: the pictures until the next one are blended towards it
                    avf::gx::Frame* kept = f.get();
                    renderer->render_held(std::move(f));
                    avf::latency::frame_drawn(taken);
                    if (came) arrived_ns = came, frame_came = true;
                    if (kept->captured) rt::log("AVF_DFF: no picture of the captured frame while pictures between frames are on (frame_rate)");
                    continue;
                }
                renderer->render(*f);
                avf::latency::frame_drawn(taken);
                if (avf::latency::hashing_frames() && display && !display->sdl_window())  // AVF_PICTURE_HASHES: each frame's own picture
                    for (const auto& c : f->copies)
                        if (const qilin::host::Image* x = c.to_xfb && &c == &f->copies.back() ? renderer->xfb(c.dest) : nullptr) {
                            renderer->set_shown(x);
                            display->present_image(x->image, x->view, x->width, x->height, avf::enhance::shown_aspect(), x->height / renderer_scale);
                            avf::latency::hash_picture(display->read_back(), avf::frame_count() / 60.0,
                                                        f->foretold ? "foretold" : f->confirming ? "real" : "frame");
                        }
                if (f->captured && display) {  // AVF_DFF: our picture of the captured frame, beside it
                    for (const auto& c : f->copies)
                        if (const qilin::host::Image* x = c.to_xfb ? renderer->xfb(c.dest) : nullptr) {
                            renderer->set_shown(x);
                            display->present_image(x->image, x->view, x->width, x->height, avf::enhance::shown_aspect(), x->height / renderer_scale);
                            const std::vector<uint8_t> px = display->read_back();
                            std::string name = qilin::utf8_path(rt::environment_path("AVF_DFF"));
                            name = name.substr(0, name.rfind('@')) + ".ppm";
                            if (rt::write_ppm(qilin::native_path(name), px, dump_w, dump_h, dump_w, dump_h))
                                rt::log("AVF_DFF: our picture of the frame: %s", name.c_str());
                            else
                                rt::log("AVF_DFF: can't write %s", name.c_str());
                        }
                }
                renderer->keep_for_motion(std::move(f));  // (FSR 3 pairs the next frame's matrices with its; else recycled)
            }
            else break;
        // Until the game's first picture, the window isn't left empty: the menu's "Starting..."
        // with its seconds, over black, four times a second. (The game's start-up can take a
        // minute or more before it draws anything, and a black window looked like a hang.)
        if (menu && menu->ok() && (first_held || g_pictures_shown.load(std::memory_order_relaxed) == 0)) {
            static uint64_t next_starting_ms = 0;
            if (const uint64_t now_ms = SDL_GetTicks(); now_ms >= next_starting_ms) {
                next_starting_ms = now_ms + 250;
                display->present_again();
            }
        }
        // The first frame that draws anything waits for its pipelines (Renderer::ready), the "Starting..."
        // above still there: nothing else is shown until then.
        if (first_held) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        // Every second: the retrace rate follows the display (it may have moved, or changed mode).
        if (display) {
            static auto next_match = std::chrono::steady_clock::time_point{};
            if (const auto t = std::chrono::steady_clock::now(); t >= next_match) {
                next_match = t + std::chrono::seconds(1);
#if defined(QILIN_ANDROID) || defined(QILIN_IOS)
                static unsigned looks = 0;
                if (looks++ % 5 == 0) avf::g_saves_power.store(qilin::host::saves_power(), std::memory_order_relaxed);
#endif
#if defined(QILIN_ANDROID)
                // (Twice the game's with FSR 3's frames between: made on a screen fast enough only.)
                const bool generated = settings.fsr3_frame_generation && !saving && avf::fsr3_in_effect(settings, renderer->scale()) != avf::Fsr3::off;
                wish_refresh(rate_now != avf::FrameRate::original,
                             rate_now == avf::FrameRate::sixty ? 60.0 : rate_now == avf::FrameRate::custom ? double(settings.frame_rate_hz) : 0.0, (generated ? 2 : 1) * (avf::at_50() ? 50 : 60));
#endif
                match_retrace_to_display(*display);
                // And the render resolution follows the settings and, on auto, the window (looked at
                // once a second, so a window being dragged to a new size settles first).
                renderer->request_widening(avf::enhance::picture_widening());  // (the EFB's columns follow the picture's shape)
                if (!scale_override) {
                    int ww = 0, wh = 0;
                    if (auto* w = static_cast<SDL_Window*>(display->sdl_window())) SDL_GetWindowSizeInPixels(w, &ww, &wh);
                    const unsigned want = wh > 0 || settings.scale ? avf::render_scale(settings, wh, ww, aspect) : renderer->requested_scale();
                    // (Against the scale asked for: one the GPU can't make is lowered, and isn't asked for again every second.)
                    if (want != renderer->requested_scale()) {
                        rt::log("render resolution: %ux (was %ux)", want, renderer->scale());
                        renderer->request_scale(want);
                        renderer_scale = want;
                        if (menu) menu->set_running_scale(want);
                    }
                }
            }
        }
        // A scale there wasn't the graphics memory for (looked at after the frame it was asked for).
        if (const unsigned refused = renderer->take_short()) {
            const unsigned kept = renderer->scale();
            rt::log("render resolution: not enough graphics memory for %ux: the game is drawn at %ux", refused, kept);
            renderer_scale = kept;
            if (menu) {
                menu->set_running_scale(kept);
                menu->notify(avf::text::filled("Not enough graphics memory for {0}x the console's resolution: the game is drawn at {1}x.",
                                               {std::to_string(refused), std::to_string(kept)}));
            }
        }
        // Every second: where a frame's time goes, for the F3 readout; every
        // 5 s, the log has it with how evenly frames reached the screen.
        if (display) report_timing(display.get(), menu.get(), audio.get(), renderer.get());
        uint32_t xfb, w, h;
        bool vi_new = avf::take_xfb(&sequence, 0, xfb, w, h);
        if (vi_new) vi_xfb = xfb, vi_h = h;
        if (!between) {
            // The game's own rate with the early frame end: a retrace whose newest frame's copy
            // was foretold waits (3 ms at most) for the real copy, whose picture is the one shown;
            // without it in time, VI's picture (what the console would show). The runtime never
            // ends a frame early (recorder.hpp's request_frame_end), so no copy is foretold and each
            // retrace is shown at once; a line in the log would mean something now does.
            if (vi_new) vi_pending = true, pending_xfb = xfb, pending_w = w, pending_h = h, confirm_by = clock_ns() + 3'000'000;
            if (vi_pending && newest_foretold && clock_ns() < confirm_by) continue;
            if (vi_pending) {
                static uint64_t late = 0;
                if (newest_foretold && ++late <= 5)
                    rt::log("early frame end: a retrace without the real copy of a foretold frame in time (%llu so far)",
                            static_cast<unsigned long long>(late));
                vi_new = true, xfb = pending_xfb, w = pending_w, h = pending_h, vi_pending = false;
            }
        }
        // Pictures between frames: one a pass, each at the phase of the moment it will be seen,
        // from the frame before (just above 0) to the newest (1, a tick after it came). Not while
        // VI shows black or before a frame is held: then, and with the game's own rate, the path
        // below, which shows each frame as VI shows it and nothing else.
        const avf::gx::Frame* newest = between ? renderer->held() : nullptr;
        if (newest) renderer->take_real_copy();  // (a wrong foretold copy's real one, once it has come)
        // A frame buffer the CPU wrote (the crash screen), copies having stopped: VI's, from memory.
        const bool cpu_xfb = vi_xfb && renderer->cpu_wrote_xfb(vi_xfb);
        main_doing("showing the picture (presenting to the display)");
        std::optional<avf::held::Wait> showing;
        showing.emplace("the main thread", "the picture to be shown");
        if (newest && vi_xfb && !cpu_xfb) {
            const bool vsynced = display->sdl_window() && display->picture().vsync;
            const qilin::host::SeenAt seen_before = seen_at;  // (a pass that shows nothing takes no vblank)
            uint64_t now = clock_ns(), seen = now;
            // A rate of the player's own below the display's is paced by the clock below, vsync or not.
            const bool clocked = avf::interp::custom() && (display_hz <= 0 || present_hz < display_hz - 0.5);
            if (avf::interp::unlimited()) {
                // as fast as they draw
            } else if (vsynced && !clocked) {
                // The present itself waits for the display; the picture is seen at the next vblank.
                uint64_t vblank = 0, period = 0;
                if (display->picture().variable_refresh && display_hz > 0) seen = seen_at.at_once(now, uint64_t(1e9 / display_hz));  // (the display follows the pictures)
                else if (avf::display_vblank(vblank, period)) seen = seen_at(qilin::host::next_vblank(now, vblank, period), period);
            } else {
                // No vsync, or no window, or a rate of the player's own: a clock at the display's rate
                // (the game's own if that isn't known) or the player's.
                const uint64_t period = static_cast<uint64_t>(1e9 / (present_hz > 0 ? present_hz : avf::game_hz()));
                if (next_present_ns == 0 || now > next_present_ns + 4 * period) next_present_ns = now;  // the start, or after a stall
                // Until the present: a frame that comes meanwhile is drawn at once (the pass again,
                // the present still at its time), and the input is looked at before the retrace.
                if (input_due > now && input_due < next_present_ns) {
                    if ((waiting_frame = avf::gx::next_frame_us((input_due - now) / 1000))) {
                        waiting_since = clock_ns();
                        continue;
                    }
                    sample_late();
                    now = clock_ns();
                }
                if (now + kPresentSlackNs < next_present_ns &&
                    (waiting_frame = avf::gx::next_frame_us((next_present_ns - kPresentSlackNs - now) / 1000))) {
                    waiting_since = clock_ns();
                    continue;
                }
                if ((waiting_frame = present_wait_until(next_present_ns))) {
                    waiting_since = clock_ns();
                    continue;
                }
                seen = next_present_ns;
                next_present_ns += period;
                uint64_t vblank = 0, refresh = 0;  // (with vsync, a clocked present is seen at the vblank after it)
                if (vsynced && avf::display_vblank(vblank, refresh)) seen = qilin::host::next_vblank(seen, vblank, refresh);
            }
            const double phase = avf::interp::phase(arrived_ns, seen);
            const qilin::host::Image* x = phase != 1.0 ? renderer->render_between(float(phase)) : nullptr;
            if (!x) {  // the newest frame itself (its phase has come, or it can't be blended): its own picture
                uint32_t at = vi_xfb;
                for (const auto& c : newest->copies)
                    if (c.to_xfb) at = c.dest;
                x = renderer->xfb(at);
                if (!x) x = renderer->xfb(vi_xfb);
                shown_phase = 1.0;
            } else {
                shown_phase = phase;
            }
            if (!x) {  // (no picture of it yet)
                seen_at = seen_before;
                continue;
            }
            renderer->set_shown(x);  // (kept for the menu and a capture: renderer.hpp)
            if (!display->present_image(x->image, x->view, x->width, x->height, avf::enhance::shown_aspect(),
                                        vi_h ? vi_h : x->height / renderer->scale())) {
                seen_at = seen_before;
                continue;
            }
            avf::latency::waited_for_gpu(display->waited_ns());
            avf::latency::presented(taken);  // (blended or whole, the newest frame is in it)
            if ((avf::latency::checking() || avf::latency::hashing()) && !display->sdl_window()) {
                const std::vector<uint8_t> px = display->read_back();
                if (avf::latency::checking()) avf::latency::check_picture(px, dump_w, dump_h);
                if (avf::latency::hashing()) avf::latency::hash_picture(px, avf::frame_count() / 60.0, "shown");
            }
            picture_presented();
            if (frame_came) steer_to_vblank();
            if (menu) menu->frame_shown();  // (F9: a capture takes it)
        } else {
            if (!vi_new) {
                if (between) std::this_thread::sleep_for(std::chrono::milliseconds(1));  // (frames aren't waited for above)
                continue;
            }
            shown_phase = 1.0;
            // The newest frame's picture: its copy to the frame buffer, made just after this
            // retrace, which VI would show at the next one: a tick sooner, the frame itself drawn
            // already (the early frame end, recorder.hpp). With that off, VI's own.
            const bool cpu_wrote = xfb && renderer->cpu_wrote_xfb(xfb);
            if (xfb && newest_xfb && !newest_foretold && avf::gx::early_frame_end() && !cpu_wrote) xfb = newest_xfb;
            if (const qilin::host::Image* x = xfb && !cpu_wrote ? renderer->xfb(xfb) : nullptr) {
                // FSR 3's frame generation: the frame made between the last one and this, a refresh before it.
                if (const qilin::host::Image* m = renderer->take_made(xfb)) {
                    renderer->set_shown(m);
                    if (display->present_image(m->image, m->view, m->width, m->height, avf::enhance::shown_aspect(), h))
                        picture_presented();
                }
                renderer->set_shown(x);
                if (!display->present_image(x->image, x->view, x->width, x->height, avf::enhance::shown_aspect(), h)) continue;
                if (const auto it = xfb_frame.find(xfb & 0x1FFFFFFFu); it != xfb_frame.end()) avf::latency::presented(it->second);
                if ((avf::latency::checking() || avf::latency::hashing()) && !display->sdl_window()) {
                    const std::vector<uint8_t> px = display->read_back();
                    if (avf::latency::checking()) avf::latency::check_picture(px, dump_w, dump_h);
                    if (avf::latency::hashing()) avf::latency::hash_picture(px, avf::frame_count() / 60.0, "shown");
                }
                picture_presented();
                steer_to_vblank();
                if (menu) menu->frame_shown();  // (F9: a capture takes it)
            } else {
                // (Just after a lost device: this frame buffer's picture isn't drawn again yet, and
                // memory has none of it.)
                if (!losses.empty() && !cpu_wrote && avf::frame_count() - drawing_again_at < 60) continue;
                uint64_t s2 = sequence - 1;
                if (avf::take_frame(&s2, 0, rgba, w, h)) {
                    renderer->set_shown(nullptr);
                    if (!display->present(w, h, rgba.data(), 4.0f / 3.0f, h)) continue;
                    picture_presented();
                    if (menu) menu->frame_shown();
                }
            }
        }
        showing.reset();
        if (!dump.empty() && (!dump_count || dumped < dump_count) &&
            ++shown % every == 0 && avf::frame_count() >= dump_from) {
            ++dumped;
            main_doing("saving a test's pictures (AVF_DUMP)");
            const avf::held::Wait waits("the main thread", "a picture to be saved (AVF_DUMP)");
            const auto write = [&](const char* named, std::vector<uint8_t> px, double phase) {  // (dump_index: that thread's alone from here on)
                dump_writer.post([&dump, &dump_index, name = std::string(named), px = std::move(px), phase, at = sequence, seconds = avf::frame_count() / 60.0] {
                    const auto path = dump / name;
                    if (!rt::write_ppm(path, px, dump_w, dump_h, dump_w, dump_h))
                        rt::fatal(nullptr, "cannot write capture frame %s", qilin::utf8_path(path).c_str());
                    dump_index << name << ',' << at << '\n';
                    dump_index.flush();
                    if (!dump_index) rt::fatal(nullptr, "capture frame index write failed");
                    rt::log("dumped %s at %.1f s of game time (phase %.3f)", name.c_str(), seconds, phase);
                });
            };
            char name[80];
            std::snprintf(name, sizeof name, "frame%05llu.ppm", static_cast<unsigned long long>(shown / every));
            write(name, display->read_back(), shown_phase);
            // AVF_DUMP_BURST=n, with pictures between frames: the same two frames at phases 1/n to
            // n/n as well (whatever the clock says), for comparing a picture between with its
            // neighbours: frame00012_1of4.ppm ... The last is the newest frame itself.
            if (const avf::gx::Frame* held = between && dump_burst > 1 && vi_xfb ? renderer->held() : nullptr) {
                for (uint32_t k = 1; k <= dump_burst; ++k) {
                    const double phase = double(k) / double(dump_burst);
                    const qilin::host::Image* x = k < dump_burst ? renderer->render_between(float(phase)) : nullptr;
                    const bool blended = x != nullptr;
                    if (!x) {
                        uint32_t at = vi_xfb;
                        for (const auto& c : held->copies)
                            if (c.to_xfb) at = c.dest;
                        x = renderer->xfb(at);
                    }
                    if (!x) break;
                    renderer->set_shown(x);
                    display->present_image(x->image, x->view, x->width, x->height, avf::enhance::shown_aspect(),
                                           vi_h ? vi_h : x->height / renderer->scale());
                    std::snprintf(name, sizeof name, "frame%05llu_%uof%u%s.ppm", static_cast<unsigned long long>(shown / every), k,
                                  dump_burst, blended || k == dump_burst ? "" : "_unblended");
                    write(name, display->read_back(), phase);
                }
            }
        }
    } catch (const qilin::host::DeviceLost& lost) {
        draw_again(lost.call);
    }
}

#if defined(QILIN_IOS)
namespace {

// The iPadOS build finds the disc image or extracted folder in Documents, where the Mac
// app's "Play on iPad" copies it and the Files app shows it (On My iPad,
// AV-Flipper). The game reads it as it plays, so it stays there. None, or
// more than one: a message saying what to do, and "Check again". Empty in
// the self test.
std::string disc_in_documents() {
    namespace fs = std::filesystem;
    const fs::path folder = qilin::host::ios::documents();
    for (;;) {
        std::vector<fs::path> found;
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = it->path().filename().string();
            std::string ext = it->path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
            // (Not "._" files: the Mac's resource forks, made by some copies.) An entry that can't be
            // looked at (a broken link) has an error of its own: in the listing's, it ended the
            // listing, and a disc image after it was never found.
            std::error_code entry_ec;
            if (name.empty() || name[0] == '.') continue;
            const bool image = it->is_regular_file(entry_ec) &&
                               (ext == ".iso" || ext == ".gcm" || ext == ".ciso" || ext == ".gcz" || ext == ".wia" || ext == ".rvz" || ext == ".tgc" ||
                                ext == ".zip" || ext == ".7z" || ext == ".gz" || ext == ".xz" || ext == ".zst" || ext == ".bz2" || ext == ".001");
            bool extracted = false;
            if (it->is_directory(entry_ec)) {
                if (const auto boot = qilin::disc::extracted_boot_path(it->path()))
                    extracted = fs::is_regular_file(*boot, entry_ec);
            }
            if (image || extracted) found.push_back(it->path());
        }
        std::sort(found.begin(), found.end());
        if (found.size() == 1) return found[0].string();
        std::string text;
        if (found.empty()) {
            text = std::string("No disc here yet. Put your ") + avf::game().title + " disc image or extracted folder (sys and files) in this app's folder. "
                   "The Mac app's \"Play on iPad\" copies it there; or use the Files app "
                   "(On My iPad, AV-Flipper). Then press Check again.";
        } else {
            text = "There's more than one disc in this app's folder:";
            for (const auto& f : found) text += " " + f.filename().string() + ",";
            text.back() = '.';
            text += " Leave only one there (the Files app: On My iPad, AV-Flipper), then press Check again.";
        }
        if (qilin::host::ios::self_test()) {
            std::fprintf(stderr, "QILIN_IOS_SELFTEST: no disc: %s\n", text.c_str());
            return {};
        }
        if (!qilin::host::ios::ask(found.empty() ? "No disc" : "More than one disc", text.c_str(), "Check again", "Quit")) {
            qilin::rt::flush_log();
            std::fflush(nullptr);
            std::_Exit(0);
        }
    }
}

std::string g_program, g_disc;
char* g_args[3];

}  // namespace

int main(int argc, char** argv) {
    name_program();
    g_ios_log = qilin::host::ios::start();
    avf::choose_menu_language(0);  // (until the settings are read)
    qilin::host::ios::set_words(avf::text::say);
    qilin::rt::on_fatal([](const char* message) { qilin::host::ios::show_fatal(message); });  // nobody sees the log: the message is shown too
    g_disc = disc_in_documents();
    if (qilin::host::ios::self_test()) {
        // What the game needs of the system before its window: the guest's
        // 4 GB of address space (rt::init's), MEM1 backed in it.
        qilin::rt::GuestMemory memory;
        if (memory.reserve() && memory.commit(0x80000000u, 24u << 20))
            std::fprintf(stderr, "QILIN_IOS_SELFTEST: guest memory: 4 GB reserved, MEM1 backed\n");
        else
            std::fprintf(stderr, "QILIN_IOS_SELFTEST: guest memory: can't reserve 4 GB of address space\n");
        qilin::host::ios::self_test_display();
    }
    g_program = argc > 0 && argv[0] ? argv[0] : avf::game().exe;
    g_args[0] = g_program.data(), g_args[1] = g_disc.data(), g_args[2] = nullptr;
    // The window, drawing and presenting on a stack as large as Windows gives
    // the desktop game's main thread (iOS gives it 1 MB). The guest's own
    // threads have 16 MB stacks of their own (threads.cpp).
    return qilin::host::ios::run_on_big_stack([](void*) {
        try {
            return run(2, g_args);
        } catch (const std::exception& e) {  // nothing may be thrown past the stack's switch
            qilin::rt::fatal(nullptr, "%s", e.what());
        } catch (...) {
            qilin::rt::fatal(nullptr, "an exception nobody caught");
        }
    }, nullptr, 16u << 20);
}
#endif

#if defined(QILIN_ANDROID)
int main(int argc, char** argv) {  // (SDL_main: SDL's Java side gives it the disc, GameActivity.getArguments)
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");  // the main loop parks the game and its sound in the background
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");        // the settings menu tapped and dragged as ImGui's mouse
    qilin::rt::on_fatal([](const char* message) {         // nobody sees the log: the message is shown too
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, avf::game().title, avf::text::say(message).c_str(), nullptr);
    });
    avf::choose_menu_language(0);  // (until the settings are read)
    // SDL's thread, which Java made, has a small stack: the window, drawing and presenting on a
    // thread of 16 MB, as Windows gives the desktop game's main thread (and threads.cpp the guest's).
    struct Start {
        int argc;
        char** argv;
        int result = 1;
    } start{argc, argv};
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) != 0) qilin::rt::fatal(nullptr, "can't initialise the game's thread attributes");
    const int sized = pthread_attr_setstacksize(&attr, 16u << 20);
    pthread_t thread;
    const int created = sized == 0 ? pthread_create(&thread, &attr, [](void* arg) -> void* {
        auto& s = *static_cast<Start*>(arg);
        try {
            // SDL's video started here: its video, events and every Vulkan window call stay on this thread.
            if (!SDL_Init(SDL_INIT_VIDEO)) qilin::rt::fatal(nullptr, "SDL can't start: %s", SDL_GetError());
            s.result = run(s.argc, s.argv);
        } catch (const std::exception& e) {
            qilin::rt::fatal(nullptr, "%s", e.what());
        } catch (...) {
            qilin::rt::fatal(nullptr, "an exception nobody caught");
        }
        return nullptr;
    }, &start) : sized;
    pthread_attr_destroy(&attr);
    if (created != 0) qilin::rt::fatal(nullptr, "can't start the game's thread (error %d)", created);
    if (pthread_join(thread, nullptr) != 0) qilin::rt::fatal(nullptr, "can't wait for the game's thread");
    return start.result;
}
#endif
