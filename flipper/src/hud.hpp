// A frame on a picture wider than the game drew it for (hud.cpp): whether it is
// shown wide at all (it holds a 3D scene across the screen), and if so its flat
// parts squeezed back to their own proportions about a point that depends on
// where they are; if not, any camera widened in it narrowed back. Only gx.hpp
// is needed, so the recorder's tests link it without the game's wrappers
// (enhance.cpp gives it the widening).
#pragma once

#include <cstdint>

#include "gx.hpp"

namespace avf::hud {

// Where flat parts go: kept at the nearer side of their view (a part in the
// middle third goes with the middle), all in the middle 4:3, or left stretched.
// The settings' Hud, in its order.
enum class Place : uint8_t { edges, middle, stretched };
void set_place(Place p);

// How many times wider than 4:3 the game's cameras are being set up (1:
// nothing to do). Asked once per frame, on the thread that records.
void set_widening_source(float (*source)());
// Told, for each frame placed, how many times wider than 4:3 it is to be shown
// (1 or the widening): with the frame's serial (gx::Frame::serial).
void set_shown_sink(void (*sink)(uint64_t serial, float widening));

// Whether a flat draw follows something in the 3D scene (a mark over an
// object, placed by the game at the 4:3 picture's pixels): such a part is
// squeezed about its view's middle, whatever the place, which puts it where
// what it marks is drawn. The recorder's matrix contexts answer this
// (interp.hpp's mtxtag::follows_world); without a source, nothing does.
void set_follows_world(bool (*source)(const gx::Frame&, const gx::Draw&));
// Whether a perspective draw is flat drawing in disguise: through a matrix that
// takes screen coordinates to the camera's view at a fixed depth (enhance.cpp: the
// game's 2D). Such draws are measured and squeezed as flat ones, and are no scene.
void set_screen_space(bool (*source)(const gx::Draw&));

// Whether the game widens its cameras' own shapes and nothing else (its hooks), so that any
// perspective drawing still of its viewport's shape in a widened picture is laid out on the 4:3
// screen: the HUD's 3D parts (a map, a counter), measured and squeezed as flat drawing. One in a
// viewport smaller than the screen either way (a map) is an inset: its viewport is placed.
void set_flat_cameras(bool on);
// The game's own shape over 4:3 (1 unless its picture is a wide one of its own): the shape a viewport of
// the whole screen, and a camera that isn't widened, are shown at (enhance::set_own_shape).
void set_own_shape(float over);
// Whether what is drawn under the whole screen, but in one player's side of a split one, is placed in
// that side: for a game that draws some of each player's marks so. Off unless a game asks.
void set_panes(bool on);
// How far apart the letters and words of one line may be, each a sprite, as a share of the view's width (0.03
// unless said, and never over twice their height). Other pieces of a line are 0.03 apart at most.
void set_line_gap(float share);
// How many times taller than another a piece of one line may be (any, unless said): a notice over
// the middle of a split screen crosses a player's line, and is no part of it.
void set_line_heights(float times);
// Whether what is drawn flat in perspective is a scene of its own now (the targets of a shooting game, which
// it aims at on the 4:3 screen, and their marks): it all stays about the view's middle, whatever the
// place, and only the orthographic parts are the HUD's.
void set_models_follow(bool on);
// Whether a part keeps its place whatever passes it: what is drawn about the view's very middle (a word
// falling past the score) doesn't take a group at one side with it, and a mark that runs along a bar (a power
// meter's) goes with the bar. A line of letters nearly as wide as the view, and the other lines of its text,
// go about the middle; a gauge at the view's side that such a notice comes near keeps its side. Off unless a
// game asks.
void set_own_places(bool on);
// Whether the flat parts must keep to each other now (a menu's, which its 3D characters stand in):
// placed at the edges, they are kept in the middle.
void set_together(bool on);
// Whether the game keeps whole pictures of its own (a texture copy of the whole frame) and draws
// them again (the picture behind a pause menu, a fade between two cameras). The parts of a frame kept
// are placed like any other's, and a frame that draws the picture of a wide one is wide.
void set_keeps_pictures(bool on);

// A finished frame, before it goes to the renderer: shown wide or not, and
// its draws placed for that. Returns the widening it is shown at.
float place(gx::Frame& frame);

// The HUD moved in from the screen's edges (the settings' custom placement):
// parts at a side of their view moved toward its middle by `across` of the
// view's width, and those also in its top or bottom third by `down` of its
// height (fractions, 0 to 0.25; 0, 0: where the game puts them). Only in
// frames holding a scene (play), at any shape (4:3 too).
void set_insets(float across, float down);
// The rule for that, in EFB pixels: the move (dx, dy) of a part spanning
// [x0, x1] and [y0, y1] in a view spanning [left, right] and [top, bottom];
// false if it stays (it fills the view's width, is in the middle third across,
// or reaches the middle from a side, as anchor_of keeps it about the middle).
bool inset_of(float left, float right, float top, float bottom, float x0, float x1, float y0, float y1, float across, float down,
              float& dx, float& dy);

// The rule itself, in EFB pixels: where a part spanning [x0, x1] in a view
// spanning [left, right] is squeezed about; false if it's left as it is (it
// fills the view's width, or the HUD is stretched and it marks nothing in the scene).
bool anchor_of(Place p, float left, float right, float x0, float x1, bool follows_world, float& anchor);

// A perspective projection whose x scale is `p00` and y scale `p11`, drawn in a
// viewport `width` by `height`: whether it is a camera the perspective setter
// widened by `widening` (its aspect nearer the viewport's times the widening
// than the viewport's own).
bool was_widened(float p00, float p11, float width, float height, float widening);
// Whether what is drawn through such a perspective projection, its matrix's load tagged `tag`, may be placed as
// a flat part: by its primitives, joined into draws as they come (the recorder keeps no run of those).
bool by_primitives(uint32_t tag, float p00, float p11, float width, float height);

}  // namespace avf::hud
