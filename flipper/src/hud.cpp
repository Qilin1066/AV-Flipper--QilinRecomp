// A frame's shape and the HUD's place on a widened picture. The game's cameras
// are widened (enhance.cpp) and its 640x480 frame is shown stretched; the 3D
// comes out right, and whatever is drawn flat (an orthographic projection, or
// the game's own 2D: a perspective one through a screen-space matrix, which
// lands on the same pixels whatever the aspect) is too wide by the same factor.
// A flat draw is squeezed across by k = 1/widening about an anchor, through a
// copy of its state's projection that only it uses: row 0 becomes k row 0 +
// anchor (1 - k) row 3, so x' = k x + anchor (1 - k) w in clip space (w is 1 in
// an orthographic projection).
//
// Which frames are wide: those holding a scene, perspective drawing whose
// viewports reach across nine tenths of the frame (one camera, or split
// screen's views side by side), each viewport at least two fifths of the
// frame both ways (the shadows' 128x128 frustum doesn't count). Any other
// frame (menus, loading screens, movies, a menu's model in a small window) is
// shown 4:3, and a camera the perspective setter widened in it is narrowed
// back the same way, its projection's first row times the widening.
//
// What's left alone: draws that fill their view's width (fades, wipes, the
// screen effects' quads, letterbox bars, backgrounds: nine tenths or more),
// and draws a later texture copy of the frame reads back (an effect's work
// area, not the HUD).
//
// A view is the draw's viewport cut by its scissor box, so a player's HUD in
// a half or a quarter of the screen keeps to it. A small scissor is a clip,
// not a view (a 2D layout scissoring a pane to its box): such a draw is
// measured against the view it lies in (a port: a scissor covering most of
// its viewport both ways, from any draw of the frame), only its part inside
// the clip counts, and the clip is squeezed with it.
//
// Draws on one line (most of their height shared, no more than 3% of the
// view's width apart) are one part and move together, so a line of text or
// an icon and its number aren't pulled apart.
//
// The HUD moved in from the screen's edges (the settings' custom placement,
// as Simpsons Road Rage QilinRecomp has it): in a frame holding a scene, at
// the game's own shape or widened, a part at a side of its view (not reaching
// its middle) is moved toward the middle by a share of the view's width, and
// one also in the top or bottom third by a share of its height, through the
// same copy of the projection (a translation added to rows 0 and 1).
#include "hud.hpp"
#include "kept_geometry.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <utility>
#include <vector>

