#include <random>
#include <array>
// The widened picture without the game (enhance.cpp, hud.cpp): the aspect the
// perspective setter's wrapper passes on, which frames are shown wide, cameras
// narrowed back in the others, and the HUD's placing on frames recorded through
// the real recorder from GX register writes. No window, no GPU: the frames are
// inspected, not drawn.
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include "hash_bytes.hpp"
#include "enhance.hpp"
#include "gx.hpp"
#include "hud.hpp"
#include "qilin/rt/system.hpp"
#include "recorder.hpp"
#include "texture.hpp"
#include "builds.hpp"

namespace {

namespace rt = qilin::rt;
namespace gx = avf::gx;
namespace hud = avf::hud;
namespace enhance = avf::enhance;

int g_failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) ++g_failures, std::printf("FAILED: %s\n", what.c_str());
}
bool close(float a, float b, float tolerance = 0.02f) { return std::fabs(a - b) <= tolerance; }
uint32_t f2u(float f) { return std::bit_cast<uint32_t>(f); }

// ---- The HUD, through the recorder ----

// GX's registers as gpu.cpp keeps them, set up as the game's 2D: a viewport and a
// scissor box in the 640x480 frame, an orthographic projection over a box of
// the game's 2D coordinates, coloured quads through position matrix 0 (identity).
struct Gx {
    uint32_t cp[256] = {}, xf[0x1058] = {}, bp[256] = {};
    Gx() { bp[0x53] = 0x595000, bp[0x54] = 0x15; }
    gx::Registers regs() const { return {cp, xf, bp}; }
    void BP(uint32_t reg, uint32_t v) { bp[reg] = v, gx::bp_written(reg, v, true); }
    void XF(uint32_t a, uint32_t v) { xf[a] = v, gx::state_changed(); }
    void XFf(uint32_t a, float v) { XF(a, f2u(v)); }
    void CP(uint32_t reg, uint32_t v) { cp[reg] = v, gx::state_changed(); }

