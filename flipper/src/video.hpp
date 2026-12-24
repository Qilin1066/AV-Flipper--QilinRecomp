// Frames from the guest to the window (video.cpp). VI hands one over at each
// retrace; the main thread shows the newest.
#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace avf {

// From the guest's side (vi.cpp): the frame buffer shown from this retrace on.
// `xfb` is a guest address, `width` and `height` the frame buffer's size; 0
// shows black.
void show_frame(uint32_t xfb, uint32_t width, uint32_t height);

// From the main thread: if VI has shown a frame newer than `*sequence` (wait
// up to `timeout_ms`), the frame buffer's guest address and size.
bool take_xfb(uint64_t* sequence, unsigned timeout_ms, uint32_t& xfb, uint32_t& width, uint32_t& height);
// From any thread: the number of frames VI has shown, as take_xfb's `*sequence` counts them (a
// waiter compares it with its own without the lock).
uint64_t xfb_sequence();

// From the main thread: wait up to `timeout_ms` for a frame newer than
// `*sequence`; if one came, convert it to RGBA8 and return true.
bool take_frame(uint64_t* sequence, unsigned timeout_ms, std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height);

// From any thread: the frame buffers the game has handed VI
// (VISetNextFrameBuffer), one per frame it draws. Scripted input (main.cpp) is
// timed by it, so it lands at the same point of the game however fast the
// host draws: the game waits for the GPU, so on a slow one its frames, not
// the clock, measure its progress.
uint32_t frame_count();
// From any thread (the watchdog): at the next retrace, what each guest thread waits on and the
// drive's state go to the log, from the game's own thread where they can be read.
void request_stuck_report();

// Whether the mode shown is PAL's, with 50 fields a second, and so the game's own rate: only a European
// build's (vi.cpp sets it as the mode changes; EuRGB60 is 59.94, as NTSC). Any thread.
inline std::atomic<bool> g_at_50{false};
inline bool at_50() { return g_at_50.load(std::memory_order_relaxed); }
inline double game_hz() { return at_50() ? 50.0 : 60000.0 / 1001.0; }
inline double tick_ns() { return 1e9 / game_hz(); }
// The rate as a player says it, 60 or 50, and one frame in whole milliseconds.
inline unsigned game_rate() { return at_50() ? 50 : 60; }
inline unsigned tick_ms() { return at_50() ? 20 : 17; }
// Whether a refresh is faster than the game draws, so that pictures between its frames can be seen.
inline bool faster_than_game(double hz) { return hz > double(game_rate()) + 0.5; }

// From the main thread: the retrace rate, num/den Hz (the NTSC console's
// 60000/1001 until set). Set to the display's own refresh when that is within
// half a percent of 60 Hz (or of a multiple of it), the game's frames then
// land one per refresh (or every second one...) instead of drifting against
// it, which repeats or drops a frame every few seconds. 0 for either: back to
// the console's own 59.94 Hz. With PAL's 50 the same, of 50 Hz. `at50`: which of the two it is for; one
// for the other, the mode having changed meanwhile, is dropped.
void set_retrace_rate(uint32_t num, uint32_t den, bool at50);
// From the main thread: run the retraces this much faster (or slower, below 1;
// held within 1%), on top of the rate: vblank steering nudges the phase with it.
void set_retrace_speed(double speed);
// When the next retrace comes, on the steady clock (ns since its epoch); 0 before VIInit.
uint64_t next_retrace_ns();

}  // namespace avf