namespace avf::hud {
namespace {

std::atomic<Place> g_place{Place::edges};
std::atomic<float> g_inset_across{0.0f}, g_inset_down{0.0f};  // fractions of the view (set_insets)
// Set on the main thread (enhance.cpp's set_aspect, whenever the settings change), read on the
// recording thread at each frame's end: atomic.
std::atomic<float (*)()> g_widening{nullptr};
std::atomic<void (*)(uint64_t, float)> g_shown{nullptr};
std::atomic<bool (*)(const gx::Frame&, const gx::Draw&)> g_follows{nullptr};
std::atomic<bool (*)(const gx::Draw&)> g_screen{nullptr};
std::atomic<bool> g_flat_cameras{false};  // set_flat_cameras
std::atomic<float> g_own{1.0f};  // set_own_shape
// Drawn flat: an orthographic projection, or a perspective one through a screen-space matrix, or
// (set_flat_cameras) one that isn't widened on a picture `w` times wider.
bool flat(const gx::State& s, const gx::Draw& d, float w) {
    if (s.projection[3][3] == 1.0f) return true;
    if (const auto screen = g_screen.load(std::memory_order_relaxed); screen && screen(d)) return true;
    return w > 1.001f && g_flat_cameras.load(std::memory_order_relaxed) &&
           !was_widened(s.projection[0][0], s.projection[1][1], d.viewport[2] * g_own.load(std::memory_order_relaxed), d.viewport[3], w);
}

constexpr float kFills = 0.9f;     // of the view's width: not a part of the HUD
constexpr float kTouches = 0.03f;  // of the view's width: draws this near each other are one thing
std::atomic<float> g_line_gap{kTouches};  // set_line_gap
std::atomic<float> g_line_heights{1e9f};  // set_line_heights
std::atomic<bool> g_models_follow{false};  // set_models_follow
std::atomic<bool> g_own_places{false};  // set_own_places
std::atomic<bool> g_together{false};  // set_together
std::atomic<bool> g_keeps_pictures{false};  // set_keeps_pictures
std::atomic<bool> g_panes{false};  // set_panes
constexpr float kReaches = 0.05f;  // of the view's width: a part this near the middle reaches it
constexpr float kPort = 0.45f;     // of the viewport, both ways: a scissor this large bounds a view (a quarter is 0.498)

// A state made from another for some of its draws, added to the frame: its info (the matrices it
// holds and its view, for pictures between frames) is that one's. Returns its index.
uint32_t push_like(gx::Frame& f, const gx::State& s, uint32_t from) {
    const uint32_t to = uint32_t(f.states.size());
    f.states.push(s);
    if (f.state_info.size() == to && from < to) {
        const gx::StateInfo info = f.state_info[from];
        f.state_info.push_back(info);
    }
    return to;
}

// Of a draw's state only its parts read here are taken: a state is 5 KB, and a frame has thousands.
// The projection, and the terms its picture's flips are told by.
void projection_of(const gx::Frame& f, uint32_t state, gx::State& s) {
    static_assert(offsetof(gx::State, pixel_center) == offsetof(gx::State, projection) + sizeof(gx::State::projection));
    f.states.read(state, offsetof(gx::State, projection), sizeof s.projection + sizeof s.pixel_center, reinterpret_cast<uint8_t*>(&s) + offsetof(gx::State, projection));
}
// The position matrices (extent).
void matrices_of(const gx::Frame& f, uint32_t state, gx::State& s) { f.states.read(state, offsetof(gx::State, posmtx), sizeof s.posmtx, s.posmtx); }

struct Box {
    float x0, y0, x1, y1;  // EFB pixels
};

// The draw's viewport, and that cut by its scissor box.
Box viewport_of(const gx::Draw& d) {
    const float x = d.viewport[0], y = d.viewport[1], w = d.viewport[2], h = d.viewport[3];
    return {std::min(x, x + w), std::min(y, y + h), std::max(x, x + w), std::max(y, y + h)};
}
Box cut(const Box& v, const gx::Draw& d) {
    return {std::max(v.x0, float(d.scissor[0])), std::max(v.y0, float(d.scissor[1])), std::min(v.x1, float(d.scissor[0] + d.scissor[2])),
            std::min(v.y1, float(d.scissor[1] + d.scissor[3]))};
}
// Whether the draw's scissor bounds a view (the screen, a half, a quarter) rather than clipping a pane.
bool is_port(const gx::Draw& d) {
    const Box v = viewport_of(d);
    return float(d.scissor[2]) >= kPort * (v.x1 - v.x0) && float(d.scissor[3]) >= kPort * (v.y1 - v.y0);
}

struct Flat {
    uint32_t draw;
    float left, right;     // the view, EFB pixels
    float top, bottom;
    float x0, x1, y0, y1;  // the draw's extent (inside its clip), EFB pixels
    float sign;            // the vertex shader's flip of x (the viewport's width negative)
    float flip;            // and of y (as the extent's y is found)
    bool follows;
    bool clip;             // its scissor clips a pane: squeezed with it
    bool inset;            // a picture in a viewport of its own (a map): the viewport is what is placed
    bool text;             // a line of letters nearly as wide as the view, in one draw (row_of_letters)
    bool row;              // a line of letters in one draw, whatever its width
    bool fills;            // all across its player's side of a split screen (set_panes)
};
constexpr float kLetter = 0.1f;   // of the view's width: a letter's at most
constexpr float kSide = 0.2f;     // of the view's width: what is by its side
constexpr float kNotice = 0.06f;  // of its height: a notice's letters at least
constexpr float kMargin = 0.005f;  // of the view's width: what ends this far inside its sides isn't a band across it
bool inside(float x0, float x1, float left, float right) {
    const float margin = kMargin * (right - left);
    return x0 >= left + margin && x1 <= right - margin;
}

// The extent of a draw's vertices as the vertex shader places them.
template <class V>
void extent(const gx::Frame& f, const gx::Draw& d, const gx::State& s, const V* v, float lo[2], float hi[2]) {
    const auto one = [&](const V& p) {
        const uint32_t row = gx::vertex_matrices(d, p)[0] & 63u;
        float view[4] = {0, 0, 0, 1};
        for (unsigned k = 0; k < 3; ++k) {
            const float* m = s.posmtx[std::min(row + k, 63u)];
            view[k] = m[0] * p.pos[0] + m[1] * p.pos[1] + m[2] * p.pos[2] + m[3];
        }
        const float* q = s.projection[3];  // w: 1 in an orthographic projection; a screen-space draw's is its depth
        const float w = q[0] * view[0] + q[1] * view[1] + q[2] * view[2] + q[3];
        if (!(w > 0)) return;
        for (unsigned a = 0; a < 2; ++a) {
            const float* r = s.projection[a];
            const float c = (r[0] * view[0] + r[1] * view[1] + r[2] * view[2] + r[3]) / w;
            lo[a] = std::min(lo[a], c), hi[a] = std::max(hi[a], c);
        }
    };
    if (d.direct)
        for (uint32_t i = 0; i < d.index_count; ++i) one(v[d.first_index + i]);
    else {
        const uint32_t* const ix = gx::indices_of(f, d) + d.first_index;
        for (uint32_t i = 0; i < d.index_count; ++i) one(v[ix[i]]);
    }
}

}  // namespace

void set_place(Place p) { g_place.store(p, std::memory_order_relaxed); }
void set_insets(float across, float down) {
    g_inset_across.store(std::clamp(across, 0.0f, 0.25f), std::memory_order_relaxed);
    g_inset_down.store(std::clamp(down, 0.0f, 0.25f), std::memory_order_relaxed);
}

bool inset_of(float left, float right, float top, float bottom, float x0, float x1, float y0, float y1, float across, float down,
              float& dx, float& dy) {
    dx = dy = 0;
    const float width = right - left, height = bottom - top;
    if (!(width > 0) || !(height > 0) || !(across > 0 || down > 0)) return false;
    if (std::min(x1, right) - std::max(x0, left) >= kFills * width) return false;
    const float centre = 0.5f * (x0 + x1), middle = 0.5f * (left + right), reach = kReaches * width;
    // At a side, and not reaching the middle (anchor_of keeps such a part about the middle).
    if (centre < left + width / 3 && x1 < middle - reach) dx = across * width;
    else if (centre > right - width / 3 && x0 > middle + reach) dx = -across * width;
    else return false;
    const float level = 0.5f * (y0 + y1);
    if (level < top + height / 3) dy = down * height;
    else if (level > bottom - height / 3) dy = -down * height;
    return dx != 0 || dy != 0;
}
bool by_primitives(uint32_t tag, float p00, float p11, float width, float height) {
    static gx::Draw probe{};  // (the recorder's thread alone asks)
    probe.tag = tag;
    if (const auto screen = g_screen.load(std::memory_order_relaxed); tag && screen && screen(probe)) return true;
    if (!g_flat_cameras.load(std::memory_order_relaxed)) return false;
    const auto widening = g_widening.load(std::memory_order_relaxed);
    const float w = widening ? widening() : 1.0f;
    return w > 1.001f && !was_widened(p00, p11, width * g_own.load(std::memory_order_relaxed), height, w);
}
void set_widening_source(float (*source)()) { g_widening.store(source, std::memory_order_relaxed); }
void set_shown_sink(void (*sink)(uint64_t, float)) { g_shown.store(sink, std::memory_order_relaxed); }
void set_follows_world(bool (*source)(const gx::Frame&, const gx::Draw&)) { g_follows.store(source, std::memory_order_relaxed); }
void set_screen_space(bool (*source)(const gx::Draw&)) { g_screen.store(source, std::memory_order_relaxed); }
void set_line_gap(float share) { g_line_gap.store(share, std::memory_order_relaxed); }
void set_models_follow(bool on) { g_models_follow.store(on, std::memory_order_relaxed); }
void set_line_heights(float times) { g_line_heights.store(times, std::memory_order_relaxed); }
void set_own_places(bool on) { g_own_places.store(on, std::memory_order_relaxed); }
void set_together(bool on) { g_together.store(on, std::memory_order_relaxed); }
void set_keeps_pictures(bool on) { g_keeps_pictures.store(on, std::memory_order_relaxed); }
void set_panes(bool on) { g_panes.store(on, std::memory_order_relaxed); }
void set_own_shape(float over) { g_own.store(over, std::memory_order_relaxed); }
void set_flat_cameras(bool on) { g_flat_cameras.store(on, std::memory_order_relaxed); }

bool anchor_of(Place p, float left, float right, float x0, float x1, bool follows_world, float& anchor) {
    const float width = right - left;
    if (!(width > 0)) return false;
    if (std::min(x1, right) - std::max(x0, left) >= kFills * width) return false;
    const float centre = 0.5f * (x0 + x1), middle = 0.5f * (left + right), reach = kReaches * width;
    // A mark over something in the scene (the lock-on cursor): the game places it at the 4:3
    // picture's pixels about the view's middle, where what it marks is drawn at 4:3. Squeezed
    // about the middle it lands where that is drawn on the wider picture, at its own proportions,
    // whatever the HUD's place (stretched or about its own centre, it stood off its target).
    if (follows_world) {
        anchor = middle;
        return true;
    }
    if (p == Place::stretched) return false;
    if (p == Place::middle) anchor = middle;
    // Mostly at a side but reaching the view's middle (Mario Kart's countdown: speed lines trail its number
    // from the left to the middle): about the middle, so the inner end stays where it was drawn and
    // what it leads to (the number: perspective, never squeezed) keeps it. Pulled to the edge, the
    // lines were left as stray bands across the view.
    else if (centre < left + width / 3) anchor = x1 >= middle - reach ? middle : left;
    else if (centre > right - width / 3) anchor = x0 <= middle + reach ? middle : right;
    // In the middle third: about the view's middle, so what is laid out around it stays
    // together. About each part's own centre, parts kept their stretched places and drifted
    // apart (Mario Kart's end-of-race menu: its stars, each with its trail, stood far out from the text).
    else anchor = middle;
    return true;
}

bool was_widened(float p00, float p11, float width, float height, float widening) {
    if (!(p00 != 0) || !(height != 0) || !(width != 0)) return false;
    const float drawn = std::fabs(p11 / p00), port = std::fabs(width / height);  // aspects: the projection's, the viewport's
    return std::fabs(std::log(drawn / (port * widening))) < std::fabs(std::log(drawn / port));
}

namespace {

// The frame's size: its copy to the frame buffer's source (else the console's 640x480).
void frame_size(const gx::Frame& f, float& width, float& height) {
    width = 640.0f, height = 480.0f;
    for (const gx::Copy& c : f.copies)
        if (c.to_xfb && c.src[2] > 0 && c.src[3] > 0) width = float(c.src[2]), height = float(c.src[3]);
}

// Whether a copy keeps the whole picture, for a game that does so (set_keeps_pictures).
bool keeps_picture(const gx::Copy& c, float width, float height) {
    return g_keeps_pictures.load(std::memory_order_relaxed) && !c.to_xfb && !c.from_depth && float(c.src[2]) >= kFills * width &&
           float(c.src[3]) >= kFills * height;
}

// The textures that hold a wide frame's picture, the last few (the recording thread's).
struct Kept {
    static constexpr size_t kMost = 8;
    std::vector<int32_t> wide;
    // Whether the frame draws one of them.
    bool drawn(const gx::Frame& f) const {
        if (wide.empty()) return false;
        return std::any_of(f.draws.begin(), f.draws.end(), [&](const gx::Draw& d) {
            return std::any_of(std::begin(d.textures), std::end(d.textures),
                               [&](int32_t t) { return t >= 0 && std::find(wide.begin(), wide.end(), t) != wide.end(); });
        });
    }
    // The pictures this frame kept, and whether it is wide.
    void note(const gx::Frame& f, bool is_wide) {
        float width, height;
        frame_size(f, width, height);
        for (const gx::Copy& c : f.copies) {
            if (!keeps_picture(c, width, height)) continue;
            std::erase(wide, c.texture);
            if (!is_wide) continue;
            if (wide.size() == kMost) wide.erase(wide.begin());
            wide.push_back(c.texture);
        }
    }
};

// Whether the frame holds a scene: perspective drawing whose viewports, each two fifths of the
// frame both ways or more, reach across nine tenths of its width.
bool has_scene(const gx::Frame& f, float w) {
    float width, height;
    frame_size(f, width, height);
    float lo = 1e30f, hi = -1e30f;
    thread_local gx::State s;
    uint32_t s_at = ~0u;
    for (const gx::Draw& d : f.draws) {
        const float vw = std::fabs(d.viewport[2]), vh = std::fabs(d.viewport[3]);
        if (vw < 0.4f * width || vh < 0.4f * height) continue;
        const float x0 = std::min(d.viewport[0], d.viewport[0] + d.viewport[2]);
        if (x0 >= lo && x0 + vw <= hi) continue;  // (inside what's found: no need to look at its state)
        if (d.state != s_at) projection_of(f, d.state, s), s_at = d.state;
        if (flat(s, d, w)) continue;
        lo = std::min(lo, x0), hi = std::max(hi, x0 + vw);
        if (hi - lo >= 0.9f * width) return true;
    }
    return false;
}

// A frame shown 4:3: each camera the perspective setter widened in it narrowed back (a copy of
// its state with the projection's first row times the widening).
void narrow(gx::Frame& f, float w) {
    struct Made {
        uint32_t from, to;
    };
    thread_local std::vector<Made> made;
    made.clear();
    thread_local gx::State s;
    uint32_t s_at = ~0u;
    for (gx::Draw& d : f.draws) {
        const auto same = std::find_if(made.begin(), made.end(), [&](const Made& m) { return m.from == d.state; });
        if (same != made.end()) {
            d.state = same->to;
            continue;
        }
        if (d.state != s_at) projection_of(f, d.state, s), s_at = d.state;
        if (flat(s, d, 1.0f) || !was_widened(s.projection[0][0], s.projection[1][1], d.viewport[2] * g_own.load(std::memory_order_relaxed), d.viewport[3], w)) continue;
        gx::State narrowed = f.states[d.state];
        for (unsigned c = 0; c < 4; ++c) narrowed.projection[0][c] *= w;
        const uint32_t to = push_like(f, narrowed, d.state);
        made.push_back({d.state, to});
        d.state = to;
    }
}

void extent(const gx::Frame& f, const gx::Draw& d, const gx::State& s, float lo[2], float hi[2]) {
    gx::with_vertices(f, d, [&](const auto* v) { extent(f, d, s, v, lo, hi); });
}

// (set_own_places) A flat draw whose triangles, in their order, lie in places far apart is made a draw
// for each: pieces drawn one after the other with one picture are one draw (recorder.cpp joins them),
// a ball beside a score and the same ball in a notice below. Where the screen is split down its middle
// (`split`: the views at the right) also one with a word in each half, farther apart than two letters of a line are.
void part_draws(gx::Frame& f, const std::vector<Box>& split) {
    constexpr float kFar = 0.25f;           // of the view, either way: between the pieces
    constexpr uint32_t kMost = 6 * 64;      // indices: a longer draw is a picture of its own
    thread_local gx::State s;
    uint32_t s_at = ~0u;
    for (size_t pi = 0; pi < f.packets.size(); ++pi) {
        if (f.packets[pi].kind != gx::Packet::kDraw) continue;
        const uint32_t at = f.packets[pi].index;
        gx::Draw one = f.draws[at];
        if (one.pipeline.topology != 0 || one.direct || one.index_count < 6 || one.index_count > kMost) continue;
        if (one.state != s_at) {
            projection_of(f, one.state, s), s_at = one.state;
            if (s.projection[3][3] == 1.0f) matrices_of(f, one.state, s);
        }
        if (s.projection[3][3] != 1.0f) continue;  // (orthographic ones alone)
        const uint32_t first = one.first_index, count = one.index_count;
        one.index_count = 3;
        float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};  // of the piece so far
        for (uint32_t i = 0; i + 3 <= count; i += 3) {
            float tlo[2] = {1e30f, 1e30f}, thi[2] = {-1e30f, -1e30f};
            one.first_index = first + i;
            extent(f, one, s, tlo, thi);
            const auto apart = [&](unsigned a) { return std::max(tlo[a], lo[a]) - std::min(thi[a], hi[a]) > 2 * kFar; };  // (clip space is 2 across)
            const float high = std::max(hi[1], thi[1]) - std::min(lo[1], tlo[1]);
            const auto split_there = [&] {  // (with three players, only the lower half of the screen is)
                const float flip = s.pixel_center[1] < 0 ? 1.0f : -1.0f, middle = 0.5f * (std::max(hi[1], thi[1]) + std::min(lo[1], tlo[1]));
                const float y = one.viewport[1] + (1 - flip * middle) * 0.5f * one.viewport[3];
                return std::any_of(split.begin(), split.end(), [&](const Box& b) { return b.y0 <= y && y <= b.y1; });
            };
            const bool halves = !split.empty() && std::max(tlo[0], lo[0]) >= 0 && std::min(thi[0], hi[0]) <= 0 &&
                                (std::max(tlo[0], lo[0]) - std::min(thi[0], hi[0])) * std::fabs(one.viewport[2]) > 1.5f * high * std::fabs(one.viewport[3]) && split_there();
            if (i > 0 && hi[0] >= lo[0] && thi[0] >= tlo[0] && (apart(0) || apart(1) || halves)) {
                // The rest becomes the next packet, looked at in its turn.
                gx::Draw rest = f.draws[at];
                rest.first_index = first + i, rest.index_count = count - i;
                f.draws[at].index_count = i;
                f.packets.insert(f.packets.begin() + ptrdiff_t(pi) + 1, {gx::Packet::kDraw, uint32_t(f.draws.size())});
                f.draws.push_back(rest);
                if (f.z_at > int32_t(pi)) ++f.z_at;
                break;
            }
            for (unsigned a = 0; a < 2; ++a) lo[a] = std::min(lo[a], tlo[a]), hi[a] = std::max(hi[a], thi[a]);
        }
    }
}

// (set_own_places) Whether a draw is one line of letters: four quads or more, each a letter wide, of like
// heights and side by side. The view is `width` pixels wide.
bool row_of_letters(const gx::Frame& f, gx::Draw one, const gx::State& s, float width) {
    constexpr uint32_t kMost = 6 * 64;  // indices
    const uint32_t first = one.first_index, count = one.index_count;
    if (one.pipeline.topology != 0 || one.direct || s.projection[3][3] != 1.0f || count < 6 * 4 || count > kMost || count % 6 != 0) return false;
    const float across = 0.5f * std::fabs(one.viewport[2]);  // pixels in one of clip space
    one.index_count = 6;
    float top = 1e30f, bottom = -1e30f, high = 0;
    for (uint32_t at = 0; at < count; at += 6) {
        one.first_index = first + at;
        float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
        extent(f, one, s, lo, hi);
        if (!(hi[0] >= lo[0]) || (hi[0] - lo[0]) * across > kLetter * width) return false;
        top = std::min(top, lo[1]), bottom = std::max(bottom, hi[1]), high = std::max(high, hi[1] - lo[1]);
    }
    return bottom - top <= 1.5f * high;
}

// The flat parts placed: squeezed back to their proportions on a picture `w` times wider than the
// game drew it for (1: not widened), and moved in by the insets (fractions of the view).
void squeeze(gx::Frame& f, float w, Place p, float across, float down) {
    const bool own_places = g_own_places.load(std::memory_order_relaxed);
    if (own_places && p == Place::edges) {
        float width, height;
        frame_size(f, width, height);
        thread_local std::vector<Box> split;
        split.clear();
        if (g_panes.load(std::memory_order_relaxed))
            for (const gx::Draw& d : f.draws) {
                const Box b = cut(viewport_of(d), d);
                if (!is_port(d) || !(std::fabs(b.x0 - 0.5f * width) <= 0.02f * width) || !(b.x1 >= 0.98f * width)) continue;
                if (std::none_of(split.begin(), split.end(), [&](const Box& q) { return q.y0 == b.y0 && q.y1 == b.y1; })) split.push_back(b);
            }
        part_draws(f, split);
    }

    float frame_width, frame_height;
    frame_size(f, frame_width, frame_height);
    // The frame's views: what any draw's scissor bounds when it covers most of its viewport. And its
    // texture copies: what an earlier draw put where one reads is something's work area, not the HUD.
    struct Read {
        uint32_t packet;
        Box from;
    };
    thread_local std::vector<Box> ports;
    thread_local std::vector<Read> reads;
    ports.clear(), reads.clear();
    for (uint32_t pi = 0; pi < f.packets.size(); ++pi) {
        const gx::Packet& pk = f.packets[pi];
        if (pk.kind == gx::Packet::kCopy) {
            const gx::Copy& c = f.copies[pk.index];
            if (!c.to_xfb && !c.from_depth && !keeps_picture(c, frame_width, frame_height))
                reads.push_back({pi, {float(c.src[0]), float(c.src[1]), float(c.src[0] + c.src[2]), float(c.src[1] + c.src[3])}});
        }
        if (pk.kind != gx::Packet::kDraw) continue;
        const gx::Draw& d = f.draws[pk.index];
        if (!is_port(d)) continue;
        const Box b = cut(viewport_of(d), d);
        if (!(b.x1 > b.x0) || !(b.y1 > b.y0)) continue;
        if (std::none_of(ports.begin(), ports.end(), [&](const Box& q) { return q.x0 == b.x0 && q.y0 == b.y0 && q.x1 == b.x1 && q.y1 == b.y1; }))
            ports.push_back(b);
    }

    const auto follows = g_follows.load(std::memory_order_relaxed);
    const bool models_follow = g_models_follow.load(std::memory_order_relaxed);
    thread_local std::vector<Flat> flats;
    flats.clear();
    thread_local gx::State s;  // the draw's state (the frame keeps them as blocks)
    uint32_t s_at = ~0u, matrices_at = ~0u;
    for (uint32_t pi = 0; pi < f.packets.size(); ++pi) {
        if (f.packets[pi].kind != gx::Packet::kDraw) continue;
        const gx::Draw& d = f.draws[f.packets[pi].index];
        if (d.state != s_at) projection_of(f, d.state, s), s_at = d.state;
        if (!flat(s, d, w) || d.index_count == 0) continue;  // perspective: the cameras' business
        // An inset: a perspective picture in a viewport of its own (its extent is the viewport's).
        const bool inset = s.projection[3][3] != 1.0f && (std::fabs(d.viewport[2]) < kFills * frame_width || std::fabs(d.viewport[3]) < kFills * frame_height);
        float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
        if (inset) lo[0] = lo[1] = -1, hi[0] = hi[1] = 1;
        else {
            if (d.state != matrices_at) matrices_of(f, d.state, s), matrices_at = d.state;
            extent(f, d, s, lo, hi);
        }
        if (!std::isfinite(lo[0]) || !std::isfinite(hi[0])) continue;
        Flat fl{};
        fl.draw = f.packets[pi].index;
        fl.sign = s.pixel_center[0] < 0 ? -1.0f : 1.0f;
        const float vx = d.viewport[0], vw = d.viewport[2];
        const float a = vx + (fl.sign * lo[0] + 1) * 0.5f * vw, b = vx + (fl.sign * hi[0] + 1) * 0.5f * vw;
        fl.x0 = std::min(a, b), fl.x1 = std::max(a, b);
        fl.flip = s.pixel_center[1] < 0 ? 1.0f : -1.0f;  // (the shader's, then Vulkan's y down)
        const float ya = d.viewport[1] + (1 - fl.flip * lo[1]) * 0.5f * d.viewport[3], yb = d.viewport[1] + (1 - fl.flip * hi[1]) * 0.5f * d.viewport[3];
        fl.y0 = std::min(ya, yb), fl.y1 = std::max(ya, yb);
        fl.inset = inset;
        fl.clip = !inset && !is_port(d);
        Box view = cut(viewport_of(d), d);
        if (fl.clip || inset) {  // what shows of the draw is inside it
            fl.x0 = std::max(fl.x0, view.x0), fl.x1 = std::min(fl.x1, view.x1);
            fl.y0 = std::max(fl.y0, view.y0), fl.y1 = std::min(fl.y1, view.y1);
            if (!(fl.x1 > fl.x0) || !(fl.y1 > fl.y0)) continue;  // nothing of it shows
        }
        if (inset) {
            view = {0, 0, frame_width, frame_height};
        } else if (fl.clip) {
            // A pane's clip: its view is the smallest port holding the clip's centre (else its viewport).
            const float cx = 0.5f * (view.x0 + view.x1), cy = 0.5f * (view.y0 + view.y1);
            Box in = viewport_of(d);
            float area = 1e30f;
            for (const Box& q : ports)
                if (q.x0 <= cx && cx <= q.x1 && q.y0 <= cy && cy <= q.y1 && (q.x1 - q.x0) * (q.y1 - q.y0) < area)
                    in = q, area = (q.x1 - q.x0) * (q.y1 - q.y0);
            view = in;
        }
        fl.left = view.x0, fl.right = view.x1;
        fl.top = view.y0, fl.bottom = view.y1;
        const float view_width = fl.right - fl.left, middle = 0.5f * (fl.left + fl.right);
        if (!(view_width > 0)) continue;
        fl.text = false;
        if (std::min(fl.x1, fl.right) - std::max(fl.x0, fl.left) >= kFills * view_width) {
            fl.text = own_places && inside(fl.x0, fl.x1, fl.left, fl.right) && row_of_letters(f, d, s, view_width);
            if (!fl.text) continue;
        }
        // Half a picture or a quarter of one, from the view's middle to well past its side: the game drew
        // an effect over the whole view in parts, and wide already.
        const auto half = [&](float inner, float beyond) { return std::fabs(inner) <= 0.01f * view_width && beyond >= 0.1f * view_width; };
        if (fl.y1 - fl.y0 >= 0.45f * (fl.bottom - fl.top) && (half(fl.x1 - middle, fl.left - fl.x0) || half(fl.x0 - middle, fl.x1 - fl.right))) continue;
        // Read back by a texture copy later in the frame.
        if (std::any_of(reads.begin(), reads.end(), [&](const Read& q) {
                return q.packet > pi && q.from.x0 < fl.x1 && q.from.x1 > fl.x0 && q.from.y0 < fl.y1 && q.from.y1 > fl.y0;
            }))
            continue;
        fl.row = fl.text || (own_places && fl.x1 - fl.x0 >= view_width / 6 && row_of_letters(f, d, s, view_width));
        fl.follows = (follows && follows(f, d)) || (s.projection[3][3] != 1.0f && models_follow);
        flats.push_back(fl);
    }
    if (flats.empty()) return;

    const bool together = p == Place::middle && g_together.load(std::memory_order_relaxed);

    // (set_panes) What is drawn under the whole screen but lies in one side of a screen split down its
    // middle there (with three players, only the lower half is): that player's view is its view, before the
    // lines are made (two players' "FALL OUT" aren't one line). With something across the split over the
    // same lines (a menu, a notice), a thing no wider may be a piece of that and stays the screen's.
    if (!together && g_panes.load(std::memory_order_relaxed)) {
        const float half = 0.5f * frame_width, slack = 0.02f * frame_width;
        const auto whole = [&](const Flat& a) { return !a.follows && a.right - a.left >= kFills * frame_width; };
        const auto split_at = [&](float y) -> const Box* {
            const auto q = std::find_if(ports.begin(), ports.end(), [&](const Box& b) { return std::fabs(b.x0 - half) <= slack && b.x1 >= frame_width - slack && b.y0 <= y && y <= b.y1; });
            return q == ports.end() ? nullptr : &*q;
        };
        if (std::any_of(ports.begin(), ports.end(), [&](const Box& b) { return std::fabs(b.x0 - half) <= slack && b.x1 >= frame_width - slack; })) {
            // What is across the split: a piece itself, or two letters of one line, one at each side of it.
            thread_local std::vector<Box> across_split;
            across_split.clear();
            for (uint32_t i = 0; i < flats.size(); ++i) {
                const Flat& a = flats[i];
                if (!whole(a) || a.x0 >= half) continue;
                if (a.x1 > half + slack) {
                    if (a.x0 < half - slack) across_split.push_back({a.x0, a.y0, a.x1, a.y1});
                    continue;
                }
                const float high = a.y1 - a.y0;
                if (half - a.x1 > 1.5f * high) continue;
                for (const Flat& b : flats)
                    if (whole(b) && b.x1 > half && b.x0 > a.x0 && b.x0 - a.x1 <= 1.5f * high && std::fabs(a.y0 - b.y0) <= 0.1f * high && std::fabs(a.y1 - b.y1) <= 0.1f * high) {
                        across_split.push_back({a.x0, a.y0, b.x1, b.y1});
                        break;
                    }
            }
            for (Flat& a : flats) {
                if (!whole(a) || (a.x0 < half && a.x1 > half)) continue;
                const Box* const port = split_at(0.5f * (a.y0 + a.y1));
                if (!port || std::any_of(across_split.begin(), across_split.end(), [&](const Box& q) { return q.y0 < a.y1 && q.y1 > a.y0 && a.x1 - a.x0 <= q.x1 - q.x0; })) continue;
                (a.x1 <= half ? a.right : a.left) = half;
                a.top = port->y0, a.bottom = port->y1;
                a.fills = !a.row && a.x1 - a.x0 >= kFills * half;
            }
            std::erase_if(flats, [](const Flat& a) { return a.fills; });  // (left as drawn, as what fills the whole view is)
        }
    }

    // Lines: a part is the draws that sit side by side in one view.
    const float line_gap = g_line_gap.load(std::memory_order_relaxed), line_heights = g_line_heights.load(std::memory_order_relaxed);
    thread_local std::vector<uint32_t> part;
    part.resize(flats.size());
    std::iota(part.begin(), part.end(), 0u);
    // A notice in one draw, over smaller letters in its way (a player's name and score) or beside a gauge
    // that stands taller at the view's side: no line with them.
    const auto falls_over = [](const Flat& notice, const Flat& q) {
        const float width = notice.right - notice.left, high = notice.y1 - notice.y0, q_high = q.y1 - q.y0;
        if (!notice.row || high < kNotice * (notice.bottom - notice.top) || notice.x1 - notice.x0 < width / 3 ||
            std::fabs((notice.x0 + notice.x1) - (notice.left + notice.right)) > 0.04f * width)
            return false;
        const float middle = 0.5f * (q.x0 + q.x1);
        if (q_high >= 1.25f * high) return middle <= q.left + kSide * width || middle >= q.right - kSide * width;
        return q_high <= 0.85f * high && q.x1 - q.x0 <= 1.5f * kLetter * width &&
               std::min(notice.x1, q.x1) - std::max(notice.x0, q.x0) >= 0.2f * (q.x1 - q.x0);
    };
    const auto root = [&](uint32_t i) {
        while (part[i] != i) i = part[i] = part[part[i]];
        return i;
    };
    for (uint32_t i = 0; i < flats.size(); ++i)
        for (uint32_t j = i + 1; j < flats.size(); ++j) {
            const Flat& a = flats[i];
            const Flat& b = flats[j];
            if (a.left != b.left || a.right != b.right || a.follows || b.follows) continue;
            const float shared = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
            const float ha = a.y1 - a.y0, hb = b.y1 - b.y0;
            if (shared < 0.5f * std::min(ha, hb) || !(shared > 0) || std::max(ha, hb) > line_heights * std::min(ha, hb)) continue;
            if (falls_over(a, b) || falls_over(b, a)) continue;
            // (Kept outside the view, waiting to be moved in: pulled in with what it doesn't touch, it would show.)
            const bool outside = a.x1 <= a.left || a.x0 >= a.right || b.x1 <= b.left || b.x0 >= b.right;
            const float between = std::max(a.x0, b.x0) - std::min(a.x1, b.x1);
            // The game's own gap (set_line_gap) is for the letters of a word, each a sprite, and the words of
            // a line: a space or so apart, and two letters (neither much wider than high) of like heights,
            // or things with one top and one bottom ("HOLE", one picture, and its "1"). A number far along
            // from its label, or a box beside a word, is another thing.
            const auto letter = [](const Flat& q) { return q.x1 - q.x0 <= 1.5f * (q.y1 - q.y0); };
            const float high = std::max(ha, hb);
            const bool lined_up = std::max(std::fabs(a.y0 - b.y0), std::fabs(a.y1 - b.y1)) <= 0.1f * high;
            // (Two letters of one height on one line are of one text: two blanks may be between them, "1 BANANA  LEFT".)
            const bool one_text = letter(a) && letter(b) && std::max(std::fabs(a.y0 - b.y0), std::fabs(a.y1 - b.y1)) <= 0.02f * high;
            const bool letters = between <= (one_text ? 3.2f : 2.0f) * high && (lined_up || (letter(a) && letter(b) && high <= 1.5f * std::min(ha, hb)));
            const float gap = outside || !letters ? std::min(line_gap, kTouches) : line_gap;
            if (between > gap * (a.right - a.left)) continue;
            part[root(i)] = root(j);
        }
    // Kept together, each has one place, the middle: a row from edge to edge isn't taken for a part that
    // fills the view. But a line all outside the view (put away, or not moved in yet) stays outside it.
    thread_local std::vector<uint8_t> away;
    away.assign(flats.size(), 0);
    if (together) {
        const auto side = [](const Flat& q) { return q.x1 <= q.left ? 1 : q.x0 >= q.right ? 2 : 0; };
        thread_local std::vector<uint8_t> sides;  // by root: 0 something of it in the view, or on both sides
        sides.assign(flats.size(), 3);
        for (uint32_t i = 0; i < flats.size(); ++i) sides[root(i)] = uint8_t(sides[root(i)] & side(flats[i]));
        for (uint32_t i = 0; i < flats.size(); ++i) away[i] = sides[root(i)] != 0;
        for (uint32_t i = 0; i < flats.size(); ++i)
            if (!away[i]) part[i] = i;  // (a part is away whole, or not at all)
    } else if (own_places) {
        // What is drawn about the view's very middle (a word that falls past a score, a box beside it) has
        // its place there, and a group that lies at one side without it keeps its own.
        struct Group {
            float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;  // without what is in the middle
            uint32_t side = ~0u, middle = ~0u;  // the first of each
            bool boxed = false;  // that lies in what is in the middle: a text in its box
        };
        thread_local std::vector<Group> groups;
        groups.assign(flats.size(), {});
        const auto centred = [](const Flat& q) { return std::fabs((q.x0 + q.x1) - (q.left + q.right)) <= 0.01f * (q.right - q.left); };
        for (uint32_t i = 0; i < flats.size(); ++i) part[i] = root(i);
        // A notice about the middle ("ROUND 1", "FALL OUT") whose first letter comes near a gauge at the view's
        // side, or its last near one at the other: what stands by the side, beyond the notice and taller than
        // its letters, keeps its side. (In a text of small letters, what is beyond a row of one height is its own.)
        thread_local std::vector<uint8_t> done;
        done.assign(flats.size(), 0);
        for (uint32_t i = 0; i < flats.size(); ++i) {
            const Flat& a = flats[i];
            const float view_width = a.right - a.left;
            const auto letter = [&](const Flat& q) { return q.x1 - q.x0 <= 1.5f * kLetter * view_width; };  // (a notice's are large)
            if (done[i] || a.follows || !letter(a) || a.y1 - a.y0 < kNotice * (a.bottom - a.top)) continue;
            const auto lined_up = [&](const Flat& q) { return std::max(std::fabs(a.y0 - q.y0), std::fabs(a.y1 - q.y1)) <= 0.1f * std::max(a.y1 - a.y0, q.y1 - q.y0); };
            thread_local std::vector<std::pair<float, float>> letters;  // from, to
            letters.clear();
            for (uint32_t j = i; j < flats.size(); ++j) {
                const Flat& q = flats[j];
                if (part[j] != part[i] || !letter(q) || !lined_up(q)) continue;
                done[j] = 1, letters.emplace_back(q.x0, q.x1);
            }
            if (letters.size() < 4) continue;
            // (A blank between two at most: a score's numbers either side of a clock aren't one text.)
            std::sort(letters.begin(), letters.end());
            const float lo = letters.front().first;
            float hi = letters.front().second;
            bool one_text = true;
            for (const auto& [from, to] : letters) one_text = one_text && from - hi <= 1.2f * (a.y1 - a.y0), hi = std::max(hi, to);
            if (!one_text || std::fabs((lo + hi) - (a.left + a.right)) > 0.04f * view_width || hi - lo < view_width / 3) continue;
            // Smaller letters it falls over (a player's name and score) are no part of it, but lines of their own.
            thread_local std::vector<uint32_t> under;
            under.clear();
            for (uint32_t j = 0; j < flats.size(); ++j) {
                const Flat& q = flats[j];
                if (part[j] == part[i] && letter(q) && q.y1 - q.y0 <= 0.85f * (a.y1 - a.y0) &&
                    std::any_of(letters.begin(), letters.end(), [&](const auto& l) { return std::min(l.second, q.x1) - std::max(l.first, q.x0) >= 0.2f * (q.x1 - q.x0); }))
                    under.push_back(j);
            }
            if (!under.empty()) {
                const uint32_t whole = part[i];
                uint32_t rest = ~0u;
                for (uint32_t j = 0; j < flats.size(); ++j)
                    if (part[j] == whole && std::find(under.begin(), under.end(), j) == under.end()) rest = std::min(rest, j);
                for (uint32_t j = 0; j < flats.size(); ++j)
                    if (part[j] == whole) part[j] = rest;
                std::sort(under.begin(), under.end(), [&](uint32_t l, uint32_t r) { return flats[l].x0 < flats[r].x0; });
                for (size_t n = 0; n < under.size(); ++n) {
                    const Flat& q = flats[under[n]];
                    part[under[n]] = under[n];
                    for (size_t m = n; m-- > 0;) {  // the one before it on its own line (a name's and a score's may take turns)
                        const Flat& before = flats[under[m]];
                        if (std::min(q.y1, before.y1) - std::max(q.y0, before.y0) < 0.5f * std::min(q.y1 - q.y0, before.y1 - before.y0)) continue;
                        if (q.x0 - before.x1 <= 2.0f * (q.y1 - q.y0)) part[under[n]] = part[under[m]];
                        break;
                    }
                }
            }
            for (const bool at_left : {true, false}) {
                uint32_t first = ~0u;
                float top = 1e30f, bottom = -1e30f;  // of what is beyond
                bool apart = true;
                const auto beyond = [&](const Flat& q) { return at_left ? 0.5f * (q.x0 + q.x1) < lo : 0.5f * (q.x0 + q.x1) > hi; };
                for (uint32_t j = 0; j < flats.size() && apart; ++j) {
                    const Flat& q = flats[j];
                    if (part[j] != part[i] || !beyond(q)) continue;
                    first = std::min(first, j), top = std::min(top, q.y0), bottom = std::max(bottom, q.y1);
                    apart = !lined_up(q) && (at_left ? q.x1 <= q.left + kSide * view_width : q.x0 >= q.right - kSide * view_width);
                }
                if (first == ~0u || !apart || bottom - top < 1.25f * (a.y1 - a.y0)) continue;
                // (The first of what stays is its part's name: it may have been one of those.)
                const uint32_t whole = part[i];
                uint32_t rest = ~0u;
                for (uint32_t j = 0; j < flats.size(); ++j)
                    if (part[j] == whole && !beyond(flats[j])) rest = std::min(rest, j);
                for (uint32_t j = 0; j < flats.size(); ++j)
                    if (part[j] == whole) part[j] = beyond(flats[j]) ? first : rest;
            }
        }
        for (uint32_t i = 0; i < flats.size(); ++i) {
            Group& g = groups[part[i]];
            if (centred(flats[i])) {
                g.middle = std::min(g.middle, i);
            } else {
                g.side = std::min(g.side, i);
                g.x0 = std::min(g.x0, flats[i].x0), g.x1 = std::max(g.x1, flats[i].x1);
                g.y0 = std::min(g.y0, flats[i].y0), g.y1 = std::max(g.y1, flats[i].y1);
            }
        }
        for (uint32_t i = 0; i < flats.size(); ++i) {
            const Flat& q = flats[i];
            Group& g = groups[part[i]];
            const float middle = 0.5f * (g.y0 + g.y1);  // (a letter's cell may be higher than its box)
            if (g.side != ~0u && centred(q) && q.x0 <= g.x0 && q.x1 >= g.x1 && q.y0 <= middle && q.y1 >= middle) g.boxed = true;
        }
        for (uint32_t i = 0; i < flats.size(); ++i) {
            const Flat& q = flats[i];
            const Group& g = groups[part[i]];
            float at = 0;
            if (g.side == ~0u || g.middle == ~0u || g.boxed || !anchor_of(Place::edges, q.left, q.right, g.x0, g.x1, false, at) || (at != q.left && at != q.right)) continue;
            part[i] = centred(q) ? g.middle : g.side;
        }
        // A mark standing on a long bar (a power meter's) goes with the bar, wherever along it.
        const auto width = [](const Flat& q) { return q.x1 - q.x0; };
        for (uint32_t i = 0; i < flats.size(); ++i) {
            const Flat& bar = flats[i];
            if (bar.follows || bar.row || width(bar) < 8.0f * (bar.y1 - bar.y0)) continue;
            for (uint32_t j = 0; j < flats.size(); ++j) {
                const Flat& mark = flats[j];
                const float at = 0.5f * (mark.x0 + mark.x1);
                if (mark.follows || mark.left != bar.left || mark.right != bar.right || width(bar) < 8.0f * width(mark)) continue;
                if (at < bar.x0 || at > bar.x1 || mark.y0 >= bar.y1 || mark.y1 <= bar.y0) continue;
                part[root(j)] = root(i);
            }
        }
    }
    thread_local std::vector<float> x0, x1, y0, y1;
    x0.assign(flats.size(), 1e30f), x1.assign(flats.size(), -1e30f);
    y0.assign(flats.size(), 1e30f), y1.assign(flats.size(), -1e30f);
    for (uint32_t i = 0; i < flats.size(); ++i) {
        const uint32_t r = root(i);
        x0[r] = std::min(x0[r], flats[i].x0), x1[r] = std::max(x1[r], flats[i].x1);
        y0[r] = std::min(y0[r], flats[i].y0), y1[r] = std::max(y1[r], flats[i].y1);
    }

    // (set_own_places) A line of letters nearly as wide as the view would be left as it is, a picture across
    // it. One that ends inside both of the view's sides (a border made of tiles doesn't), or has other lines
    // above or below, goes about the middle, with the whole text it is of.
    thread_local std::vector<uint8_t> text;  // by root: a line of such a text
    text.assign(flats.size(), 0);
    if (p != Place::stretched)
        for (uint32_t i = 0; i < flats.size(); ++i)
            if (flats[i].text) text[root(i)] = 1;
    if (!together && p != Place::stretched && own_places) {
        thread_local std::vector<uint32_t> letters;  // by root: how many, 0 with anything in the part that isn't one
        thread_local std::vector<uint32_t> lines, todo;
        letters.assign(flats.size(), 0);
        for (uint32_t i = 0; i < flats.size(); ++i) ++letters[root(i)];
        for (uint32_t i = 0; i < flats.size(); ++i)
            if (flats[i].follows || flats[i].x1 - flats[i].x0 > kLetter * (flats[i].right - flats[i].left)) letters[root(i)] = 0;
        lines.clear(), todo.clear();
        for (uint32_t i = 0; i < flats.size(); ++i)
            if (part[i] == i && letters[i] >= 4) lines.push_back(i);
        const auto next = [&](uint32_t a, uint32_t b) {
            const float ha = y1[a] - y0[a], hb = y1[b] - y0[b], less = std::min(ha, hb);
            if (flats[a].left != flats[b].left || flats[a].right != flats[b].right || std::max(ha, hb) > 1.5f * less) return false;
            if (std::min(x1[a], x1[b]) <= std::max(x0[a], x0[b])) return false;
            return std::fabs(std::max(y0[a], y0[b]) - std::min(y1[a], y1[b])) <= 0.5f * less;
        };
        for (const uint32_t a : lines)
            if (std::min(x1[a], flats[a].right) - std::max(x0[a], flats[a].left) >= kFills * (flats[a].right - flats[a].left) &&
                (inside(x0[a], x1[a], flats[a].left, flats[a].right) || std::any_of(lines.begin(), lines.end(), [&](uint32_t b) { return a != b && next(a, b); })))
                text[a] = 1, todo.push_back(a);
        while (!todo.empty()) {
            const uint32_t a = todo.back();
            todo.pop_back();
            for (const uint32_t b : lines)
                if (!text[b] && next(a, b)) text[b] = 1, todo.push_back(b);
        }
    }

    struct Made {
        uint32_t from, to;
        float anchor, dx, dy;
    };
    thread_local std::vector<Made> made;  // states already copied for an anchor, this frame
    made.clear();
    const bool widened = w > 1.001f;
    for (uint32_t i = 0; i < flats.size(); ++i) {
        const Flat& fl = flats[i];
        const uint32_t r = root(i);
        float at = 0;
        bool squeezed = widened && anchor_of(away[i] ? Place::edges : p, fl.left, fl.right, x0[r], x1[r], fl.follows, at);
        if (widened && text[r]) at = 0.5f * (fl.left + fl.right), squeezed = true;
        float dx = 0, dy = 0;  // the insets' move, EFB pixels (a mark over the scene stays on what it marks)
        const bool moved = !fl.follows && inset_of(fl.left, fl.right, fl.top, fl.bottom, x0[r], x1[r], y0[r], y1[r], across, down, dx, dy);
        if (!squeezed && !moved) continue;
        const float k = squeezed ? 1.0f / w : 1.0f;
        gx::Draw& d = f.draws[fl.draw];
        if (fl.clip || fl.inset) {  // the pane's clip goes with it (to whole EFB pixels, the scissor's unit)
            const int sl = int(std::lround(at + (float(d.scissor[0]) - at) * k + dx));
            const int sr = int(std::lround(at + (float(d.scissor[0] + d.scissor[2]) - at) * k + dx));
            d.scissor[0] = sl, d.scissor[2] = std::max(1, sr - sl);
            d.scissor[1] += int(std::lround(dy));
        }
        if (fl.inset) {  // its picture is squeezed by its viewport
            d.viewport[0] = at + (d.viewport[0] - at) * k + dx, d.viewport[2] *= k;
            d.viewport[1] += dy;
            continue;
        }
        const float anchor = squeezed ? fl.sign * ((at - d.viewport[0]) / d.viewport[2] * 2 - 1) : 0.0f;  // in clip space, before the flip
        // The move in clip space: x = vx + (sign c + 1) vw / 2, y = vy + (1 - flip c) vh / 2.
        const float cdx = fl.sign * 2 * dx / d.viewport[2], cdy = -fl.flip * 2 * dy / d.viewport[3];
        const auto same = std::find_if(made.begin(), made.end(), [&](const Made& m) {
            return m.from == d.state && m.anchor == anchor && m.dx == cdx && m.dy == cdy;
        });
        if (same != made.end()) {
            d.state = same->to;
            continue;
        }
        gx::State placed = f.states[d.state];
        // x' = k x + anchor (1 - k) w + dx w: row 0 times k plus row 3 (w) times anchor (1 - k) + dx;
        // y' = y + dy w.
        float* row = placed.projection[0];
        float* row1 = placed.projection[1];
        const float* wrow = placed.projection[3];
        for (unsigned c = 0; c < 4; ++c) {
            row[c] = row[c] * k + wrow[c] * (anchor * (1 - k) + cdx);
            row1[c] += wrow[c] * cdy;
        }
        const uint32_t to = push_like(f, placed, d.state);
        made.push_back({d.state, to, anchor, cdx, cdy});
        d.state = to;
    }
}

}  // namespace