    void setup() {
        BP(0x00, 1u << 4);
        BP(0x59, (342u >> 1) | ((342u >> 1) << 10));
        for (uint32_t row = 0; row < 3; ++row) XFf(row * 4 + row, 1.0f);
        CP(0x30, 30u << 6);
        XF(0x1009, 1), XF(0x100E, 1), XF(0x1010, 1), XF(0x103F, 0);
        BP(0x28, 0);
        BP(0xC0, 10u | (15u << 4) | (15u << 8) | (15u << 12) | (1u << 19));
        BP(0xC1, (5u << 4) | (7u << 7) | (7u << 10) | (7u << 13) | (1u << 19));
        for (uint32_t s = 0; s < 4; ++s) BP(0xF6 + 2 * s, 0 | (1u << 2)), BP(0xF7 + 2 * s, 2 | (3u << 2));
        BP(0xF3, (7u << 16) | (7u << 19));
        BP(0x40, 1u | (3u << 1) | (1u << 4));
        BP(0x41, 1u << 3);
        BP(0x43, 0);
        CP(0x50, (1u << 9) | (1u << 13));  // position and colour, direct
        CP(0x60, 0);
        CP(0x70, 1u | (4u << 1) | (5u << 14));  // xyz f32, RGBA8
        view(0, 0, 640, 480);
        scissor(0, 0, 640, 480);
        ortho(0, 640, 0, 480);
    }
    void view(float x, float y, float w, float h) {
        XFf(0x101A, w / 2), XFf(0x101B, -h / 2), XFf(0x101C, 16777215.0f);
        XFf(0x101D, 342.0f + x + w / 2), XFf(0x101E, 342.0f + y + h / 2), XFf(0x101F, 16777215.0f);
    }
    void scissor(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
        BP(0x20, (342u + y) | ((342u + x) << 12));
        BP(0x21, (342u + y + h - 1) | ((342u + x + w - 1) << 12));
    }
    void ortho(float l, float r, float t, float b) {  // C_MTXOrtho, near 0, far 1
        XFf(0x1020, 2 / (r - l)), XFf(0x1021, -(r + l) / (r - l)), XFf(0x1022, 2 / (t - b)), XFf(0x1023, -(t + b) / (t - b));
        XFf(0x1024, -1.0f), XFf(0x1025, -1.0f), XF(0x1026, 1);
    }
    // A perspective projection of aspect `aspect` (C_MTXPerspective's terms; y scale 1.3).
    void perspective(float aspect = 1.3f) { XFf(0x1020, 1.3f / aspect), XFf(0x1021, 0.0f), XFf(0x1022, 1.3f), XFf(0x1023, 0.0f), XF(0x1026, 0); }
    // The 3D scene behind the 2D, as the game's camera draws it: the whole frame, the setter's
    // 4:3 times the widening. Its own draw, after everything else.
    void backdrop(float widening) {
        view(0, 0, 640, 480), scissor(0, 0, 640, 480);
        perspective(4.0f / 3.0f * widening);
        quad(-0.2f, -0.2f, 0.2f, 0.2f, true, -1);
    }
    // A quad; `own_draw`: as a pane with its own matrix load (else it joins the draw before it).
    void quad(float x0, float y0, float x1, float y1, bool own_draw = true, float z = 0) {
        if (own_draw) gx::state_changed();
        std::vector<uint8_t> data;
        const float v[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
        for (const auto& p : v) {
            for (float c : {p[0], p[1], z})
                for (int i = 3; i >= 0; --i) data.push_back(uint8_t(f2u(c) >> (8 * i)));
            data.insert(data.end(), {255, 255, 255, 255});
        }
        gx::record_primitive(regs(), 0x80, data.data(), 4);
    }
    // An EFB copy to a texture, as an effect capturing its work area.
    void copy_texture(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
        BP(0x49, x | (y << 10)), BP(0x4A, (w - 1) | ((h - 1) << 10)), BP(0x4B, 0x00400000u >> 5);
        const uint32_t cmd = 3u << 3;
        BP(0x52, cmd);
        gx::record_copy(regs(), cmd);
    }
    // The copy to the XFB that ends the frame; the frame as the renderer would get it.
    std::unique_ptr<gx::Frame> end(uint32_t lines = 480, uint32_t step = 256) {
        BP(0x49, 0), BP(0x4A, 639u | ((lines - 1) << 10)), BP(0x4B, 0x00500000u >> 5), BP(0x4D, 640 / 16), BP(0x4E, step);
        const uint32_t cmd = 1u << 14 | (step != 256 ? 1u << 10 : 0);
        BP(0x52, cmd);
        gx::record_copy(regs(), cmd);
        std::unique_ptr<gx::Frame> f = gx::next_frame(0), more;
        while ((more = gx::next_frame(0))) f = std::move(more);
        return f;
    }
};

// Where draw `i` of a frame lands across the EFB, in pixels (the test's quads go
// through the identity matrix, so the projection's first row and the viewport say).
struct Span {
    float x0 = 1e30f, x1 = -1e30f;
};
Span span_of(const gx::Frame& f, size_t i) {
    Span s;
    const gx::Draw& d = f.draws[i];
    const gx::State st = f.states[d.state];  // (a copy: the frame keeps its states as blocks)
    const float* row = st.projection[0];
    const float* wrow = st.projection[3];  // (1 for flat drawing; the depth for the game's screen-space 2D)
    const auto one = [&](const float* pos) {
        const float x = row[0] * pos[0] + row[1] * pos[1] + row[2] * pos[2] + row[3];
        const float w = wrow[0] * pos[0] + wrow[1] * pos[1] + wrow[2] * pos[2] + wrow[3];
        const float px = d.viewport[0] + (x / w + 1) * 0.5f * d.viewport[2];
        s.x0 = std::min(s.x0, px), s.x1 = std::max(s.x1, px);
    };
    for (uint32_t k = 0; k < d.index_count; ++k) {
        const uint32_t v = d.direct ? d.first_index + k : f.indices[d.first_index + k];
        one(d.pipeline.small_vertices == gx::kLayoutGround ? f.ground[v].pos
            : d.pipeline.small_vertices == gx::kLayoutLit  ? f.lit[v].pos
            : d.pipeline.small_vertices == gx::kLayoutTiny ? f.tiny[v].pos : d.pipeline.small_vertices ? f.small[v].pos : f.vertices[v].pos);
    }
    return s;
}

float g_test_widening = 1.0f;

// One scene recorded twice, unwidened and widened: draw `i` must have gone from
// its own span to that span squeezed about `anchor` (NaN: left exactly as it was).
struct Expect {
    size_t draw;
    float anchor;
    const char* what;
    bool clipped = false;  // its scissor is a pane's clip: squeezed about the same anchor
};
template <class Scene>
void scene(const char* name, hud::Place place, float aspect, Scene&& draw, std::initializer_list<Expect> expects, size_t draws) {  // (draws: the scene's own, without the backdrop)
    const float w = aspect / (4.0f / 3.0f);
    hud::set_place(place);
    Gx g;
    g_test_widening = 1.0f;
    g.setup(), draw(g), g.backdrop(1.0f);
    auto plain = g.end();
    g_test_widening = w;
    g.setup(), draw(g), g.backdrop(w);
    auto wide = g.end();
    ++draws;
    const std::string at = std::string(name) + " at " + std::to_string(aspect).substr(0, 4) + ": ";
    if (!plain || !wide || plain->draws.size() != draws || wide->draws.size() != draws) {
        check(false, at + "the scene records " + std::to_string(draws) + " draws (got " + std::to_string(wide ? wide->draws.size() : 0) + ")");
        return;
    }
    for (const Expect& e : expects) {
        const Span o = span_of(*plain, e.draw), n = span_of(*wide, e.draw);
        if (std::isnan(e.anchor)) {
            check(n.x0 == o.x0 && n.x1 == o.x1 && wide->draws[e.draw].state == plain->draws[e.draw].state,
                  at + e.what + " is left as drawn (" + std::to_string(n.x0) + ".." + std::to_string(n.x1) + ")");
            continue;
        }
        const float x0 = e.anchor + (o.x0 - e.anchor) / w, x1 = e.anchor + (o.x1 - e.anchor) / w;
        check(close(n.x0, x0) && close(n.x1, x1),
              at + e.what + ": " + std::to_string(o.x0) + ".." + std::to_string(o.x1) + " about " + std::to_string(e.anchor) + " should be " +
                  std::to_string(x0) + ".." + std::to_string(x1) + ", is " + std::to_string(n.x0) + ".." + std::to_string(n.x1));
        // What the squeeze is for: shown `w` times as wide, the part has the width it had at 4:3.
        check(close((n.x1 - n.x0) * w, o.x1 - o.x0, 0.05f), at + e.what + " keeps its 4:3 width on screen");
        const int32_t* os = plain->draws[e.draw].scissor;
        const int32_t* ns = wide->draws[e.draw].scissor;
        if (e.clipped) {
            const float s0 = e.anchor + (float(os[0]) - e.anchor) / w, s1 = e.anchor + (float(os[0] + os[2]) - e.anchor) / w;
            check(std::abs(float(ns[0]) - s0) <= 0.5f && std::abs(float(ns[0] + ns[2]) - s1) <= 1.0f && ns[1] == os[1] && ns[3] == os[3],
                  at + e.what + "'s clip goes with it: " + std::to_string(ns[0]) + "+" + std::to_string(ns[2]) + ", about " + std::to_string(s0) + ".." +
                      std::to_string(s1));
        } else {
            check(std::equal(os, os + 4, ns), at + e.what + "'s scissor (a view) is left as it was");
        }
    }
    gx::recycle_frame(std::move(plain));
    gx::recycle_frame(std::move(wide));
}

constexpr float kLeave = std::numeric_limits<float>::quiet_NaN();

// One draw whose pieces lie far apart (a ball beside a score and the same ball in a notice below; a bar at
// each side), with set_own_places: each piece goes where it would as a draw of its own.
void test_parted(float aspect) {
    const float w = aspect / (4.0f / 3.0f);
    hud::set_place(hud::Place::edges);
    Gx g;
    g_test_widening = w;
    const auto record = [&](auto&& draw) {
        g.setup(), draw(), g.backdrop(w);
        return g.end();
    };
    const auto at = [&](const gx::Frame& f, size_t i, float x0, float x1, float anchor, const std::string& what) {
        const Span n = span_of(f, i);
        check(close(n.x0, anchor + (x0 - anchor) / w) && close(n.x1, anchor + (x1 - anchor) / w),
              what + " goes about " + std::to_string(anchor) + ", is " + std::to_string(n.x0) + ".." + std::to_string(n.x1));
    };
    auto f = record([&] {
        g.quad(20, 60, 60, 100), g.quad(80, 60, 120, 100, false);             // by the score
        g.quad(200, 400, 240, 440, false), g.quad(250, 400, 440, 440, true);  // the notice: its ball, its word
    });
    check(f && f->draws.size() == 4 && f->packets.size() >= 4 && f->packets[0].index == 0 && f->packets[1].index == 3 && f->packets[2].index == 1,
          "a draw with a piece far below is two, in its place in the order");
    if (f && f->draws.size() == 4) {
        at(*f, 0, 20, 120, 0, "the ball by the score"), at(*f, 3, 200, 240, 320, "the notice's ball"), at(*f, 1, 250, 440, 320, "the notice's word");
        check(f->draws[0].index_count == 12 && f->draws[3].index_count == 6, "each with its own triangles");
    }
    if (f) gx::recycle_frame(std::move(f));
    // Two players' notices in one draw, over the first one's name (set_panes): each in the middle of its half.
    hud::set_panes(true);
    f = record([&] {
        g.scissor(321, 0, 319, 480), g.quad(600, 200, 630, 220), g.scissor(0, 0, 640, 480);  // the half at the right
        g.quad(18, 15, 42, 32);
        for (const float x : {0.0f, 320.0f})
            for (int i = 0; i < 7; ++i) g.quad(x + float(35 + 36 * i), 13, x + float(69 + 36 * i), 45, x == 0 && i == 0);
        g.quad(282, 10, 295, 120), g.quad(272, 40, 368, 60);  // a gauge at the first one's side, a banner across the split
    });
    check(f && f->draws.size() == 7, "a draw with a word in each half is two");
    if (f && f->draws.size() == 7)
        at(*f, 3, 282, 295, 320, "the gauge"), at(*f, 4, 272, 368, 320, "the banner");
    if (f && f->draws.size() == 7)
        at(*f, 1, 18, 42, 0, "the name"), at(*f, 2, 35, 285, 160, "the first half's word"), at(*f, 6, 355, 605, 480, "the other's");
    if (f) gx::recycle_frame(std::move(f));
    // The same with all that stands in such a quarter (Monkey Target's), the words falling past it.
    for (const float y : {-10.0f, 13.0f, 50.0f, 75.0f, 96.0f, 112.0f}) {
        f = record([&] {
            g.scissor(320, 0, 320, 224), g.quad(600, 200, 630, 220), g.scissor(0, 0, 640, 480);
            g.quad(0, 0, 320, 224);  // over all of the first quarter
            for (const float x : {0.0f, 320.0f}) {
                g.quad(x + 21, 47, x + 69, 97), g.quad(x + 16, 112, x + 74, 166), g.quad(x + 16, 15, x + 44, 30);  // the wind, the radar, the name
                g.quad(x + 282, 47, x + 295, 160), g.quad(x + 243, 143, x + 278, 155);                              // the height, a mark by it
            }
            for (const float x : {0.0f, 320.0f})
                for (int i = 0; i < 7; ++i) g.quad(x + float(30 + 38 * i), y, x + float(63 + 38 * i), y + 30, x == 0 && i == 0);
        });
        check(f && f->draws.size() == 15, "a quarter's things and its falling word");
        if (f && f->draws.size() == 15) {
            check(close(span_of(*f, 1).x0, 0) && close(span_of(*f, 1).x1, 320), "what fills a quarter is left as drawn");
            const std::string when = " with the word at " + std::to_string(int(y));
            for (const size_t q : {size_t{0}, size_t{1}}) {
                const float x = 320.0f * float(q);
                const size_t n = 2 + 5 * q;
                at(*f, n, x + 21, x + 69, x, "the wind" + when), at(*f, n + 1, x + 16, x + 74, x, "the radar" + when), at(*f, n + 2, x + 16, x + 44, x, "the name" + when);
                at(*f, n + 3, x + 282, x + 295, x + 320, "the height" + when), at(*f, n + 4, x + 243, x + 278, x + 320, "its mark" + when);
                at(*f, q ? 14 : 12, x + 30, x + 291, x + 160, "the word" + when);
            }
        }
        if (f) gx::recycle_frame(std::move(f));
    }
    hud::set_panes(false);
    f = record([&] { g.quad(20, 20, 200, 40), g.quad(440, 20, 620, 40, false); });
    check(f && f->draws.size() == 3, "a draw with a bar at each side is two");
    if (f && f->draws.size() == 3) at(*f, 0, 20, 200, 0, "the left bar"), at(*f, 2, 440, 620, 640, "the right bar");
    if (f) gx::recycle_frame(std::move(f));
    f = record([&] { g.quad(20, 20, 200, 40), g.quad(300, 20, 480, 40, false); });
    check(f && f->draws.size() == 2, "a draw with pieces less than a quarter of the view apart stays one");
    if (f) gx::recycle_frame(std::move(f));
}

void test_hud() {
    hud::set_widening_source([] { return g_test_widening; });
    hud::set_follows_world(nullptr);
    for (const float aspect : {16.0f / 9.0f, 64.0f / 27.0f, 32.0f / 9.0f}) {
        // One view, the whole screen.
        const auto one_view = [](Gx& g) {
            g.quad(20, 20, 120, 60);      // 0: top left
            g.quad(488, 20, 588, 60);     // 1: top right
            g.quad(254, 200, 354, 240);   // 2: the middle
            g.quad(0, 0, 640, 480);       // 3: a fade
            g.quad(16, 300, 624, 330);    // 4: a bar 95% of the width
            g.quad(170, 100, 220, 120);   // 5, 6: two pieces of a line; the first alone would go left,
            g.quad(222, 100, 282, 120);   //       together their centre (226) is in the middle third
            g.quad(150, 400, 200, 420);   // 7: a piece like the first, on a line of its own
            g.quad(20, 150, 60, 170);     // 8: two quads in one draw (a text line's glyphs)
            g.quad(70, 150, 110, 170, false);
            g.perspective();
            g.quad(-0.2f, -0.2f, 0.2f, 0.2f, true, -1);  // 9: 3D
        };
        scene("one view, edges", hud::Place::edges, aspect, one_view,
              {{0, 0, "a part at the left"}, {1, 640, "a part at the right"}, {2, 320, "a part in the middle third"},
               {3, kLeave, "a full-screen fade"}, {4, kLeave, "a bar across the screen"},
               {5, 320, "the first piece of a line"}, {6, 320, "the second piece of a line"}, {7, 0, "a piece on its own line"},
               {8, 0, "a draw of two quads"}, {9, kLeave, "a 3D draw"}},
              10);
        scene("one view, middle", hud::Place::middle, aspect, one_view,
              {{0, 320, "a part at the left"}, {1, 320, "a part at the right"}, {2, 320, "a part in the middle"},
               {3, kLeave, "a full-screen fade"}, {5, 320, "a piece of a line"}, {8, 320, "a draw of two quads"}, {9, kLeave, "a 3D draw"}},
              10);
        scene("one view, stretched", hud::Place::stretched, aspect, one_view,
              {{0, kLeave, "a part at the left"}, {1, kLeave, "a part at the right"}, {2, kLeave, "a part in the middle"}, {5, kLeave, "a line"}},
              10);

        // Two views, one above the other, each the screen's width: the 2D box is
        // still the whole screen, cut by a scissor.
        const auto two_views = [](Gx& g) {
            g.scissor(0, 0, 640, 239);
            g.quad(20, 20, 120, 60);     // 0
            g.quad(500, 180, 590, 210);  // 1
            g.scissor(0, 241, 640, 239);
            g.quad(20, 261, 120, 301);   // 2
            g.quad(500, 400, 590, 430);  // 3
            g.quad(0, 241, 640, 480);    // 4: the lower view's fade
        };
        scene("two views, edges", hud::Place::edges, aspect, two_views,
              {{0, 0, "the upper view's left part"}, {1, 640, "the upper view's right part"}, {2, 0, "the lower view's left part"},
               {3, 640, "the lower view's right part"}, {4, kLeave, "a view's fade"}},
              5);
        scene("two views, middle", hud::Place::middle, aspect, two_views, {{0, 320, "the upper view's left part"}, {3, 320, "the lower view's right part"}}, 5);

        // Four views by scissor boxes in the whole screen's 2D box.
        const auto four_scissors = [](Gx& g) {
            g.scissor(0, 0, 319, 239);
            g.quad(10, 10, 60, 40);        // 0: top-left view, its left
            g.quad(240, 10, 290, 40);      // 1: top-left view, its right (by the divider)
            g.quad(126, 100, 176, 130);    // 2: top-left view, its middle
            g.scissor(321, 241, 319, 239);
            g.quad(336, 256, 396, 286);    // 3: bottom-right view, its left (by the divider)
            g.quad(572, 256, 632, 286);    // 4: bottom-right view, its right
            g.quad(321, 241, 640, 480);    // 5: that view's fade
            g.scissor(250, 100, 50, 30);   // 6: a pane in the first quarter, clipped to its own box
            g.quad(248, 98, 302, 132);
        };
        scene("four views by scissor, edges", hud::Place::edges, aspect, four_scissors,
              {{0, 0, "a quarter's left part"}, {1, 319, "a quarter's right part"}, {2, 159.5f, "a quarter's middle part"},
               {3, 321, "the last quarter's left part"}, {4, 640, "the last quarter's right part"}, {5, kLeave, "a quarter's fade"},
               {6, 319, "a clipped pane at a quarter's right", true}},
              7);
        scene("four views by scissor, middle", hud::Place::middle, aspect, four_scissors,
              {{0, 159.5f, "a quarter's left part"}, {1, 159.5f, "a quarter's right part"}, {3, 480.5f, "the last quarter's left part"},
               {4, 480.5f, "the last quarter's right part"}, {6, 159.5f, "a clipped pane", true}},
              7);

        // Panes clipped to their own boxes: a window's frame, and an item filling its slot's
        // scissor. The item is no view of its own: it goes with the frame.
        const auto item_window = [](Gx& g) {
            g.quad(60, 20, 200, 80);       // 0: the window's frame (full-screen scissor)
            g.scissor(70, 28, 60, 44);     // 1: the item, its slot's box as the scissor
            g.quad(70, 28, 130, 72);
            g.scissor(140, 28, 50, 44);    // 2: the second slot's item, larger than its box
            g.quad(130, 20, 200, 80);
            g.scissor(400, 20, 160, 60);   // 3: a pane at the right, clipped
            g.quad(400, 20, 560, 80);
            g.scissor(0, 300, 640, 40);    // 4: a banner pane across the screen
            g.quad(0, 300, 640, 340);
            g.scissor(0, 0, 640, 480);
        };
        scene("the item window, edges", hud::Place::edges, aspect, item_window,
              {{0, 0, "the item window's frame"}, {1, 0, "the item in its slot", true}, {2, 0, "an item larger than its slot", true},
               {3, 640, "a clipped pane at the right", true}, {4, kLeave, "a banner pane across the screen"}},
              5);
        scene("the item window, middle", hud::Place::middle, aspect, item_window,
              {{0, 320, "the item window's frame"}, {1, 320, "the item in its slot", true}}, 5);

        // Four views by viewports, each with a 2D box of its own (640 wide, mapped to 319 pixels).
        const auto four_viewports = [](Gx& g) {
            g.view(321, 0, 319, 239), g.scissor(321, 0, 319, 239);
            g.quad(20, 20, 120, 60);     // 0: at pixels 331..381
            g.quad(488, 20, 588, 60);    // 1: at pixels 564..614
            g.quad(0, 0, 640, 480);      // 2
        };
        scene("four views by viewport, edges", hud::Place::edges, aspect, four_viewports,
              {{0, 321, "a quarter's left part"}, {1, 640, "a quarter's right part"}, {2, kLeave, "a quarter's fade"}}, 3);
        scene("four views by viewport, middle", hud::Place::middle, aspect, four_viewports,
              {{0, 480.5f, "a quarter's left part"}, {1, 480.5f, "a quarter's right part"}}, 3);

        // Marks drawn under the whole screen in one player's side of a split one (set_panes): placed
        // in that side, unless something across the split shares their lines.
        const auto whole_marks = [](Gx& g) {
            g.scissor(321, 0, 319, 239);
            g.quad(336, 10, 396, 40);      // 0: the right-hand view's left part
            g.scissor(0, 0, 640, 480);
            g.quad(400, 100, 560, 130);    // 1: a mark in the middle of the right side
            g.quad(200, 300, 440, 420);    // 2: a question across the split
            g.quad(210, 380, 250, 400);    // 3: one of its answers
        };
        hud::set_panes(true);
        scene("whole-screen marks in a split screen", hud::Place::edges, aspect, whole_marks,
              {{0, 321, "the right view's left part"}, {1, 480, "a mark in the right side"}, {2, 320, "a question across the split"}, {3, 320, "its answer"}}, 4);
        // Three players: the first has the upper half, whole.
        scene("whole-screen marks with three players", hud::Place::edges, aspect,
              [](Gx& g) {
                  g.scissor(0, 0, 640, 239), g.quad(16, 10, 76, 40);     // 0: the first player's
                  g.scissor(321, 241, 319, 239), g.quad(336, 250, 396, 280);  // 1: the third's
                  g.scissor(0, 0, 640, 480);
                  g.quad(100, 100, 220, 124);   // 2: a mark over the upper half
                  g.quad(268, 60, 372, 84);     // 3: one in its middle
                  g.quad(108, 300, 212, 324), g.quad(428, 330, 532, 354);  // 4, 5: one in the middle of each lower quarter
              },
              {{2, 0, "a mark at the upper view's left"}, {3, 320, "one in its middle"}, {4, 160, "one in the second player's view"}, {5, 480, "and in the third's"}}, 6);
        hud::set_panes(false);
        scene("whole-screen marks, no panes", hud::Place::edges, aspect, whole_marks, {{1, 640, "a mark in the right side"}}, 4);

        // An effect's work area: flat draws a texture copy then reads are no HUD.
        scene("a captured area", hud::Place::edges, aspect,
              [](Gx& g) {
                  g.quad(20, 20, 100, 60);  // 0: inside what's copied
                  g.copy_texture(0, 0, 128, 128);
                  g.quad(20, 300, 100, 340);  // 1: drawn after, elsewhere
                  g.quad(20, 20, 100, 60);    // 2: drawn after the copy, in the same place
              },
              {{0, kLeave, "a draw a copy reads back"}, {1, 0, "a part drawn after the copy"}, {2, 0, "a part drawn over the copied area later"}}, 3);

        // A mark that follows something in the scene, placed by the game at the 4:3 picture's
        // pixels about the middle (the lock-on cursor), goes about the middle onto its target,
        // whatever the HUD's place.
        hud::set_follows_world([](const gx::Frame&, const gx::Draw& d) { return d.primitive == 777; });
        const auto marked = [](Gx& g) {
            gx::set_primitive_serial(777);
            g.quad(40, 100, 80, 120);  // 0: in the left third
            gx::set_primitive_serial(0);
            g.quad(40, 300, 80, 320);  // 1: an ordinary part beside it
        };
        scene("a mark over an object", hud::Place::edges, aspect, marked, {{0, 320, "a mark at the left"}, {1, 0, "a part at the left"}}, 2);
        scene("a mark over an object, middle", hud::Place::middle, aspect, marked,
              {{0, 320, "a mark at the left"}, {1, 320, "a part at the left"}}, 2);
        scene("a mark over an object, stretched", hud::Place::stretched, aspect, marked,
              {{0, 320, "a mark at the left"}, {1, kLeave, "a part at the left"}}, 2);
        hud::set_follows_world(nullptr);

        // The game's 2D: a perspective projection through a screen-space matrix (here the identity, at
        // depth 1) is flat drawing, squeezed as such; and no scene.
        hud::set_screen_space([](const gx::Draw& d) { return d.primitive == 888; });
        scene("screen-space 2D", hud::Place::edges, aspect,
              [](Gx& g) {
                  g.perspective(1.3f);
                  gx::set_primitive_serial(888);
                  g.quad(-0.8f, -0.2f, -0.6f, 0.2f, true, -1);  // 0: pixels 64..128, the left third
                  g.quad(0.6f, -0.2f, 0.8f, 0.2f, true, -1);    // 1: pixels 512..576, the right third
                  gx::set_primitive_serial(0);
              },
              {{0, 0, "a screen-space part at the left"}, {1, 640, "a screen-space part at the right"}}, 2);
        hud::set_screen_space(nullptr);

        // A tall notice beside a short part: one line, unless the heights are said to matter.
        const auto notice = [](Gx& g) {
            g.quad(100, 220, 200, 240);  // 0: a short part, centre 150: the left edge's
            g.quad(205, 180, 435, 300);  // 1: 6 times as tall, over the middle
        };
        scene("a notice beside a part", hud::Place::edges, aspect, notice, {{0, 320, "the part, one line with the notice"}, {1, 320, "the notice"}}, 2);
        hud::set_line_heights(2.0f);
        scene("a notice beside a part, by heights", hud::Place::edges, aspect, notice, {{0, 0, "the part, on its own"}, {1, 320, "the notice"}}, 2);
        hud::set_line_heights(1e9f);
        // A word kept outside the view, nearer to a part than the line gap: it stays outside.
        hud::set_line_gap(0.12f);
        scene("a word outside the view", hud::Place::edges, aspect,
              [](Gx& g) {
                  g.quad(-150, 200, -30, 240);  // 0
                  g.quad(30, 200, 330, 240);    // 1: 60 pixels from it, reaching the middle
              },
              {{0, 0, "the word"}, {1, 320, "the part"}}, 2);
        // That gap is between letters: "FLOOR 1", each a sprite, is one line. A total far along from its
        // label isn't (the label stays where it slid in), nor is a box beside a word in one picture.
        scene("a line of letters", hud::Place::edges, aspect,
              [](Gx& g) {
                  g.quad(100, 220, 135, 260), g.quad(137, 220, 172, 260);  // 0, 1
                  g.quad(230, 220, 260, 260), g.quad(262, 220, 312, 260);
              },
              {{0, 320, "its first letter"}, {2, 320, "the word after"}}, 4);
        scene("a label and its total", hud::Place::edges, aspect,
              [](Gx& g) {
                  for (int i = 0; i < 11; ++i) g.quad(float(24 + 19 * i), 110, float(41 + 19 * i), 125);  // 24 to 231
                  for (int i = 0; i < 4; ++i) g.quad(float(295 + 12 * i), 110, float(307 + 12 * i), 125);
              },
              {{0, 0, "the label"}, {10, 0, "its last letter"}, {11, 320, "the total"}}, 15);
        scene("a word in one picture and its number", hud::Place::edges, aspect, [](Gx& g) { g.quad(106, 135, 391, 194), g.quad(463, 135, 534, 194); },
              {{0, 320, "the word"}, {1, 320, "its number"}}, 2);
        scene("a box beside a word", hud::Place::edges, aspect, [](Gx& g) { g.quad(25, 196, 105, 271), g.quad(140, 194, 500, 254); },
              {{0, 0, "the box"}, {1, 320, "the word"}}, 2);
        // A place of one's own (set_own_places): a box in the very middle, near a score; a word from side to side
        // whose middle letter is there; a mark at the end of a bar.
        const auto score = [](Gx& g) { g.quad(20, 21, 72, 72), g.quad(81, 33, 269, 63), g.quad(284, 18, 356, 77); };
        scene("a score beside a box, joined", hud::Place::edges, aspect, score, {{0, 320, "the score"}, {2, 320, "the box"}}, 3);
        hud::set_own_places(true);
        scene("a score beside a box", hud::Place::edges, aspect, score, {{0, 0, "the score"}, {1, 0, "its other part"}, {2, 320, "the box"}}, 3);
        scene("a word about the middle", hud::Place::edges, aspect,
              [](Gx& g) {
                  for (int i = 0; i < 5; ++i) g.quad(float(120 + 90 * i), 100, float(160 + 90 * i), 150);  // the third: 300 to 340
              },
              {{0, 320, "its first letter"}, {2, 320, "its middle one"}, {4, 320, "its last"}}, 5);
        scene("a mark on a bar", hud::Place::edges, aspect, [](Gx& g) { g.quad(82, 404, 558, 419), g.quad(533, 370, 557, 407), g.quad(600, 404, 624, 419); },
              {{0, 320, "the bar"}, {1, 320, "the mark"}, {2, 640, "a thing past its end"}}, 3);
        const auto line = [](Gx& g, int letters, float y) { for (int i = 0; i < letters; ++i) g.quad(float(12 + 16 * i), y, float(26 + 16 * i), y + 20); };
        scene("a text with a wide line", hud::Place::edges, aspect, [&](Gx& g) { line(g, 38, 200), line(g, 28, 221), line(g, 6, 242); },
              {{0, 320, "the wide line's first letter"}, {37, 320, "its last"}, {38, 320, "the next line"}, {66, 320, "the short last line"}}, 72);
        scene("a wide line on its own", hud::Place::edges, aspect, [&](Gx& g) { line(g, 38, 200), line(g, 6, 300); },
              {{0, 320, "its first letter"}, {37, 320, "its last"}, {38, 0, "a word far below"}}, 44);
        // The same in one draw. And what is no text: a border of tiles from side to side, in many draws and in one, and a band.
        scene("a wide line in one draw", hud::Place::edges, aspect,
              [](Gx& g) { for (int i = 0; i < 15; ++i) g.quad(float(14 + 41 * i), 40, float(48 + 41 * i), 70, i == 0); },
              {{0, 320, "the line"}}, 1);
        scene("borders of tiles", hud::Place::edges, aspect,
              [](Gx& g) {
                  for (int i = 0; i < 20; ++i) g.quad(float(32 * i), 0, float(32 * i + 32), 32);
                  for (int i = 0; i < 20; ++i) g.quad(float(32 * i), 448, float(32 * i + 32), 480, i == 0);
                  g.quad(16, 200, 624, 230);
              },
              {{0, kLeave, "the first tile"}, {19, kLeave, "the last"}, {20, kLeave, "a border in one draw"}, {21, kLeave, "a band"}}, 22);
        // A notice about the middle between two gauges: they keep their sides. Arrows on its own line go with it.
        const auto word = [](Gx& g, float left, float right) {
            for (int i = 0; i < 7; ++i) g.quad(left + float(i) * (right - left) / 7, 330, left + float(i + 1) * (right - left) / 7 - 4, 380);
        };
        scene("a notice between gauges", hud::Place::edges, aspect,
              [&](Gx& g) { g.quad(10, 322, 86, 396), word(g, 96, 548), g.quad(556, 250, 600, 420); },
              {{0, 0, "the gauge at the left"}, {1, 320, "the notice's first letter"}, {7, 320, "its last"}, {8, 640, "the gauge at the right"}}, 9);
        // Over two lines of small letters, one below the other: each is a line still.
        scene("a notice over two small lines", hud::Place::edges, aspect,
              [&](Gx& g) {
                  word(g, 96, 548);
                  for (int i = 0; i < 4; ++i) g.quad(float(200 + 14 * i), 331, float(212 + 14 * i), 348), g.quad(float(207 + 14 * i), 360, float(219 + 14 * i), 377);
              },
              {{0, 320, "the notice"}, {7, 320, "the upper line's first letter"}, {8, 320, "the lower line's"}, {13, 320, "the upper line's last"}, {14, 320, "the lower line's"}}, 15);
        // A small text whose first and last letters are of another height than most.
        scene("a line of a small text", hud::Place::edges, aspect,
              [](Gx& g) {
                  g.quad(52, 404, 62, 416);
                  for (int i = 0; i < 43; ++i) g.quad(float(64 + 12 * i), 400, float(74 + 12 * i), 416);
                  g.quad(580, 398, 590, 420);
              },
              {{0, 320, "its first letter"}, {1, 320, "the next"}, {44, 320, "its last"}}, 45);
        scene("a score about a clock", hud::Place::edges, aspect,  // a ball, 00, an arrow, 1:00, an arrow, 00, a ball
              [&](Gx& g) {
                  g.quad(20, 36, 72, 88), g.quad(76, 42, 108, 82), g.quad(110, 42, 142, 82), g.quad(150, 48, 226, 76);
                  for (int i = 0; i < 4; ++i) g.quad(float(250 + 35 * i), 42, float(285 + 35 * i), 82);
                  g.quad(414, 48, 490, 76), g.quad(498, 42, 530, 82), g.quad(532, 42, 564, 82), g.quad(568, 36, 620, 88);
              },
              {{0, 0, "a ball"}, {1, 0, "its number"}, {4, 320, "the clock"}, {11, 640, "the other ball"}}, 12);
        scene("a notice between arrows", hud::Place::edges, aspect,
              [&](Gx& g) { g.quad(40, 330, 86, 380), word(g, 96, 548), g.quad(556, 330, 602, 380); },
              {{0, 320, "the arrow at the left"}, {1, 320, "the notice's first letter"}, {8, 320, "the arrow at the right"}}, 9);
        // Two blanks in a text ("1 BANANA  LEFT"): one text still. Letters of another height so far off aren't.
        scene("a text with two blanks", hud::Place::edges, aspect,
              [](Gx& g) {
                  for (int i = 0; i < 6; ++i) g.quad(float(100 + 32 * i), 400, float(125 + 32 * i), 425);  // 100 to 285
                  for (int i = 0; i < 4; ++i) g.quad(float(353 + 32 * i), 400, float(378 + 32 * i), 425);  // 68 from it
              },
              {{0, 320, "its first letter"}, {6, 320, "the word after the blanks"}, {9, 320, "its last letter"}}, 10);
        scene("letters of two sizes far apart", hud::Place::edges, aspect,
              [](Gx& g) {
                  for (int i = 0; i < 5; ++i) g.quad(float(20 + 32 * i), 400, float(45 + 32 * i), 425);  // 20 to 173
                  for (int i = 0; i < 4; ++i) g.quad(float(241 + 32 * i), 404, float(262 + 32 * i), 425);
              },
              {{0, 0, "the first word"}, {5, 320, "the other"}}, 9);
        // Four players (set_panes): each one's "FALL OUT" over his name and score, all under the whole screen,
        // is in the middle of his quarter, and the name and score stay; a notice across the split is the screen's.
        hud::set_panes(true);
        const auto quarters = [](Gx& g, bool words) {
            g.scissor(321, 0, 319, 239), g.quad(600, 200, 630, 220);    // 0, 1: the quarters at the right
            g.scissor(321, 241, 319, 239), g.quad(600, 441, 630, 461);
            g.scissor(0, 0, 640, 480);
            for (const float x : {0.0f, 320.0f}) {
                g.quad(x + 18, 15, x + 42, 32), g.quad(x + 115, 15, x + 127, 32);  // 2, 3 and 4, 5: a name, a score
            }
            for (const float x : {0.0f, 320.0f})  // 6 to 12, 13 to 19
                for (int i = 0; words && i < 8; ++i)
                    if (i != 4) g.quad(x + float(i < 4 ? 35 + 34 * i : 19 + 34 * i), 13, x + float(i < 4 ? 63 + 34 * i : 47 + 34 * i), 40);
        };
        const auto notices = [&](Gx& g) { quarters(g, true); };
        scene("a notice in each quarter", hud::Place::edges, aspect, notices,
              {{2, 0, "a name"}, {3, 160, "its score"}, {4, 320, "the other's name"}, {5, 480, "his score"}, {6, 160, "the notice"}, {12, 160, "its last letter"},
               {13, 480, "the other's"}, {19, 480, "its last letter"}}, 20);
        scene("the quarters without it", hud::Place::edges, aspect, [&](Gx& g) { quarters(g, false); },
              {{2, 0, "a name"}, {3, 160, "its score"}, {4, 320, "the other's name"}, {5, 480, "his score"}}, 6);
        // Three players: only the lower half is split. Two words in one draw are the upper one's, and stay one.
        scene("two words over a split below", hud::Place::edges, aspect,
              [](Gx& g) {
                  g.scissor(321, 241, 319, 239), g.quad(600, 441, 630, 461);
                  g.scissor(0, 0, 640, 480), g.quad(150, 30, 250, 50), g.quad(390, 30, 490, 50, false);
              },
              {{1, 320, "the upper player's words"}}, 2);
        scene("a notice across the split", hud::Place::edges, aspect,
              [&](Gx& g) {
                  quarters(g, false);
                  for (int i = 0; i < 6; ++i) g.quad(float(202 + 40 * i), 200, float(236 + 40 * i), 236);  // 6 to 11: none on the split
              },
              {{6, 320, "its first letter"}, {8, 320, "the one before the split"}, {9, 320, "the one after"}, {11, 320, "its last"}}, 12);
        hud::set_panes(false);
        // A text written letter by letter in a box about the middle: a full line, and the next one's first word.
        scene("a text in its box", hud::Place::edges, aspect,
              [](Gx& g) { g.quad(60, 380, 580, 460), g.quad(150, 385, 490, 405), g.quad(70, 410, 95, 430); },
              {{0, 320, "the box"}, {1, 320, "the first line"}, {2, 320, "the second line's first word"}}, 3);
        // An effect over the whole view in quarters, and a logo before one of them.
        scene("quarters of a wide picture", hud::Place::edges, aspect,
              [](Gx& g) {
                  g.quad(-106.7f, 0, 320, 240), g.quad(320, 0, 746.7f, 240);
                  g.quad(-106.7f, 240, 320, 480), g.quad(320, 240, 746.7f, 480), g.quad(16, 430, 152, 460);
              },
              {{0, kLeave, "a quarter"}, {3, kLeave, "another"}, {4, 0, "the logo"}}, 5);
        // The first letter of a line, its cell higher than the box.
        scene("a letter in a low box", hud::Place::edges, aspect,
              [](Gx& g) { g.quad(87, 150, 553, 212), g.quad(92, 146, 114, 191); },
              {{0, 320, "the box"}, {1, 320, "the letter"}}, 2);
        test_parted(aspect);
        hud::set_own_places(false);
        hud::set_line_gap(0.03f);
        hud::set_together(true);
        scene("parts kept together", hud::Place::edges, aspect, one_view, {{0, 320, "a part at the left"}, {1, 320, "a part at the right"}, {3, kLeave, "a full-screen fade"}}, 10);
        const auto row = [](Gx& g) {
            for (int i = 0; i < 5; ++i) g.quad(float(20 + 121 * i), 100, float(136 + 121 * i), 200);  // side by side, from 20 to 620
        };
        scene("a row kept together", hud::Place::edges, aspect, row, {{0, 320, "its first part"}, {4, 320, "its last"}}, 5);
        // A label put away beside the view, and a row on its way in: a bar, its first word in the view, the next not yet.
        scene("beside the view", hud::Place::edges, aspect,
              [](Gx& g) {
                  g.quad(-66, 10, -42, 30), g.quad(-36, 10, -12, 30);
                  g.quad(500, 200, 1000, 240), g.quad(520, 205, 560, 235), g.quad(700, 205, 740, 235);
              },
              {{0, 0, "the label's first letter"}, {1, 0, "its last"}, {3, 320, "the word in the view"}, {4, 320, "the next"}}, 5);
        hud::set_together(false);
        scene("the same row on its own", hud::Place::edges, aspect, row, {{0, kLeave, "its first part"}, {4, kLeave, "its last"}}, 5);
    }
    // A whole picture kept, and drawn again in a frame without a scene (the picture behind a pause menu).
    {
        hud::set_place(hud::Place::edges);
        hud::set_keeps_pictures(true);
        constexpr float w = 4.0f / 3.0f;
        Gx g;
        g_test_widening = w;
        g.setup(), g.quad(20, 20, 120, 60), g.backdrop(w), g.copy_texture(0, 0, 640, 480);
        auto kept = g.end();
        check(kept && kept->draws.size() == 2 && close(span_of(*kept, 0).x1, 120 / w), "a part of a picture kept is placed");
        int32_t picture = -1;
        if (kept)
            for (const gx::Copy& c : kept->copies)
                if (!c.to_xfb) picture = c.texture;
        check(picture >= 0, "the picture kept has a texture");
        const auto drawn_again = [&](int32_t texture, float shown, const char* what) {
            g_test_widening = 1.0f;
            g.setup(), g.quad(0, 0, 640, 480), g.quad(20, 20, 120, 60);
            auto f = g.end();
            g_test_widening = w;
            if (!f || f->draws.size() != 2) return check(false, std::string(what) + ": two draws");
            f->draws[0].textures[0] = texture;
            check(close(hud::place(*f), shown), std::string(what) + ": the frame's shape");
            check(close(span_of(*f, 0).x1, 640) && close(span_of(*f, 1).x1, 120 / shown), std::string(what) + ": its parts");
            gx::recycle_frame(std::move(f));
        };
        drawn_again(picture, w, "a wide picture drawn again");
        drawn_again(picture + 1000, 1.0f, "another picture");
        hud::set_keeps_pictures(false);
        if (kept) gx::recycle_frame(std::move(kept));
        g_test_widening = 1.0f;
    }
    // At 4:3 nothing is touched at all.
    scene("4:3", hud::Place::edges, 4.0f / 3.0f, [](Gx& g) { g.quad(20, 20, 120, 60); }, {{0, kLeave, "a part"}}, 1);

    // The rule on its own.
    float a = 0;
    check(hud::anchor_of(hud::Place::edges, 0, 640, 100, 200, false, a) && a == 0, "centre 150 of 640: the left edge");
    check(hud::anchor_of(hud::Place::edges, 0, 640, 190, 250, false, a) && a == 320, "centre 220: the middle, as the rest of the middle third");
    check(hud::anchor_of(hud::Place::edges, 0, 640, 100, 200, true, a) && a == 320, "a mark over an object: the middle");
    check(hud::anchor_of(hud::Place::stretched, 0, 640, 100, 200, true, a) && a == 320, "... stretched too");
    check(hud::anchor_of(hud::Place::edges, 0, 640, 420, 520, false, a) && a == 640, "centre 470: the right edge");
    check(hud::anchor_of(hud::Place::edges, 0, 640, 80, 306, false, a) && a == 320, "centre 193 but reaching the middle: the middle");
    check(hud::anchor_of(hud::Place::edges, 0, 640, 334, 560, false, a) && a == 320, "... and from the right");
    check(!hud::anchor_of(hud::Place::edges, 0, 640, 32, 608, false, a), "576 of 640 wide (90%) fills the view");
    check(hud::anchor_of(hud::Place::edges, 0, 640, 33, 607, false, a), "574 of 640 doesn't");
    check(!hud::anchor_of(hud::Place::edges, 0, 640, -200, 800, false, a), "wider than the view fills it");
    check(!hud::anchor_of(hud::Place::stretched, 0, 640, 100, 200, false, a), "stretched: nothing is placed");
}

// ---- Which frames are wide, and cameras narrowed back ----

std::vector<std::pair<uint64_t, float>> g_told;  // what the sink was told

// Where draw `i` lands down the EFB, in pixels (as hud.cpp finds a flat draw's extent).
Span span_down(const gx::Frame& f, size_t i) {
    Span s;
    const gx::Draw& d = f.draws[i];
    const gx::State st = f.states[d.state];
    const float* row = st.projection[1];
    const float* wrow = st.projection[3];
    const float flip = st.pixel_center[1] < 0 ? 1.0f : -1.0f;
    for (uint32_t k = 0; k < d.index_count; ++k) {
        const uint32_t v = d.direct ? d.first_index + k : f.indices[d.first_index + k];
        const float* pos = d.pipeline.small_vertices == gx::kLayoutGround ? f.ground[v].pos
                           : d.pipeline.small_vertices == gx::kLayoutLit  ? f.lit[v].pos
                           : d.pipeline.small_vertices == gx::kLayoutTiny ? f.tiny[v].pos
                           : d.pipeline.small_vertices                    ? f.small[v].pos
                                                                          : f.vertices[v].pos;
        const float y = row[0] * pos[0] + row[1] * pos[1] + row[2] * pos[2] + row[3];
        const float w = wrow[0] * pos[0] + wrow[1] * pos[1] + wrow[2] * pos[2] + wrow[3];
        const float py = d.viewport[1] + (1 - flip * y / w) * 0.5f * d.viewport[3];
        s.x0 = std::min(s.x0, py), s.x1 = std::max(s.x1, py);
    }
    return s;
}

// A game that widens its cameras itself (set_flat_cameras): a perspective drawing still 4:3 in a
// widened picture is the HUD's, and one in a viewport of its own is placed by that viewport.
void test_flat_cameras() {
    hud::set_widening_source([] { return g_test_widening; });
    hud::set_follows_world(nullptr);
    const auto parts = [](Gx& g) {
        g.perspective(4.0f / 3.0f);
        g.quad(-0.9f, 0.5f, -0.7f, 0.7f, true, -1);  // 0: a 3D part at the left, over the whole screen
        g.quad(-0.1f, 0.5f, 0.1f, 0.7f, true, -1);   // 1: one in the middle
        g.view(480, 340, 128, 96), g.scissor(480, 340, 128, 96);
        g.quad(-0.5f, -0.5f, 0.5f, 0.5f, true, -1);  // 2: a map at the right, in its own viewport
    };
    for (const float aspect : {16.0f / 9.0f, 64.0f / 27.0f}) {
        hud::set_flat_cameras(true);
        scene("4:3 cameras are the HUD's", hud::Place::edges, aspect, parts,
              {{0, 0, "a 3D part at the left"}, {1, 320, "a 3D part in the middle"}, {2, 640, "a map in its own viewport", true}}, 3);
        // Targets drawn so, one beside the score: about the middle, wherever they are, and no part of its line.
        const auto targets = [](Gx& g) {
            g.quad(30, 100, 200, 130);  // 0: the score
            g.perspective(4.0f / 3.0f);
            g.quad(-0.45f, 0.4f, -0.25f, 0.5f, true, -1);  // 1
            g.quad(-0.9f, -0.5f, -0.7f, -0.3f, true, -1);  // 2
        };
        hud::set_models_follow(true);
        for (const hud::Place place : {hud::Place::edges, hud::Place::stretched})
            scene("targets under a 4:3 camera", place, aspect, targets,
                  {{0, place == hud::Place::edges ? 0 : kLeave, "the score"}, {1, 320, "the target beside it"}, {2, 320, "a target at the left"}}, 3);
        hud::set_models_follow(false);
        hud::set_flat_cameras(false);
        scene("4:3 cameras are cameras", hud::Place::edges, aspect, parts,
              {{0, kLeave, "a 3D part at the left"}, {2, kLeave, "a map in its own viewport"}}, 3);
    }
    g_test_widening = 1.0f;
}

// The HUD moved in from the screen's edges (a custom placement): the rule, then frames at the
// game's own shape and widened.
void test_insets() {
    float dx = 0, dy = 0;
    check(hud::inset_of(0, 640, 0, 480, 20, 120, 20, 60, 0.1f, 0.05f, dx, dy) && close(dx, 64) && close(dy, 24),
          "insets: a part at the top left moves right and down");
    check(hud::inset_of(0, 640, 0, 480, 500, 600, 420, 460, 0.1f, 0.05f, dx, dy) && close(dx, -64) && close(dy, -24),
          "insets: a part at the bottom right moves left and up");
    check(hud::inset_of(0, 640, 0, 480, 20, 120, 220, 260, 0.1f, 0.05f, dx, dy) && close(dx, 64) && dy == 0,
          "insets: a part at the left halfway down moves across only");
    check(!hud::inset_of(0, 640, 0, 480, 270, 370, 20, 60, 0.1f, 0.05f, dx, dy), "insets: a part in the middle third stays");
    check(!hud::inset_of(0, 640, 0, 480, 20, 330, 20, 60, 0.1f, 0.05f, dx, dy), "insets: a part reaching the middle from a side stays");
    check(!hud::inset_of(0, 640, 0, 480, 0, 640, 0, 40, 0.1f, 0.05f, dx, dy), "insets: a bar across the view stays");
    check(!hud::inset_of(0, 640, 0, 480, 20, 120, 20, 60, 0, 0, dx, dy), "insets: none, nothing moves");

    hud::set_widening_source([] { return g_test_widening; });
    hud::set_follows_world(nullptr);
    hud::set_place(hud::Place::edges);
    const auto parts = [](Gx& g) {
        g.quad(20, 20, 120, 60);     // 0: top left
        g.quad(488, 420, 588, 460);  // 1: bottom right
        g.quad(254, 20, 354, 60);    // 2: top middle
        g.quad(20, 220, 120, 260);   // 3: the left, halfway down
    };
    for (const float aspect : {4.0f / 3.0f, 16.0f / 9.0f}) {
        const float w = aspect / (4.0f / 3.0f);
        Gx g;
        g_test_widening = w;
        hud::set_insets(0, 0);
        g.setup(), parts(g), g.backdrop(w);
        auto plain = g.end();
        hud::set_insets(0.1f, 0.05f);
        g.setup(), parts(g), g.backdrop(w);
        auto moved = g.end();
        hud::set_insets(0, 0);
        const std::string at = "insets at " + std::to_string(aspect).substr(0, 4) + ": ";
        if (!plain || !moved || plain->draws.size() != 5 || moved->draws.size() != 5) {
            check(false, at + "the scene records 5 draws");
            continue;
        }
        const struct {
            size_t draw;
            float dx, dy;
            const char* what;
        } expects[] = {{0, 64, 24, "the top left part"}, {1, -64, -24, "the bottom right part"}, {2, 0, 0, "the top middle part"},
                       {3, 64, 0, "the left part halfway down"}};
        for (const auto& e : expects) {
            const Span ox = span_of(*plain, e.draw), nx = span_of(*moved, e.draw);
            const Span oy = span_down(*plain, e.draw), ny = span_down(*moved, e.draw);
            check(close(nx.x0 - ox.x0, e.dx, 0.05f) && close(nx.x1 - ox.x1, e.dx, 0.05f) && close(ny.x0 - oy.x0, e.dy, 0.05f) &&
                      close(ny.x1 - oy.x1, e.dy, 0.05f),
                  at + e.what + " moves by " + std::to_string(e.dx) + ", " + std::to_string(e.dy) + " (is " + std::to_string(nx.x0 - ox.x0) + ", " +
                      std::to_string(ny.x0 - oy.x0) + ")");
        }
        gx::recycle_frame(std::move(plain));
        gx::recycle_frame(std::move(moved));
    }
    g_test_widening = 1.0f;
}

void test_frames() {
    hud::set_place(hud::Place::edges);
    hud::set_shown_sink([](uint64_t serial, float w) { g_told.emplace_back(serial, w); });
    const float w = 4.0f / 3.0f;  // 16:9
    g_test_widening = w;
    const auto x_scale = [](const gx::Frame& f, size_t i) { return f.states[f.draws[i].state].projection[0][0]; };
    {
        // A scene: shown wide (the recorder placed it as it ended), its camera left widened.
        Gx g;
        g_told.clear();
        g.setup(), g.quad(20, 20, 120, 60), g.backdrop(w);
        auto f = g.end();
        check(f && !g_told.empty() && g_told.back().first == f->serial && g_told.back().second == w,
              "a frame with a camera across it is shown wide (the sink hears so, by its serial)");
        check(f && close(x_scale(*f, 1), 1.3f / (4.0f / 3.0f * w), 1e-5f), "... and its camera stays widened");
        if (f) gx::recycle_frame(std::move(f));
    }
    {
        // A menu: flat drawing and a model in a small window, its camera widened by the setter;
        // and a shadow's square frustum in a corner. Shown 4:3, the model narrowed back.
        Gx g;
        g_told.clear();
        g.setup(), g.quad(20, 20, 120, 60);
        g.view(400, 200, 200, 150), g.scissor(400, 200, 200, 150);
        g.perspective(200.0f / 150.0f * w), g.quad(-0.2f, -0.2f, 0.2f, 0.2f, true, -1);  // 1
        g.view(0, 0, 128, 128), g.scissor(0, 0, 128, 128);
        g.perspective(1.0f), g.quad(-0.2f, -0.2f, 0.2f, 0.2f, true, -1);  // 2
        auto f = g.end();
        check(f && f->draws.size() == 3, "the menu records 3 draws");
        if (f && f->draws.size() == 3) {
            check(!g_told.empty() && g_told.back().second == 1.0f, "a frame without a scene is shown 4:3");
            check(close(x_scale(*f, 1), 1.3f / (200.0f / 150.0f), 1e-5f), "a widened camera in it is narrowed back to its viewport's shape");
            check(close(x_scale(*f, 2), 1.3f, 1e-6f), "the shadow's square frustum is left alone");
            check(close(span_of(*f, 0).x0, 20) && close(span_of(*f, 0).x1, 120), "flat drawing is left alone");
        }
        if (f) gx::recycle_frame(std::move(f));
    }
    {
        // A frame of the game's 2D alone (a menu through the screen-space matrix, its projection from
        // the widened setter): no scene, and not narrowed (its matrix already makes up for the aspect).
        hud::set_screen_space([](const gx::Draw& d) { return d.primitive == 888; });
        Gx g;
        g_told.clear();
        g.setup(), g.perspective(4.0f / 3.0f * w);
        gx::set_primitive_serial(888);
        g.quad(-0.5f, -0.5f, 0.5f, 0.5f, true, -1);
        gx::set_primitive_serial(0);
        auto f = g.end();
        check(f && !g_told.empty() && g_told.back().second == 1.0f, "a frame of screen-space 2D alone is shown 4:3");
        check(f && close(x_scale(*f, 0), 1.3f / (4.0f / 3.0f * w), 1e-6f), "... and its projection isn't narrowed");
        if (f) gx::recycle_frame(std::move(f));
        hud::set_screen_space(nullptr);
    }
    {
        // Two views side by side, half the frame each: together a scene.
        Gx g;
        g_told.clear();
        g.setup();
        g.view(0, 0, 320, 480), g.perspective(320.0f / 480.0f * w), g.quad(-0.2f, -0.2f, 0.2f, 0.2f, true, -1);
        g.view(320, 0, 320, 480), g.quad(-0.2f, -0.2f, 0.2f, 0.2f, true, -1);
        auto f = g.end();
        check(f && !g_told.empty() && g_told.back().second == w, "two views side by side make a scene");
        if (f) gx::recycle_frame(std::move(f));
    }
    {
        // At 4:3 nothing is decided: shown 4:3, the states as recorded.
        g_test_widening = 1.0f;
        Gx g;
        g_told.clear();
        g.setup(), g.view(400, 200, 200, 150), g.perspective(2.0f), g.quad(-0.2f, -0.2f, 0.2f, 0.2f, true, -1);
        auto f = g.end();
        check(f && !g_told.empty() && g_told.back().second == 1.0f && close(x_scale(*f, 0), 1.3f / 2.0f, 1e-6f), "at 4:3 nothing changes");
        if (f) gx::recycle_frame(std::move(f));
    }
    hud::set_shown_sink(nullptr);

    // The rule that tells a widened camera.
    check(hud::was_widened(1.3f / (4.0f / 3.0f * w), 1.3f, 640, 480, w), "4:3 times the widening in a 4:3 viewport: widened");
    check(!hud::was_widened(1.3f / (4.0f / 3.0f), 1.3f, 640, 480, w), "4:3 in a 4:3 viewport: not");
    check(!hud::was_widened(1.0f, 1.0f, 128, -128, w), "a square frustum in a square viewport: not");
    check(!hud::was_widened(0.0f, 1.0f, 640, 480, w), "no x scale: not");
}

// ---- The game's side ----

void test_game_side() {
    enhance::set_aspect(4.0f / 3.0f, avf::Hud::edges);
    check(enhance::widened(4.0f / 3.0f) == 4.0f / 3.0f && enhance::widening() == 1.0f, "at 4:3 the setter's aspect is its own");
    enhance::set_aspect(16.0f / 9.0f, avf::Hud::edges);
    check(close(enhance::widened(4.0f / 3.0f), 16.0f / 9.0f, 1e-6f), "at 16:9, 4:3 becomes 16:9");
    check(close(enhance::widened(8.0f / 3.0f), 32.0f / 9.0f, 1e-6f), "and any other aspect widens as much");
    enhance::set_aspect(64.0f / 27.0f, avf::Hud::edges);
    check(close(enhance::widening(), 16.0f / 9.0f, 1e-6f), "21:9 is 16/9 times 4:3");
    enhance::set_aspect(8.0f, avf::Hud::edges);
    check(enhance::widening() == 3.0f, "wider than 4:1 is held to 4:1");
    enhance::set_aspect(1.0f, avf::Hud::edges);
    check(enhance::widening() == 1.0f, "narrower than 4:3 is 4:3");
    // A game with a wide picture of its own (F-Zero): widened from that shape on, and shown at it.
    enhance::set_aspect(64.0f / 27.0f, avf::Hud::edges);
    enhance::set_own_shape(16.0f / 9.0f);
    check(close(enhance::widening(), 4.0f / 3.0f, 1e-5f) && close(enhance::picture_widening(), 16.0f / 9.0f, 1e-5f),
          "21:9 over a game's own 16:9 is 4/3 wider, and 16/9 over 4:3");
    enhance::set_aspect(16.0f / 9.0f, avf::Hud::edges);
    check(enhance::widening() == 1.0f, "a game's own 16:9 at 16:9 isn't widened");
    enhance::set_aspect(4.0f / 3.0f, avf::Hud::edges);
    check(enhance::widening() == 1.0f && close(enhance::picture_widening(), 4.0f / 3.0f, 1e-5f), "nor is it narrowed at 4:3");
    {
        Gx g;
        g.setup(), g.quad(20, 20, 120, 60);
        auto f = g.end();
        if (f) enhance::frame_taken(f->serial);
        check(f && close(enhance::shown_aspect(), 16.0f / 9.0f, 1e-5f), "its flat frame is shown 16:9");
        if (f) gx::recycle_frame(std::move(f));
    }
    enhance::set_own_shape(4.0f / 3.0f);
    {
        const auto r = enhance::replacements();
        check(r.size() == 2 && r[0].address == 0x8020CD80u && r[1].address == 0x801DA638u,
              "two wrappers: the perspective setter, C_MTXLightPerspective");
        // A game whose table has no perspective setter: no wider picture, and nothing stops.
        check(enhance::aspect_supported(), "a wider picture where the build has the setter");
        static qilin::Build without = qilin::pinned_build();
        without.places = {};
        qilin::set_running_build(without);
        check(!enhance::aspect_supported() && enhance::replacements().empty(), "none where it hasn't");
        qilin::set_running_build(qilin::pinned_build());
        enhance::replacements();
    }

    // A frame's shape travels by its serial: placed by the recorder, taken by the main thread.
    enhance::set_aspect(16.0f / 9.0f, avf::Hud::edges);  // (gives hud enhance's own widening and sink)
    Gx g;
    g.setup(), g.backdrop(enhance::widening());
    auto wide = g.end();
    g.setup(), g.quad(20, 20, 120, 60);
    auto flat = g.end();
    check(wide && flat && wide->serial != flat->serial, "two frames with serials");
    if (wide && flat) {
        enhance::frame_taken(wide->serial);
        check(close(enhance::shown_aspect(), 16.0f / 9.0f, 1e-5f), "the scene is shown 16:9");
        enhance::frame_taken(flat->serial);
        check(close(enhance::shown_aspect(), 4.0f / 3.0f, 1e-5f), "the flat frame 4:3");
        enhance::frame_taken(flat->serial + 1000);
        check(close(enhance::shown_aspect(), 4.0f / 3.0f, 1e-5f), "a frame never placed keeps the shape before");
    }
    if (wide) gx::recycle_frame(std::move(wide));
    if (flat) gx::recycle_frame(std::move(flat));
    enhance::set_aspect(4.0f / 3.0f, avf::Hud::edges);
}

// The perspective setter (the aspect in f1) and C_MTXLightPerspective (in f2) see the aspect
// widened, both halves of the register; the other arguments as they were.
double g_seen[2][3];
void setter_original(rt::Cpu& c) { g_seen[0][0] = c.ps0[1], g_seen[0][1] = c.ps1[1], g_seen[0][2] = c.ps0[2]; }
void texgen_original(rt::Cpu& c) { g_seen[1][0] = c.ps0[2], g_seen[1][1] = c.ps1[2], g_seen[1][2] = c.ps0[1]; }

void test_aspects() {
    const auto r = enhance::replacements();
    const auto run = [&](size_t i, unsigned reg, unsigned other) {
        rt::Cpu c{};
        c.ps0[reg] = c.ps1[reg] = double(4.0f / 3.0f);
        c.ps0[other] = c.ps1[other] = 0.5;
        r[i].fn(c);
    };
    enhance::set_aspect(4.0f / 3.0f, avf::Hud::edges);
    run(0, 1, 2), run(1, 2, 1);
    for (unsigned k = 0; k < 2; ++k)
        check(g_seen[k][0] == double(4.0f / 3.0f) && g_seen[k][1] == g_seen[k][0] && g_seen[k][2] == 0.5,
              std::string(k ? "C_MTXLightPerspective" : "the perspective setter") + " at 4:3: the camera's own aspect");
    enhance::set_aspect(64.0f / 27.0f, avf::Hud::edges);
    run(0, 1, 2), run(1, 2, 1);
    for (unsigned k = 0; k < 2; ++k)
        check(close(float(g_seen[k][0]), 64.0f / 27.0f, 1e-5f) && g_seen[k][1] == g_seen[k][0] && g_seen[k][2] == 0.5,
              std::string(k ? "C_MTXLightPerspective" : "the perspective setter") + " at 21:9: the picture's aspect");
    enhance::set_aspect(4.0f / 3.0f, avf::Hud::edges);
}

// A position matrix written in part (here its translation, and the next slot's first word with
// it) is no longer the matrix its slot's load named: the draws after it have no load to pair by,
// until a whole load names one again. (As Mario Kart: Double Dash!! QilinRecomp's.)
void test_partial_matrix() {
    Gx g;
    g.setup();
    const float view[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    gx::matrix_loaded(0, g.xf, 0x80001000, view);
    g.quad(20, 20, 100, 60);
    gx::matrix_loaded(12, g.xf, 0x80002000, view);
    g.xf[11] = f2u(3);
    gx::xf_changed(11, 2);
    g.quad(120, 20, 200, 60);
    gx::matrix_loaded(0, g.xf, 0x80003000, view);
    g.quad(220, 20, 300, 60);
    const auto f = g.end();
    check(f && f->draws.size() == 3, "a matrix written in part: three draws, each with its state");
    if (!f || f->draws.size() != 3) return;
    const auto& before = f->state_info[f->draws[0].state];
    const auto& partial = f->state_info[f->draws[1].state];
    const auto& after = f->state_info[f->draws[2].state];
    check(before.load[0] != gx::kNoLoad && f->loads[before.load[0]].tag == 0x80001000, "the draw before it keeps its load");
    check(partial.load[0] == gx::kNoLoad && partial.load[1] == gx::kNoLoad && f->draws[1].tag == 0,
          "a write in part takes the load from every slot it reaches");
    check(after.load[0] != gx::kNoLoad && f->loads[after.load[0]].tag == 0x80003000, "a whole load after it names the slot's load again");
}

const rt::FunctionEntry kNoFunctions[] = {{0x80004000u, [](rt::Cpu&) {}}};
const rt::FunctionEntry kWrapped[] = {
    {0x801DA638u, texgen_original}, {0x8020CD80u, setter_original}};

// A frame buffer's lines, as the copy's vertical scale makes them: GXGetNumXfbLines' count, never one more (the
// line after a frame buffer is the game's own memory).
void test_frame_buffer_lines() {
    struct Case {
        uint32_t lines, step, made;
    };
    // PAL's 448 to 528 and to 573, a step that divides the height (one more: 512, not 511), a half-height EFB's 228 to
    // 455, and no scaling.
    for (const Case& k : {Case{448, 217, 528}, Case{448, 200, 573}, Case{480, 240, 512}, Case{228, 128, 455}, Case{448, 256, 448}}) {
        Gx g;
        g.setup(), g.view(0, 0, 640, 480), g.scissor(0, 0, 640, 480), g.perspective();
        g.quad(-0.5f, -0.5f, 0.5f, 0.5f);
        const auto f = g.end(k.lines, k.step);
        const uint32_t made = f && !f->copies.empty() ? f->copies.back().dest_height : 0;
        check(made == k.made, std::to_string(k.lines) + " lines at 256/" + std::to_string(k.step) + ": " + std::to_string(made) + " in the frame buffer, not " +
                                  std::to_string(k.made));
    }
}

void test_texture_expiry() {
    gx::Frame frame;
    uint32_t bp[256]{};
    bp[0x88] = (6u << 20) | (3u << 10) | 3u;  // a 4x4 RGBA8 texture
    const auto use = [&](uint32_t address) {
        bp[0x94] = address >> 5;
        uint32_t width = 0, height = 0;
        return gx::texture_for(bp, 0, frame, width, height);
    };
    const auto released = [&](int32_t id) {
        return std::find(frame.released.begin(), frame.released.end(), id) != frame.released.end();
    };
    constexpr uint32_t kBase = 0x54000;
    const int32_t idle = use(kBase), active = use(kBase + 64);
    const int32_t idle_copy = gx::texture_from_copy(kBase + 128, 4, 4, 6, frame);
    const int32_t active_copy = gx::texture_from_copy(kBase + 192, 4, 4, 6, frame);
    for (unsigned i = 0; i < 300; ++i) gx::textures_end_frame(frame);
    check(use(kBase + 64) == active && use(kBase + 192) == active_copy, "a later cache hit refreshes both kinds of texture");
    for (unsigned i = 0; i < 300; ++i) gx::textures_end_frame(frame);
    check(!released(idle) && !released(idle_copy), "unused texture entries are retained for 600 frames");
    gx::textures_end_frame(frame);
    check(released(idle), "unused texture entries are released on frame 601");
    // An EFB copy exists only on the GPU (its memory never got the copy's texels): unused, it stays
    // while its memory holds what it did.
    check(!released(idle_copy), "an unused EFB copy whose memory is unchanged is kept");
    check(!released(active) && !released(active_copy), "refreshed texture entries keep their own deadline");
    for (unsigned i = 0; i < 299; ++i) gx::textures_end_frame(frame);
    check(!released(active) && !released(active_copy), "refreshed entries remain until 600 frames after their hit");
    gx::textures_end_frame(frame);
    check(released(active), "refreshed entries expire on their new deadline");
    check(!released(active_copy), "a refreshed EFB copy with unchanged memory is kept past its deadline");
    for (unsigned i = 0; i < 1200; ++i) gx::textures_end_frame(frame);
    check(!released(idle_copy) && !released(active_copy), "unchanged EFB copies are kept however long they go unused");
    // The game writes over one copy's memory: it can never be found again, so it goes at a sweep.
    rt::guest_ptr(0x80000000u | (kBase + 192))[5] ^= 0x5Au;
    for (unsigned i = 0; i < 601; ++i) gx::textures_end_frame(frame);
    check(released(active_copy), "an unused EFB copy goes once its memory has changed");
    check(!released(idle_copy), "...and only that one");
    check(use(kBase + 128) == idle_copy, "an EFB copy kept unused is found again at its address");
}

void test_indexed_tiles() {
    // Exercise the expanded palette with right and bottom clipped tiles,
    // including a C4 row whose last pixel uses only the high nibble.
    for (unsigned format : {8u, 9u}) {
        const bool four_bit = format == 8;
        const unsigned tile_height = four_bit ? 8 : 4;
        const unsigned row_bytes = four_bit ? 4 : 8;
        const unsigned width = four_bit ? 11 : 35;
        const unsigned height = four_bit ? 9 : 31;
        const unsigned tile_columns = (width + 7) / 8;
        std::vector<uint8_t> src(gx::texture_bytes(format, width, height));
        for (unsigned i = 0; i < src.size(); ++i) src[i] = uint8_t(i * 47 + 17);
        std::array<uint8_t, 512> palette{};
        for (unsigned i = 0; i < 256; ++i) {
            palette[2 * i] = uint8_t(255 - i);
            palette[2 * i + 1] = uint8_t(i);
        }
        std::vector<uint8_t> image(width * height * 4 + 8, 0xCB);
        gx::decode_texture(format, src.data(), width, height, palette.data(), 0, image.data() + 4);
        bool match = true;
        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                const unsigned tile = (y / tile_height) * tile_columns + x / 8;
                const unsigned row = tile * 32 + (y % tile_height) * row_bytes;
                const unsigned value = four_bit ? (src[row + (x % 8) / 2] >> ((x & 1) ? 0 : 4)) & 15
                                                : src[row + x % 8];
                const uint8_t index = uint8_t(value);
                const uint8_t expected[] = {index, index, index, uint8_t(255 - index)};
                match &= std::memcmp(expected, image.data() + 4 + (y * width + x) * 4, sizeof expected) == 0;
            }
        }
        check(match, four_bit ? "GX C4 clipped tile palette lookup" : "GX C8 clipped tile palette lookup");
        for (unsigned i = 0; i < 4; ++i)
            check(image[i] == 0xCB && image[image.size() - i - 1] == 0xCB,
                  "GX indexed decode stays inside the output rectangle");
    }
}

