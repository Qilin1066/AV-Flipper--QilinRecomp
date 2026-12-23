// Enhancements that need the game itself changed (enhance.cpp): a picture wider
// than 4:3; frame rates above the game's own, which are the renderer's pictures
// between frames (interp.hpp) and need the tagged matrix loader in the build.
// The settings menu shows an option disabled, with why, while its *_supported()
// is false.
#pragma once

#include <cstdint>
#include <span>

#include "interp.hpp"
#include "qilin/rt/system.hpp"
#include "settings.hpp"

namespace avf::enhance {

// A picture `aspect` wide (width over height, 4:3 to 4:1): the game's cameras
// show more at the sides (Hor+: the vertical field of view stays) and the HUD
// is placed as `hud` says (hud.hpp). A frame with no 3D scene across the
// screen (menus, movies, loading) is shown 4:3. From the main thread, at start
// and whenever the settings change; cameras set up from then on take it.
// Only in a game whose description has its perspective setter (game_SetPerspective) or its
// cameras (game_ApplyCamera, with the game's own hooks).
bool aspect_supported();
void set_aspect(float aspect, Hud hud);
// How much further things are drawn (or drawn in full) than the game does: 1 to 16 times.
bool distance_supported();
void set_draw_distance(unsigned multiplier);
unsigned draw_distance();
// The main thread is about to draw recorded frame `serial` (gx::Frame::serial):
// shown_aspect() is that frame's shape from then on.
void frame_taken(uint64_t serial);
// The shape to show the newest frame taken at: the aspect asked for if it
// holds a 3D scene, else the game's own.
float shown_aspect();
// How many times wider than the game's own shape its cameras are asked to be (1 to 3).
float widening();
// The shape the settings ask for (width over height).
float asked_shape();
// The game's own shape: 4:3, unless it has a wide picture of its own and is drawing it (from its own
// hooks, on its thread). A frame that isn't widened is shown at it.
void set_own_shape(float aspect);
float own_shape();
// How many times wider than 4:3 a frame may be shown (1 to 3): the renderer's columns follow it.
float picture_widening();

// Frames a second above the game's own: `rate`, with the rate presents are
// made at in Hz (the display's refresh for FrameRate::display, 0: unknown;
// custom's own number). The game itself always runs at its own 59.94; display,
// custom and unlimited show pictures between its frames (interp.hpp, which
// this forwards to; main.cpp's loop presents them).
inline bool frame_rate_supported() { return interp::supported(); }
inline void set_frame_rate(FrameRate rate, double present_hz) { interp::set_frame_rate(rate, present_hz); }

// The wrappers of the game's perspective setter (game_SetPerspective: field of view r3, aspect
// f1, near f2, far f3) and of C_MTXLightPerspective (texture coordinates from the screen), for
// rt::provide, in this order, each where the build describes it (its plan wraps what it
// describes). Without the setter the picture stays 4:3 and the other passes the aspect on. A game's own visibility tests, which decide what is drawn at the sides,
// are its own hooks' (game.hpp).
std::span<const qilin::rt::Provided> replacements();

// For the tests: the aspect the setter's wrapper passes on for the game's `aspect`.
float widened(float aspect);

}  // namespace avf::enhance