float place(gx::Frame& f) {
    const auto widening = g_widening.load(std::memory_order_relaxed);
    const float w = widening ? widening() : 1.0f;
    float shown = 1.0f;
    const float across = g_inset_across.load(std::memory_order_relaxed), down = g_inset_down.load(std::memory_order_relaxed);
    const bool insets = across > 0 || down > 0;
    const Place chosen = g_place.load(std::memory_order_relaxed);
    const Place p = chosen == Place::edges && g_together.load(std::memory_order_relaxed) ? Place::middle : chosen;
    thread_local Kept kept;
    if (w > 1.001f) {
        if (has_scene(f, w) || kept.drawn(f)) {
            shown = w;
            // (Stretched, only marks that follow the scene are placed, and the insets.)
            if (p != Place::stretched || g_follows.load(std::memory_order_relaxed) || g_models_follow.load(std::memory_order_relaxed) || insets) squeeze(f, w, p, across, down);
        } else {
            narrow(f, w);
        }
    } else if (insets && has_scene(f, 1.0f)) {
        squeeze(f, 1.0f, p, across, down);  // the game's own shape: only the insets
    }
    kept.note(f, shown > 1.001f);
    if (const auto sink = g_shown.load(std::memory_order_relaxed)) sink(f.serial, shown);
    return shown;
}

}  // namespace avf::hud
