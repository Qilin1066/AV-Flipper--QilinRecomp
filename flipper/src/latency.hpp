// Development: a probe of the game's response time, from a press to the
// first picture presented that can show it (AVF_LATENCY).
//
// AVF_LATENCY=<game seconds>[:<button>] presses a D-pad direction (Down,
// then Up, so a menu's cursor goes back and forth; or the button named) on
// port 1 once a second from then on, each at a random moment of the host's
// clock, as a player's thumb would, for a fifth of a second. Each press is
// followed through the pipeline and logged:
//   sampled   the main thread's next look at the input (set_gc_pad)
//   read      the guest's PADRead that sees it (Mario Kart's pass read the
//             pads before it drew and calculated after, so the pass after it
//             was the first whose drawing could show it; AV-Flipper's
//             order isn't checked, and AVF_LATENCY_AHEAD changes the 2)
//   frame     that drawing's frame handed to the main thread (the recorder's)
//   drawn     the main thread has drawn it
//   presented the first picture presented that holds it (submitted: the
//             display's own wait to the screen comes after, a vblank at most
//             with vsync, and can't be seen without one)
// Every 20 presses, the averages and ranges. Without the variable, nothing.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "input.hpp"

namespace avf::latency {

bool enabled();
uint64_t now_ns();
// Main thread, as it sets port 1: the probe's press, from its moment on.
void sample(GcPad& pad, double game_seconds);
// Guest, PADRead: port 1's pad as the game reads it.
void pad_read(const GcPad& pad);
// Recorder: a frame handed over (its number from 1, in order).
void frame_handed(uint64_t number);
// Main thread: a frame taken and drawn; a picture presented, `newest` the
// number of the newest frame in it (blended or whole).
void frame_drawn(uint64_t number);
void waited_for_gpu(uint64_t ns);  // of that time, how long for the GPU (AVF_SLOW_FRAMES)
void presented(uint64_t newest);
// The dumps' pictures (AVF_DUMP), to check which picture first shows a press.
uint64_t pictures();
// AVF_LATENCY_CHECK=1 (offscreen): while a press is followed, each picture presented is
// read back and which of its 8x8 cells changed is logged, to see which first shows the
// press (the timings are then not the game's: read-backs take milliseconds).
bool checking();
void check_picture(std::span<const uint8_t> rgba, uint32_t width, uint32_t height);
// AVF_PICTURE_HASHES=1 (offscreen): every picture presented, read back and hashed into the log,
// to compare two runs' pictures byte for byte (slow: a read-back a picture).
bool hashing();
bool hashing_frames();  // also each frame's own picture (AVF_PICTURE_HASHES=shown: only those presented, half the read-backs)
void hash_picture(const std::vector<uint8_t>& rgba, double game_seconds, const char* what);

// AVF_SLOW_FRAMES=<ms>: each time two pictures are presented further apart than that, one line in
// the log says what the main thread did between them, so that a hitch has a name (the first 200).
// The main thread only: its work is marked with Timed, each mark's time less that of those within it.
enum class Part : uint8_t { kFence, kTextures, kImages, kBuffers, kPipelines, kGiveBack, kCopies, kWriting, kSubmit, kDrawing, kBetween, kPresent, kTargets, kCount };
bool following_slow();
double run_ms(uint64_t ns);  // now_ns() as ms since the first call of this: the clock of AVF_SLOW_FRAMES' lines
class Timed {
public:
    explicit Timed(Part part);
    ~Timed();
    Timed(const Timed&) = delete;
    Timed& operator=(const Timed&) = delete;

private:
    Part part_;
    Timed* outer_ = nullptr;
    uint64_t t0_ = 0, within_ = 0;  // (t0_ 0: not following)
};
// The picture has been chosen and goes to the display: until presented(), Part::kPresent.
void showing();

}  // namespace avf::latency