void test_cmpr_palette_modes() {
    // A 7x5 tile clips the right and bottom blocks. The selector row visits
    // all four palette entries, including the transparent averaged colour.
    const std::array<uint8_t, 32> src{
        0xf8, 0x00, 0x00, 0x1f, 0x1b, 0x1b, 0x1b, 0x1b,
        0x00, 0x1f, 0xf8, 0x00, 0x1b, 0x1b, 0x1b, 0x1b,
        0x07, 0xe0, 0x07, 0xe0, 0x1b, 0x1b, 0x1b, 0x1b,
        0x00, 0x1f, 0xf8, 0x00, 0xff, 0xff, 0xff, 0xff,
    };
    constexpr uint8_t colors[4][4][4] = {
        {{255, 0, 0, 255}, {0, 0, 255, 255}, {159, 0, 95, 255}, {95, 0, 159, 255}},
        {{0, 0, 255, 255}, {255, 0, 0, 255}, {127, 0, 127, 255}, {127, 0, 127, 0}},
        {{0, 255, 0, 255}, {0, 255, 0, 255}, {0, 255, 0, 255}, {0, 255, 0, 0}},
        {{127, 0, 127, 0}, {127, 0, 127, 0}, {127, 0, 127, 0}, {127, 0, 127, 0}},
    };
    std::array<uint8_t, 7 * 5 * 4 + 2> image{};
    image.front() = 0xa5;
    image.back() = 0x5a;
    gx::decode_texture(14, src.data(), 7, 5, nullptr, 0, image.data() + 1);
    bool match = true;
    for (unsigned y = 0; y < 5; ++y) {
        for (unsigned x = 0; x < 7; ++x) {
            const unsigned block = (y / 4) * 2 + x / 4;
            match &= std::memcmp(image.data() + 1 + (y * 7 + x) * 4, colors[block][x % 4], 4) == 0;
        }
    }
    check(match, "CMPR opaque and transparent palette modes in clipped blocks");
    check(image.front() == 0xa5 && image.back() == 0x5a, "CMPR decode stays inside the output rectangle");
}

