// What the picture and frame-rate options need from inside the game.
//
// The picture's shape. The game's perspective setter (game_SetPerspective in a
// build's table: a field of view in r3, the aspect in f1, the near and far
// planes in f2 and f3) makes every camera's projection from the aspect it is
// given. Hor+ is that aspect times how much wider the picture is shown: the
// vertical field of view, the EFB and everything drawn flat stay as they are;
// the display stretches the frame, as a widescreen TV does an anamorphic
// picture, and hud.cpp puts the flat parts back in proportion. A game that
// keeps each camera's shape beside the camera is widened there instead, by its
// own hooks (game_ApplyCamera: games/supermonkeyball.cpp). One whose table has
// neither keeps its 4:3 picture, and the menu says so.
//
// The game's own shape is 4:3, unless it has a wide picture of its own and says so
// (set_own_shape: games/fzero_cameras.hpp): that one is drawn for 16:9, menus and all,
// and is shown so whatever the settings ask for; they widen it from there.
//
// A game may draw its 2D through the perspective projection too, with a
// screen-space matrix (game_ScreenSpaceMatrix) that undoes the aspect, so it
// lands on the same EFB pixels at any aspect: hud.cpp treats those draws as
// flat (screen_space below, by the tag of that matrix's load).
//
// Texture coordinates made from where each vertex is drawn on the screen
// (C_MTXLightPerspective, mostly for effects that read the copy of the frame
// behind them) are given the widened aspect as well: with the 4:3 one they read
// it further out from the middle than they are drawn.
//
// Which frames are shown wide is decided per frame from what it holds
// (hud.cpp): a frame with a perspective scene across the screen is; one
// without (menus, loading screens, movies) is shown 4:3, with any camera the
// setter widened in it narrowed back. So no game state says "in play".
//
// Threads: the settings arrive on the main thread (set_aspect); the game's
// thread reads the widening as it sets a camera up; the recorder (the GPU
// thread) tells each frame's shape by its serial (frame_shown), and the main
// thread looks it up as it takes the frame to draw (frame_taken). A change of
// setting may meet a frame whose cameras were set up before it: that one
// frame is shown at the new shape.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "enhance.hpp"
#include "build.hpp"
#include "hud.hpp"