void test_rgb16_tiles() {
    // Each 4x4 block has the same four source words, shifted by one entry
    // between blocks. Compare the whole 7x5 image, including clipped edges.
    constexpr std::array<uint16_t, 4> words{0xf800, 0x07e0, 0x481f, 0x8000};
    constexpr uint8_t expected[2][4][4] = {
        {{255, 0, 0, 255}, {0, 255, 0, 255}, {74, 0, 255, 255}, {132, 0, 0, 255}},
        {{247, 0, 0, 255}, {119, 238, 0, 0}, {136, 17, 255, 146}, {0, 0, 0, 255}},
    };
    std::array<uint8_t, 128> src{};
    for (unsigned block = 0; block < 4; ++block) {
        for (unsigned i = 0; i < 16; ++i) {
            const uint16_t word = words[(block + i) % words.size()];
            src[block * 32 + i * 2] = uint8_t(word >> 8);
            src[block * 32 + i * 2 + 1] = uint8_t(word);
        }
    }
    for (unsigned format = 4; format <= 5; ++format) {
        std::array<uint8_t, 7 * 5 * 4 + 2> image{};
        image.front() = 0xa5;
        image.back() = 0x5a;
        gx::decode_texture(format, src.data(), 7, 5, nullptr, 0, image.data() + 1);
        bool match = true;
        for (unsigned y = 0; y < 5; ++y) {
            for (unsigned x = 0; x < 7; ++x) {
                const unsigned block = (y / 4) * 2 + x / 4;
                const unsigned index = (block + x) % 4;
                match &= std::memcmp(image.data() + 1 + (y * 7 + x) * 4, expected[format - 4][index], 4) == 0;
            }
        }
        check(match, format == 4 ? "RGB565 full and clipped tiles" : "RGB5A3 full and clipped tiles");
        check(image.front() == 0xa5 && image.back() == 0x5a, "16-bit texture decode stays inside the output rectangle");
    }
}

void test_rgba8_tiles() {
    // A 7x6 image has one full tile and three clipped tiles. Fill the AR and
    // GB planes with different bytes and check every channel and output guard.
    constexpr unsigned width = 7, height = 6;
    std::array<uint8_t, 4 * 64> src{};
    for (unsigned i = 0; i < src.size(); ++i) src[i] = uint8_t(i);
    std::array<uint8_t, width * height * 4 + 2> image{};
    image.front() = 0xD1;
    image.back() = 0xE2;
    gx::decode_texture(6, src.data(), width, height, nullptr, 0, image.data() + 1);

    bool pixels_match = true;
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const unsigned tile = (y / 4) * 2 + x / 4;
            const unsigned ar = tile * 64 + ((y % 4) * 4 + x % 4) * 2;
            const uint8_t expected[] = {src[ar + 1], src[ar + 32], src[ar + 33], src[ar]};
            pixels_match &= std::memcmp(expected, image.data() + 1 + (y * width + x) * 4, sizeof expected) == 0;
        }
    }
    check(pixels_match, "full and clipped GX RGBA8 tiles produce the same channel order");
    check(image.front() == 0xD1 && image.back() == 0xE2, "GX RGBA8 decode stays inside the output rectangle");
}

void test_hashes() {
    std::mt19937 random(1);
    std::vector<uint8_t> bytes(1000);
    for (uint8_t& b : bytes) b = uint8_t(random());
    // The vector form makes the plain one's lanes.
    uint64_t vector[8] = {1, 2, 3, 4, 5, 6, 7, 8}, plain[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    avf::hash_detail::stripes(bytes.data() + 1, 15, vector), avf::hash_detail::stripes_plain(bytes.data() + 1, 15, plain);
    check(std::equal(std::begin(vector), std::end(vector), std::begin(plain)), "hash: SSE2 or NEON makes the lanes the plain form does");
    // Every bit counts, wherever it is; so does the length; so does the order of two pieces.
    unsigned missed = 0;
    for (const size_t n : {size_t{1}, size_t{63}, size_t{64}, size_t{65}, size_t{200}, size_t{1000}}) {
        const uint64_t h = avf::hash_bytes(bytes.data(), n);
        for (size_t bit = 0; bit < 8 * n; ++bit) {
            bytes[bit / 8] ^= uint8_t(1u << (bit % 8));
            missed += avf::hash_bytes(bytes.data(), n) == h;
            bytes[bit / 8] ^= uint8_t(1u << (bit % 8));
        }
    }
    check(missed == 0, "hash: a change of any one bit changes it");
    const std::vector<uint8_t> zeros(256);
    check(avf::hash_bytes(zeros.data(), 64) != avf::hash_bytes(zeros.data(), 128) && avf::hash_bytes(zeros.data(), 3) != avf::hash_bytes(zeros.data(), 4),
          "hash: zeros of another length are something else");
    std::vector<uint8_t> turned(bytes.begin() + 64, bytes.begin() + 128);
    turned.insert(turned.end(), bytes.begin(), bytes.begin() + 64);
    check(avf::hash_bytes(turned.data(), 128) != avf::hash_bytes(bytes.data(), 128), "hash: the same pieces in another order are something else");
}

// The intensity formats and the palettes' three, against a plain reading of each texel: whole tiles
// (taken many texels at a time) and clipped ones.
void test_tiles_against_texels() {
    constexpr unsigned width = 27, height = 21;
    const auto nibble = [](unsigned v) { return uint8_t((v & 15) * 17); };
    const auto five = [](unsigned v) { return uint8_t((v & 31) << 3 | (v & 31) >> 2); };
    const auto six = [](unsigned v) { return uint8_t((v & 63) << 2 | (v & 63) >> 4); };
    const auto three = [](unsigned v) { return uint8_t((v & 7) << 5 | (v & 7) << 2 | (v & 7) >> 1); };
    std::array<uint8_t, 512> palette{};
    uint32_t seed = 12345;
    const auto next = [&seed] { return uint8_t((seed = seed * 1664525u + 1013904223u) >> 24); };
    for (uint8_t& b : palette) b = next();
    for (const unsigned format : {0u, 1u, 2u, 3u, 8u, 9u})
        for (unsigned tf = 0; tf < (format >= 8 ? 3u : 1u); ++tf) {
            const unsigned tile_w = format == 3 ? 4 : 8, tile_h = format == 0 || format == 8 ? 8 : 4, across = (width + tile_w - 1) / tile_w;
            std::vector<uint8_t> src(gx::texture_bytes(format, width, height));
            for (uint8_t& b : src) b = next();
            std::vector<uint8_t> image(width * height * 4 + 2, 0x77);
            gx::decode_texture(format, src.data(), width, height, palette.data(), tf, image.data() + 1);
            unsigned wrong = 0;
            for (unsigned y = 0; y < height; ++y)
                for (unsigned x = 0; x < width; ++x) {
                    const uint8_t* tile = src.data() + 32 * (y / tile_h * across + x / tile_w);
                    const unsigned i = y % tile_h * tile_w + x % tile_w;
                    const unsigned four = tile[i / 2] >> (i & 1 ? 0 : 4) & 15;
                    uint8_t want[4];
                    const auto intensity = [&](uint8_t v, uint8_t a) { want[0] = want[1] = want[2] = v, want[3] = a; };
                    if (format == 0) intensity(nibble(four), nibble(four));
                    else if (format == 1) intensity(tile[i], tile[i]);
                    else if (format == 2) intensity(nibble(tile[i]), nibble(tile[i] >> 4u));
                    else if (format == 3) intensity(tile[2 * i + 1], tile[2 * i]);
                    else {
                        const unsigned index = format == 8 ? four : tile[i], v = unsigned(palette[2 * index]) << 8 | palette[2 * index + 1];
                        if (tf == 0) intensity(uint8_t(v), uint8_t(v >> 8));
                        else if (tf == 1) want[0] = five(v >> 11), want[1] = six(v >> 5), want[2] = five(v), want[3] = 255;
                        else if (v & 0x8000) want[0] = five(v >> 10), want[1] = five(v >> 5), want[2] = five(v), want[3] = 255;
                        else want[0] = nibble(v >> 8), want[1] = nibble(v >> 4), want[2] = nibble(v), want[3] = three(v >> 12);
                    }
                    wrong += std::memcmp(want, image.data() + 1 + 4 * (y * width + x), 4) != 0;
                }
            check(wrong == 0 && image.front() == 0x77 && image.back() == 0x77, "GX tiles decoded many texels at a time are the texels one by one");
        }
    // CMPR: four 4x4 blocks a tile, each two colours, two more made of them, and two bits a texel.
    const unsigned across = (width + 7) / 8;
    std::vector<uint8_t> src(gx::texture_bytes(14, width, height)), image(width * height * 4);
    for (uint8_t& b : src) b = next();
    gx::decode_texture(14, src.data(), width, height, nullptr, 0, image.data());
    unsigned wrong = 0;
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < width; ++x) {
            const uint8_t* block = src.data() + 32 * (y / 8 * across + x / 8) + 8 * (y % 8 / 4 * 2 + x % 8 / 4);
            const unsigned v0 = unsigned(block[0]) << 8 | block[1], v1 = unsigned(block[2]) << 8 | block[3];
            const unsigned index = unsigned(block[4 + y % 4]) >> (6 - 2 * (x % 4)) & 3;
            const uint8_t a[3] = {five(v0 >> 11), six(v0 >> 5), five(v0)}, b[3] = {five(v1 >> 11), six(v1 >> 5), five(v1)};
            uint8_t want[4] = {0, 0, 0, uint8_t(index == 3 && v0 <= v1 ? 0 : 255)};
            for (unsigned k = 0; k < 3; ++k)
                want[k] = index == 0 ? a[k] : index == 1 ? b[k] : v0 <= v1 ? uint8_t((a[k] + b[k]) / 2)
                        : index == 2 ? uint8_t((a[k] * 5 + b[k] * 3) / 8) : uint8_t((a[k] * 3 + b[k] * 5) / 8);
            wrong += std::memcmp(want, image.data() + 4 * (y * width + x), 4) != 0;
        }
    check(wrong == 0, "CMPR rows decoded together are the texels one by one");
}

}  // namespace