namespace avf::enhance {

namespace rt = qilin::rt;
using rt::Cpu;

namespace {

// The wrapped functions, at the running build's places (looked up once: they run for every camera
// and effect).
uint32_t place(std::string_view name, uint32_t& cached) { return cached ? cached : (cached = build::at(name)); }
uint32_t g_set_perspective = 0, g_screen_texture = 0;
#define kSetPerspective place("game_SetPerspective", g_set_perspective)  // (fov r3, aspect f1, near f2, far f3)
#define kScreenTexture place("C_MTXLightPerspective", g_screen_texture)  // (out r3, fov f1, aspect f2, scale and offset f3-f6)
constexpr float kOriginal = 4.0f / 3.0f;           // the shape the unwidened frame is shown at

std::atomic<unsigned> g_distance{1};
std::atomic<float> g_wanted{1.0f};  // the settings' shape, over 4:3 (main thread)
std::atomic<float> g_own{1.0f};     // the game's own shape, over 4:3 (the game's thread)
std::atomic<float> g_shown{1.0f};   // the shape of the newest frame taken, over 4:3 (main thread)

// Each recorded frame's shape over 4:3, by serial (written by the recorder, read by the main thread,
// which takes frames at most a few behind).
constexpr unsigned kRing = 16;
struct Shown {
    std::atomic<uint64_t> serial{~0ull};
    std::atomic<float> shape{1.0f};
};
Shown g_ring[kRing];

void frame_shown(uint64_t serial, float widening) {
    Shown& s = g_ring[serial % kRing];
    s.serial.store(~0ull, std::memory_order_relaxed);
    s.shape.store(widening * g_own.load(std::memory_order_relaxed), std::memory_order_relaxed);
    s.serial.store(serial, std::memory_order_release);
}
// How many times wider than the game's own shape its cameras are asked to be.
float wanted() {
    const float w = g_wanted.load(std::memory_order_relaxed) / g_own.load(std::memory_order_relaxed);
    return w > 1.001f ? w : 1.0f;
}

void extend_depth(Cpu& c, unsigned reg) {
    const unsigned multiplier = g_distance.load(std::memory_order_relaxed);
    const float depth = float(c.ps0[reg]);
    const float extended = depth * float(multiplier);
    if (multiplier > 1 && depth > 0.0f && std::isfinite(extended))
        c.ps0[reg] = c.ps1[reg] = extended;
}

void set_perspective(Cpu& c) {
    extend_depth(c, 3);
    // Every caller loads f1 with lfs, which fills both halves; the setter reads ps0. At 4:3
    // nothing is touched.
    if (wanted() != 1.0f) c.ps0[1] = c.ps1[1] = widened(float(c.ps0[1]));
    rt::wrapped(kSetPerspective)(c);
}

// C_MTXLightPerspective: a camera's aspect in f2, widened as the setter's. (A game widened by its own
// hooks gives the camera's as it is by then.)
void screen_texture(Cpu& c) {
    if (wanted() != 1.0f && build::has("game_SetPerspective")) c.ps0[2] = c.ps1[2] = widened(float(c.ps0[2]));
    rt::wrapped(kScreenTexture)(c);
}

// The game's 2D through the perspective (game_ScreenSpaceMatrix): a matrix that takes screen pixels to
// the camera's view at a fixed depth. Its draws carry that call's tag (mtxtag.cpp).
bool screen_space(const gx::Draw& d) { return mtxtag::on_screen(gx::draw_tag(d)); }

const build::Native kWrappers[] = {
    {"game_SetPerspective", set_perspective, "the perspective setter (the cameras' aspect)"},
    {"C_MTXLightPerspective", screen_texture, "C_MTXLightPerspective (texture coordinates from the screen)"},
};

}  // namespace

bool aspect_supported() { return build::has("game_SetPerspective") || (build::has("game_ApplyCamera") && build::hand_described()); }
bool distance_supported() { return aspect_supported(); }
unsigned draw_distance() { return g_distance.load(std::memory_order_relaxed); }

float widened(float aspect) {
    const float w = wanted();
    return w == 1.0f ? aspect : aspect * w;
}

void set_draw_distance(unsigned multiplier) {
    g_distance.store(std::clamp(multiplier, 1u, 16u), std::memory_order_relaxed);
}

void set_aspect(float aspect, Hud hud) {
    g_wanted.store(std::clamp(aspect / kOriginal, 1.0f, 3.0f), std::memory_order_relaxed);  // 4:1 over 4:3 is 3
    hud::set_place(hud == Hud::edges ? hud::Place::edges : hud == Hud::middle ? hud::Place::middle : hud::Place::stretched);
    hud::set_widening_source(wanted);
    hud::set_shown_sink(frame_shown);
    hud::set_screen_space(screen_space);
    hud::set_follows_world(mtxtag::follows_world);
}

void frame_taken(uint64_t serial) {
    const Shown& s = g_ring[serial % kRing];
    if (s.serial.load(std::memory_order_acquire) != serial) return;  // (not placed: the shape before stands)
    g_shown.store(s.shape.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

float shown_aspect() { return kOriginal * g_shown.load(std::memory_order_relaxed); }
float widening() { return wanted(); }
float asked_shape() { return kOriginal * g_wanted.load(std::memory_order_relaxed); }
void set_own_shape(float aspect) {
    const float own = std::clamp(aspect / kOriginal, 1.0f, 3.0f);
    if (own == g_own.load(std::memory_order_relaxed)) return;
    g_own.store(own, std::memory_order_relaxed);
    hud::set_own_shape(own);
}
float own_shape() { return kOriginal * g_own.load(std::memory_order_relaxed); }
float picture_widening() { return std::max(g_wanted.load(std::memory_order_relaxed), g_own.load(std::memory_order_relaxed)); }

std::span<const rt::Provided> replacements() {
    static std::vector<rt::Provided> at;  // (the running build's addresses)
    if (!aspect_supported())  // (C_MTXLightPerspective's wrapper is provided all the same where the plan wraps it: it passes the aspect on)
        rt::log("no wider picture in %s: its cameras aren't described", std::string(build::current().disc_id).c_str());
    return build::resolve_hooks(kWrappers, at);
}

}  // namespace avf::enhance