// The vertex decoders (recorder.cpp's check: the one a primitive gets, the general one and the
// reference give the same bytes, or the program ends), on random numbers of every bit pattern: the
// layouts the games use inline, then any other. The commands end where readable memory ends, and
// each indexed array's last element where the main memory does.
void test_decoders() {
    constexpr size_t kPages = 1u << 16;
#if defined(_WIN32)
    auto* const pages = static_cast<uint8_t*>(VirtualAlloc(nullptr, 2 * kPages, MEM_RESERVE, PAGE_NOACCESS));
    const bool have = pages && VirtualAlloc(pages, kPages, MEM_COMMIT, PAGE_READWRITE);
#else
    void* const got = mmap(nullptr, 2 * kPages, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    auto* const pages = got == MAP_FAILED ? nullptr : static_cast<uint8_t*>(got);
    const bool have = pages && mprotect(pages, kPages, PROT_READ | PROT_WRITE) == 0;
#endif
    check(have, "memory that ends where it should");
    if (!have) return;
    uint32_t seed = 0x2545F491u;
    const auto random = [&](uint32_t below) {
        seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
        return uint32_t((uint64_t{seed} * below) >> 32);
    };
    uint8_t* const memory = rt::guest_ptr(0x80000000u);
    for (uint32_t i = 0; i < 0x4000; ++i) memory[gx::kMem1Size - 1 - i] = uint8_t(random(256));
    Gx g;
    g.setup();
    gx::check_decoding(true);
    const auto size_of = [](uint32_t fmt) { return fmt <= 1 ? 1u : fmt <= 3 ? 2u : 4u; };
    static constexpr uint32_t kColorSize[6] = {2, 3, 4, 2, 3, 4};
    for (uint32_t round = 0; round < 6000; ++round) {
        const bool games = round % 2 == 0, tangents = round >= 5000;  // (tangents last: once sent, every vertex has them)
        uint32_t lo = 0, hi = 0, a = 0, b = 0, c = 0, bytes = 0;
        const uint32_t format = random(2) ? 4 : 3, colours = games ? random(2) : random(4), uvs = games ? random(4) : random(9);
        const auto how = [&] { return games ? 1u : 1u + random(3); };
        // An attribute's bytes in the commands, its array set up when it has one.
        const auto put = [&](uint32_t kind, uint32_t array, uint32_t element) {
            bytes += kind == 1 ? element : kind - 1;
            const uint32_t stride = random(41);  // (odd ones too, and 0)
            g.CP(0xA0 + array, gx::kMem1Size - element - stride * 255), g.CP(0xB0 + array, stride);
        };
        lo |= random(4) == 0, bytes += lo & 1;
        if (!games && random(4) == 0) lo |= 2u << random(8), ++bytes;
        const uint32_t pos_fmt = games ? format : random(5), nrm_fmt = games ? format : random(5);
        const bool three = games || random(2), nbt = tangents && random(2);
        uint32_t h = how();
        lo |= h << 9, a |= uint32_t(three) | (pos_fmt << 1) | (random(32) << 4), put(h, 0, size_of(pos_fmt) * (three ? 3 : 2));
        if (random(8)) h = how(), lo |= h << 11, a |= (nrm_fmt << 10) | (uint32_t(nbt) << 9), put(h, 1, size_of(nrm_fmt) * (nbt ? 9 : 3));
        for (uint32_t i = 0; i < 2; ++i)
            if (colours >> i & 1) {
                const uint32_t fmt = games ? 5 : random(6);
                h = how(), lo |= h << (13 + 2 * i), a |= fmt << (14 + 4 * i), put(h, 2 + i, kColorSize[fmt]);
            }
        a |= random(2) << 30;
        for (uint32_t i = 0; i < uvs; ++i) {
            const uint32_t two = games || random(2), fmt = games ? format : random(5), word = two | (fmt << 1), shift = random(32);
            h = how(), hi |= h << (2 * i), put(h, 4 + i, size_of(fmt) * (two ? 2 : 1));
            if (i == 0) a |= (word << 21) | (shift << 25);
            else if (i < 4) b |= (word | (shift << 4)) << (9 * (i - 1));
            else if (i == 4) b |= word << 27, c |= shift;
            else c |= (word | (shift << 4)) << (5 + 9 * (i - 5));
        }
        g.CP(0x50, lo), g.CP(0x60, hi), g.CP(0x70, a), g.CP(0x80, b), g.CP(0x90, c), g.CP(0x30, random(1u << 30)), g.CP(0x40, random(1u << 24));
        const uint32_t count = 1 + random(40), length = count * bytes;
        // (16-bit indices reach 255: their high bytes are 0. An index's place is found by going through the attributes.)
        uint8_t* const data = pages + kPages - length;
        for (uint32_t i = 0; i < length; ++i) data[i] = uint8_t(random(256));
        for (uint32_t v = 0; v < count; ++v) {
            uint8_t* p = data + size_t{v} * bytes + (lo & 1);
            for (uint32_t i = 0; i < 8; ++i) p += (lo >> (1 + i)) & 1;
            const auto skip = [&](uint32_t kind, uint32_t element) {
                if (kind == 3) *p = 0;
                p += kind == 0 ? 0 : kind == 1 ? element : kind - 1;
            };
            skip((lo >> 9) & 3, size_of(pos_fmt) * (three ? 3 : 2)), skip((lo >> 11) & 3, size_of(nrm_fmt) * (nbt ? 9 : 3));
            for (uint32_t i = 0; i < 2; ++i) skip((lo >> (13 + 2 * i)) & 3, kColorSize[(a >> (14 + 4 * i)) & 7]);
            for (uint32_t i = 0; i < uvs; ++i) {
                const uint32_t word = i == 0 ? a >> 21 : i < 5 ? b >> (9 * (i - 1)) : c >> (5 + 9 * (i - 5));
                skip((hi >> (2 * i)) & 3, size_of((word >> 1) & 7) * (word & 1 ? 2 : 1));
            }
        }
        gx::record_primitive(g.regs(), 0xB8, data, count);
        if (round % 500 == 499) g.end();
    }
    gx::check_decoding(false);
}

int main() {
    qilin::set_running_build(qilin::pinned_build());  // (the places of GEZE8P, the build these tests are written for: builds.cpp)
    test_rgba8_tiles();
    test_hashes();
    test_tiles_against_texels();
    test_rgb16_tiles();
    test_cmpr_palette_modes();
    test_indexed_tiles();
    rt::init({kNoFunctions, {}, kWrapped});  // guest memory; the wrapped functions' stand-ins
    gx::set_rendering(true);       // (frames are kept for whoever takes them: here, the test)
    test_hud();
    test_flat_cameras();
    test_insets();
    test_frames();
    test_game_side();
    test_aspects();
    test_partial_matrix();
    test_frame_buffer_lines();
    test_texture_expiry();
    test_decoders();
    if (g_failures) {
        std::printf("enhance_test: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::puts("enhance_test: all checks passed");
    return 0;
}
