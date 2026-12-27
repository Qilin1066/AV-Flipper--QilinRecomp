// flipper_interp_test: which of the older frame's states a state's texture matrices are
// blended from (interp.cpp's pair_textures), on frames made by hand: no window, no GPU, no game
// data. Two materials under one position load each scroll from their own older state, never from
// the other's; a material that came or went, another order, another image, texgen, coordinate
// scale or post-transform matrix leaves the newer frame's matrix as it is. Blender::place (what
// the renderer hands the GPU) is held to Blender::states for each case. (The cases are Mario Kart:
// Double Dash!! QilinRecomp's.)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <utility>
#include <vector>

#include "interp.hpp"
#include "between_load.hpp"
#include "video.hpp"
#include "builds.hpp"

// Only the Blender is exercised: no game matrix loader is installed.
namespace avf::mtxtag {
bool installed() { return false; }
}  // namespace avf::mtxtag

namespace {
namespace gx = avf::gx;
namespace interp = avf::interp;
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}
void identity(float* m) {
    std::fill(m, m + 12, 0.0f);
    m[0] = m[5] = m[10] = 1.0f;
}
gx::StateInfo info(uint16_t view, uint32_t load) {
    gx::StateInfo i{};
    std::fill(std::begin(i.load), std::end(i.load), gx::kNoLoad);
    i.view = view;
    i.load[0] = load;
    return i;
}
void add_view(gx::Frame& f) {
    gx::View v{};
    identity(v.m);
    v.has_projection = true;
    v.projection[0] = v.projection[2] = 2.0f;
    v.projection[4] = -1.0f / 399.0f;
    v.projection[5] = -400.0f / 399.0f;
    f.views.push_back(v);
}
// A model at x under the view: one load, and a state drawn with it through a perspective projection.
void add_model(gx::Frame& f, uint16_t view, float x) {
    gx::Load l{};
    l.tag = 0x80001000u;
    l.view = view;
    identity(l.mv);
    l.mv[3] = x;
    gx::State s{};
    std::memcpy(s.posmtx, l.mv, sizeof l.mv);
    s.nrmmtx[0][0] = s.nrmmtx[1][1] = s.nrmmtx[2][2] = 1.0f;
    const auto& p = f.views[view].projection;
    s.projection[0][0] = p[0], s.projection[1][1] = p[2];
    s.projection[2][2] = p[4], s.projection[2][3] = p[5];
    s.projection[3][2] = -1.0f;
    f.state_info.push_back(info(view, uint32_t(f.loads.size())));
    f.loads.push_back(l);
    f.states.push(s);
}
// The model's one state made two materials': texture matrix 0 scrolled to `a` with one image, to `b` with another.
void materials(gx::Frame& f, float a, float b) {
    auto s = f.states[0];
    f.states.clear();
    s.posmtx[30][0] = s.posmtx[31][1] = s.posmtx[32][2] = 1.0f;
    s.posmtx[30][3] = a;
    s.bp[0x94 / 4][0x94 % 4] = 0x100;
    f.states.push(s);
    s.posmtx[30][3] = b;
    s.bp[0x94 / 4][0x94 % 4] = 0x200;
    f.states.push(s);
    f.state_info.push_back(f.state_info[0]);
}
// The blended states at `phase`, whole; and the same as blocks (place) are those bytes.
std::vector<gx::State> blended(interp::Blender& b, const gx::Frame& cur, float phase, const char* what) {
    std::vector<gx::State> out(cur.states.size());
    b.states(cur, phase, out.data());
    b.place(cur, phase);
    const size_t own = cur.states.blocks();
    size_t differ = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        const auto* want = reinterpret_cast<const uint8_t*>(&out[i]);
        const uint32_t* at = b.placed(i);
        for (size_t k = 0; k < gx::States::kBlocks; ++k) {
            const size_t bytes = std::min(gx::States::kBlock, sizeof(gx::State) - k * gx::States::kBlock);
            const uint8_t* got = at[k] < own ? cur.states.block_bytes(at[k]) : b.made()[at[k] - own].bytes;
            differ += std::memcmp(got, want + k * gx::States::kBlock, bytes) != 0;
        }
    }
    if (differ) std::printf("FAIL %s: %zu blocks placed differ from the whole states\n", what, differ), ++failures;
    return out;
}

void texture_materials() {
    gx::Frame prev, cur;
    add_view(prev), add_view(cur);
    add_model(prev, 0, 0), add_model(cur, 0, 0.2f);
    materials(prev, 0.1f, 0.2f);
    materials(cur, 0.12f, 0.22f);
    interp::Blender b;
    check(b.pair(prev, cur) && b.counts().textures == 2, "a model of two materials pairs, both texture matrices blended");
    auto out = blended(b, cur, 0.5f, "two materials");
    check(std::fabs(out[0].posmtx[0][3] - 0.1f) < 1e-5f, "the model is half way");
    check(std::fabs(out[0].posmtx[30][3] - 0.11f) < 1e-5f, "the first material scrolls from its own older state");
    check(std::fabs(out[1].posmtx[30][3] - 0.21f) < 1e-5f, "the second material scrolls from its own, never from the first's");
    const auto first = cur.states[0];
    // One material fewer: which is which isn't known by their order.
    const auto only = cur.states[1];
    cur.states.clear();
    cur.states.push(only);
    cur.state_info.resize(1);
    b.pair(prev, cur);
    out = blended(b, cur, 0.5f, "a material gone");
    check(out[0].posmtx[30][3] == 0.22f && b.counts().textures == 0, "as many materials in one frame as the other, or the newer frame's matrix stays");
    // As many again, in the other order: the images say they aren't the same materials.
    cur.states.push(first);
    cur.state_info.push_back(cur.state_info[0]);
    b.pair(prev, cur);
    out = blended(b, cur, 0.5f, "materials in another order");
    check(out[0].posmtx[30][3] == 0.22f && out[1].posmtx[30][3] == 0.12f, "materials in another order (other images) aren't blended into each other");
}

void changed_texgen() {
    for (unsigned mode = 0; mode < 4; ++mode) {
        gx::Frame prev, cur;
        add_view(prev), add_view(cur);
        add_model(prev, 0, 0), add_model(cur, 0, 0.2f);
        materials(prev, 0.1f, 0.2f), materials(cur, 0.12f, 0.22f);
        auto s = cur.states[0];
        if (mode == 0) s.xf[2][0] = 1;           // a texgen's source
        if (mode == 1) s.xf[4][0] = 1;           // its post-transform matrix's choice
        if (mode == 2) s.texdims[0][2] = 128;    // the coordinate's scale
        if (mode == 3) s.postmtx[0][3] = 0.5f;   // a post-transform matrix
        const auto other = cur.states[1];
        cur.states.clear(), cur.states.push(s), cur.states.push(other);
        interp::Blender b;
        check(b.pair(prev, cur), "another texgen doesn't stop the model's pairing");
        const auto out = blended(b, cur, 0.5f, "another texgen");
        check(out[0].posmtx[30][3] == 0.12f, "a material whose texture coordinates are made another way keeps its new matrix");
        check(std::fabs(out[1].posmtx[30][3] - 0.21f) < 1e-5f, "and the material beside it still scrolls");
    }
}

// Many models of three materials each, as a stage has them: every state from its own older state,
// with the states that share texture matrices (the second and third material here) sharing the
// result.
void many_models() {
    gx::Frame prev, cur;
    add_view(prev), add_view(cur);
    for (gx::Frame* f : {&prev, &cur}) {
        const float t = f == &cur ? 0.02f : 0.0f;
        for (uint32_t m = 0; m < 40; ++m) {
            gx::Load l{};
            l.tag = 0x80002000u, l.id = m, l.view = 0;
            identity(l.mv);
            l.mv[3] = float(m) + 10 * t, l.mv[11] = -5.0f;
            gx::State s{};
            std::memcpy(s.posmtx, l.mv, sizeof l.mv);
            s.projection[3][2] = -1.0f;
            s.posmtx[30][0] = s.posmtx[31][1] = s.posmtx[32][2] = 1.0f;
            for (uint32_t k = 0; k < 3; ++k) {
                s.posmtx[30][3] = k == 0 ? 0.0f : 0.5f + t * float(1 + m % 5);  // the first stands still, the others scroll together
                s.bp[0x94 / 4][0x94 % 4] = 0x100 * (k + 1);
                f->states.push(s);
                f->state_info.push_back(info(0, uint32_t(f->loads.size())));
            }
            f->loads.push_back(l);
        }
    }
    interp::Blender b;
    check(b.pair(prev, cur) && b.counts().paired == 40 && b.counts().textures == 80, "forty models of three materials: two of each scroll");
    const auto out = blended(b, cur, 0.5f, "forty models");
    bool right = true;
    for (uint32_t m = 0; m < 40; ++m) {
        const float want = 0.5f + 0.01f * float(1 + m % 5);
        right = right && out[3 * m].posmtx[30][3] == 0.0f && std::fabs(out[3 * m + 1].posmtx[30][3] - want) < 1e-5f &&
                std::fabs(out[3 * m + 2].posmtx[30][3] - want) < 1e-5f;
    }
    check(right, "each from its own older state: the still one still, the others half way");
}

// A frame of one model under a camera at (x, 0, 0) looking down -z, mirrored through z = 0 if asked.
void camera_frame(gx::Frame& f, float x, bool mirrored) {
    add_view(f);
    float* m = f.views[0].m;
    m[3] = -x;
    if (mirrored) m[10] = -1.0f;
    add_model(f, 0, 0.0f);
    std::memcpy(f.loads[0].mv, m, sizeof f.loads[0].mv);  // (the model stands at the world's origin)
    gx::State s = f.states[0];
    std::memcpy(s.posmtx, m, sizeof f.loads[0].mv);
    f.states.clear(), f.states.push(s);
}
// A reflection's camera is blended as any other, and stays a mirror.
void mirrored_camera() {
    gx::Frame prev, cur;
    camera_frame(prev, 0.0f, true), camera_frame(cur, 0.2f, true);
    interp::Blender b;
    check(b.pair(prev, cur) && b.counts().cuts == 0, "a mirrored camera that moves a little isn't a cut");
    const auto out = blended(b, cur, 0.5f, "a mirrored camera");
    check(std::fabs(out[0].posmtx[0][3] + 0.1f) < 1e-5f && std::fabs(out[0].posmtx[2][2] + 1.0f) < 1e-5f, "half way there, still mirrored");
    gx::Frame plain;
    camera_frame(plain, 0.2f, false);
    interp::Blender c;
    c.pair(prev, plain);
    check(c.counts().cuts == 1, "from a mirrored camera to a plain one is a cut");
}
// The depth a game says its scenes have decides what is a cut, not a far plane far beyond them.
void scene_depth() {
    const auto cuts = [] {
        gx::Frame prev, cur;
        camera_frame(prev, 0.0f, false), camera_frame(cur, 1.0f, false);
        interp::Blender b;
        b.pair(prev, cur);
        return b.counts().cuts;
    };
    check(cuts() == 0, "a step of 1 in a view 400 deep is movement");
    interp::set_scene_depth(100.0f);
    check(cuts() == 1, "in a scene said to be 100 deep it is a cut");
    interp::set_scene_depth(0.0f);
}
// A load's own axes turned about z, by degrees, or mirrored through x = 0.
void turn(gx::Frame& f, size_t load, float degrees) {
    const float r = degrees * 3.14159265f / 180.0f;
    float* m = f.loads[load].mv;
    m[0] = m[5] = std::cos(r), m[4] = std::sin(r), m[1] = -m[4];
}
void mirror(gx::Frame& f, size_t load) { f.loads[load].mv[0] = -f.loads[load].mv[0]; }
void number(gx::Frame& f, uint64_t serial) { f.serial = serial; }
float middle_x(interp::Blender& b, const gx::Frame& cur, size_t state, const char* what) { return blended(b, cur, 0.5f, what)[state].posmtx[0][3]; }

// Copies of one model on one spot (a course's stands), turned half round or mirrored: when one goes
// out of view as the other comes in, neither is taken for the other, nor for a copy further off; in
// both frames, each finds itself.
void turned_copies() {
    for (const bool mirrored : {false, true}) {
        const auto other = [&](gx::Frame& f, size_t load) { mirrored ? mirror(f, load) : turn(f, load, 180.0f); };
        gx::Frame f[4];
        interp::Blender b;
        for (int n = 0; n < 4; ++n) {
            number(f[n], 10 + uint64_t(n));
            add_view(f[n]), add_model(f[n], 0, 1.0f), add_model(f[n], 0, 2.5f);  // the second a little way off
            if (n >= 2) other(f[n], 0);
            if (n == 3) f[n].loads[0].mv[0] = f[0].loads[0].mv[0], f[n].loads[0].mv[5] = 1.0f, f[n].loads[0].mv[1] = f[n].loads[0].mv[4] = 0.0f;
        }
        b.pair(f[0], f[1]);
        check(b.counts().paired == 2, "two stands stand still");
        b.pair(f[1], f[2]);
        check(b.counts().paired == 1 && b.counts().jumped == 1,
              mirrored ? "a mirrored copy that comes in on the spot isn't the one that stood there" : "a copy turned half round that comes in on the spot isn't the one that stood there");
        check(middle_x(b, f[2], 0, "a stand come in") == 1.0f && std::fabs(blended(b, f[2], 0.5f, "a stand come in")[0].posmtx[0][0] - f[2].loads[0].mv[0]) < 1e-5f,
              "it is drawn as it stands, and doesn't come flying from the one further off");
        b.pair(f[2], f[3]);
        check(b.counts().paired == 1, "nor when the first comes back a tick later");

        gx::Frame both, after;
        add_view(both), add_view(after);
        add_model(both, 0, 1.0f), add_model(both, 0, 1.0f), add_model(after, 0, 1.0f), add_model(after, 0, 1.0f);
        other(both, 0), other(after, 1);  // (the order they are drawn in changed)
        interp::Blender c;
        c.pair(both, after);
        const auto out = blended(c, after, 0.5f, "two copies on one spot");
        check(c.counts().paired == 2 && std::fabs(out[0].posmtx[0][0] - 1.0f) < 1e-5f && std::fabs(out[1].posmtx[0][0] + 1.0f) < 1e-5f,
              "each of two copies on one spot finds itself, whatever the order");
        // The same two moving together: as far from each other's place as from their own.
        after.loads[0].mv[3] = after.loads[1].mv[3] = 1.7f;
        interp::Blender d;
        d.pair(both, after);
        const auto moved = blended(d, after, 0.5f, "two copies moving together");
        check(d.counts().paired == 2 && std::fabs(moved[0].posmtx[0][0] - 1.0f) < 1e-5f && std::fabs(moved[0].posmtx[0][3] - 1.35f) < 1e-5f, "and when both move");
    }
}
// A cut the camera's place doesn't show: the field of view or the depth range jumping in a tick.
void projection_cuts() {
    gx::Frame prev, cur;
    number(prev, 40), number(cur, 41);
    add_view(prev), add_view(cur);
    add_model(prev, 0, 0), add_model(cur, 0, 0.01f);
    interp::Blender b;
    check(b.pair(prev, cur) && b.counts().cuts == 0, "a camera standing still, its projection the same: blended");
    const gx::View still = cur.views[0];
    gx::View zoom = still, boost = still, deeper = still, wider = still, none = still;
    zoom.projection[0] *= 1.5f, zoom.projection[2] *= 1.5f;
    wider.projection[0] /= 1.4f, wider.projection[2] /= 1.4f;
    boost.projection[0] *= 1.05f, boost.projection[2] *= 1.05f;
    deeper.projection[5] *= 3.0f;
    none.projection[0] *= 1.5f, none.has_projection = false;
    check(interp::projection_jump(still, zoom) && interp::projection_jump(still, wider), "a zoom cut either way is a cut");
    check(!interp::projection_jump(still, boost), "a camera's own few percent a tick is not");
    check(interp::projection_jump(still, deeper), "another area's far plane is a cut");
    interp::set_scene_depth(100.0f);
    check(!interp::projection_jump(still, deeper) && interp::projection_jump(still, zoom), "but not in a game whose far plane says nothing of its scenes");
    interp::set_scene_depth(0.0f);
    check(!interp::projection_jump(still, none), "without a projection nothing is said");
    cur.views[0] = zoom;
    check(!b.pair(prev, cur) && b.counts().cuts == 1, "paired across a zoom cut: the view isn't blended");
    cur.views[0] = boost;
    check(b.pair(prev, cur) && b.counts().cuts == 0, "paired through a boost: it is");
}
// Balls: a turn, however far, never keeps one's place from being blended or gives it another's.
void rolling_balls() {
    for (const float degrees : {115.0f, 170.0f}) {
        gx::Frame f[3];
        interp::Blender b;
        for (int n = 0; n < 3; ++n) {
            number(f[n], 20 + uint64_t(n));
            add_view(f[n]), add_model(f[n], 0, float(n == 2));
            if (n == 2) turn(f[n], 0, degrees);
        }
        b.pair(f[0], f[1]), b.pair(f[1], f[2]);
        check(b.counts().paired == 1 && std::fabs(middle_x(b, f[2], 0, "a fast ball") - 0.5f) < 1e-5f, "a ball that moves 1 and turns far in a tick is half way there half way through");
    }
    // One already turning on its spot turns on.
    gx::Frame f[3];
    interp::Blender b;
    for (int n = 0; n < 3; ++n) {
        number(f[n], 30 + uint64_t(n));
        add_view(f[n]), add_model(f[n], 0, 1.0f), turn(f[n], 0, float(n * 100));
    }
    b.pair(f[0], f[1]), b.pair(f[1], f[2]);
    check(b.counts().paired == 1, "a thing already turning on its spot turns on, 100 degrees a tick");
    // Four close together, each now the way about its neighbour was, drawn in another order.
    gx::Frame prev, cur;
    add_view(prev), add_view(cur);
    for (int i = 0; i < 4; ++i) add_model(prev, 0, 1.2f * float(i)), turn(prev, size_t(i), 90.0f * float(i));
    for (int i = 0; i < 4; ++i) add_model(cur, 0, 1.2f * float(3 - i) + 0.2f), turn(cur, size_t(i), 90.0f * float((3 - i) ^ 1));
    interp::Blender four;
    four.pair(prev, cur);
    const auto out = blended(four, cur, 0.5f, "four balls");
    bool right = four.counts().paired == 4;
    for (int i = 0; i < 4; ++i) right = right && std::fabs(out[size_t(i)].posmtx[0][3] - (1.2f * float(3 - i) + 0.1f)) < 1e-5f;
    check(right, "four balls close together, the way about swapped between neighbours, keep their partners");
}
// Sprites whose corners the game makes about a point of its own (a machine's jets, about one near the
// camera): each is half way between its own places, however that point moved.
void sprites() {
    static constexpr uint32_t kCallers[] = {0x80002000u};
    struct Quad {
        float x, y;
        int corners;
    };
    const auto frame = [](gx::Frame& f, float point, std::initializer_list<Quad> quads) {
        add_view(f);
        for (const Quad& q : quads) {  // (x, y: the middle, in the world)
            add_model(f, 0, point);
            f.loads.back().tag = kCallers[0] | 2u;
            gx::Draw d{};
            d.state = uint32_t(f.states.size() - 1);
            d.direct = true, d.first_index = uint32_t(f.vertices.size()), d.index_count = uint32_t(q.corners);
            for (int i = 0; i < q.corners; ++i) {
                gx::Vertex v{};
                v.pos[0] = q.x - point + (i & 1 ? 0.1f : -0.1f), v.pos[1] = q.y + (i & 2 ? 0.1f : -0.1f);
                f.vertices.push_back(v);
            }
            f.draws.push_back(d);
        }
    };
    // Two jets half a unit apart, about a point that goes 1 along with them; the second drawn first now.
    // And a trail that grew: as its matrix.
    gx::Frame prev, cur;
    frame(prev, 1.0f, {{3, 0, 4}, {3.5f, 0, 4}}), frame(cur, 2.0f, {{4.5f, 0.2f, 4}, {4, 0.2f, 4}});
    prev.serial = 50, cur.serial = 51;
    interp::set_sprites(kCallers);
    interp::Blender b;
    b.pair(prev, cur);
    auto out = blended(b, cur, 0.5f, "sprites");
    const auto middle = [&](size_t i, int axis, float own) { return out[i].posmtx[axis][3] + own; };
    check(b.counts().paired == 2 && std::fabs(middle(1, 0, 2.0f) - 3.5f) < 1e-5f && std::fabs(middle(1, 1, 0.2f) - 0.1f) < 1e-5f, "a sprite is half way between its own places");
    check(std::fabs(middle(0, 0, 2.5f) - 4.0f) < 1e-5f, "and each jet finds itself, whatever the order and however far both went");
    out = blended(b, cur, 0.0f, "sprites at the older frame");
    check(std::fabs(middle(0, 0, 2.5f) - 3.5f) < 1e-5f && std::fabs(middle(0, 1, 0.2f)) < 1e-5f, "at phase 0 it is where the older frame had it");
    gx::Frame grown;
    grown.serial = 60;
    frame(grown, 2.0f, {{3, 0.5f, 8}});
    b.pair(prev, grown);
    out = blended(b, grown, 0.5f, "a trail that grew");
    check(b.counts().paired == 1 && std::fabs(out[0].posmtx[0][3] - 1.5f) < 1e-5f, "one of another number of corners moves as its matrix does");
    interp::set_sprites({});
}
// A screen split in four, each player's camera a unit from the next one's and all looking one way (the
// start of a race), 21:9: each moves from its own older place. A reflection that comes into the first player's
// view as one goes from the last's (as many views as before) moves nobody on to the next one's camera.
void four_views() {
    struct Seen {
        int player;
        float x;
        bool mirrored;
    };
    const auto frame = [](gx::Frame& f, uint64_t serial, std::initializer_list<Seen> seen) {
        number(f, serial);
        for (const Seen& s : seen) {
            const auto view = uint16_t(f.views.size());
            add_view(f);
            gx::View& v = f.views.back();
            v.m[3] = -s.x, v.projection[0] = 2.0f / (64.0f / 27.0f);
            if (s.mirrored) v.m[10] = -1.0f;
            // (The model stands at the world's origin.)
            gx::Load l{};
            l.tag = 0x80001000u, l.view = view;
            std::memcpy(l.mv, v.m, sizeof l.mv);
            gx::State st{};
            std::memcpy(st.posmtx, l.mv, sizeof l.mv);
            st.projection[0][0] = v.projection[0], st.projection[1][1] = v.projection[2];
            st.projection[2][2] = v.projection[4], st.projection[2][3] = v.projection[5], st.projection[3][2] = -1.0f;
            gx::Draw d{};
            d.state = uint32_t(f.states.size());
            const int x = s.player % 2 * 320, y = s.player / 2 * 224;
            d.viewport[0] = float(x), d.viewport[1] = float(y), d.viewport[2] = 320, d.viewport[3] = 224;
            d.scissor[0] = x, d.scissor[1] = y, d.scissor[2] = 320, d.scissor[3] = 224;
            f.state_info.push_back(info(view, uint32_t(f.loads.size())));
            f.loads.push_back(l), f.states.push(st), f.draws.push_back(d);
        }
    };
    gx::Frame a, b, c, d;
    frame(a, 70, {{0, 0, false}, {1, 1, false}, {2, 2, false}, {3, 3, false}});
    frame(b, 71, {{0, 0.2f, false}, {1, 1.2f, false}, {2, 2.2f, false}, {3, 3.2f, false}});
    interp::Blender blender;
    check(blender.pair(a, b) && blender.counts().cuts == 0 && blender.counts().paired == 4, "four players' cameras pair");
    auto out = blended(blender, b, 0.5f, "four views");
    bool right = true;
    for (size_t p = 0; p < 4; ++p) right = right && std::fabs(out[p].posmtx[0][3] + (float(p) + 0.1f)) < 1e-5f && out[p].projection[0][0] == b.views[p].projection[0];
    check(right, "each half way from its own older place, the wide projection kept");

    frame(c, 72, {{0, 0.4f, false}, {1, 1.4f, false}, {2, 2.4f, false}, {3, 3.4f, false}, {3, 3.4f, true}});
    check(blender.pair(b, c) && blender.counts().cuts == 1 && blender.counts().paired == 4, "a reflection come into one view: the four cameras still pair");
    out = blended(blender, c, 0.5f, "a reflection come in");
    for (size_t p = 0; p < 4; ++p) right = right && std::fabs(out[p].posmtx[0][3] + (float(p) + 0.3f)) < 1e-5f;
    check(right, "each half way");

    frame(d, 73, {{0, 0.6f, false}, {0, 0.6f, true}, {1, 1.6f, false}, {2, 2.6f, false}, {3, 3.6f, false}});
    blender.pair(c, d);
    out = blended(blender, d, 0.5f, "a reflection gone and another come");
    check(blender.counts().paired == 4 && std::fabs(out[2].posmtx[0][3] + 1.5f) < 1e-5f && std::fabs(out[3].posmtx[0][3] + 2.5f) < 1e-5f, "as many views, one player's more and another's less: the cameras between keep their own");
}

// A sheared model that turns, a kart's wheel in Mario Kart: Double Dash: spin about the axle, a slight lean, a scale of the wheel's
// height and length but not its width, the kart's heading. The lean between the scale and the spin
// shears the matrix. Its size (the lengths of the rows, seen from the kart: spinning doesn't change
// them) must hold through the whole of any step, a large one too.
void spinning_wheel() {
    const auto after = [](const float* a, const float* b, float* out) {  // the 3x3s, a after b
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) out[4 * i + j] = a[4 * i] * b[j] + a[4 * i + 1] * b[4 + j] + a[4 * i + 2] * b[8 + j];
            out[4 * i + 3] = 0;
        }
    };
    const auto wheel = [&](float spin, float lean, float scale, float heading, float mirror, bool tumbling, float* out) {
        const float turn[12] = {1, 0, 0, 0, 0, std::cos(spin), -std::sin(spin), 0, 0, std::sin(spin), std::cos(spin), 0};
        const float leans[12] = {std::cos(lean), -std::sin(lean), 0, 0, std::sin(lean), std::cos(lean), 0, 0, 0, 0, 1, 0};
        const float scales[12] = {mirror, 0, 0, 0, 0, scale, 0, 0, 0, 0, scale, 0};
        const float faces[12] = {std::cos(heading), 0, std::sin(heading), 0, 0, 1, 0, 0, -std::sin(heading), 0, std::cos(heading), 0};
        float a[12], b[12];
        if (tumbling) {  // the other way about: the turn is outside the scale
            after(scales, leans, a), after(turn, a, b);
        } else {
            after(leans, turn, a), after(scales, a, b);
        }
        after(faces, b, out);
    };
    bool kept = true, sized = true, ends = true;
    float smallest = 1;  // (what entry by entry would give, so the test is known to be of the case)
    for (const float scale : {1.061f, 1.1f, 1.33f, 1.55f})
        for (const float mirror : {1.0f, -1.0f})
            for (const bool tumbling : {false, true})
                for (const float step : {0.1f, 0.436f, 1.7f, -2.18f, 3.1f}) {
                    float a[12], b[12], out[12];
                    wheel(0.3f, 0.05f, scale, 0.7f, mirror, tumbling, a), wheel(0.3f + step, 0.05f, scale, 0.7f, mirror, tumbling, b);
                    const auto close_to = [&](const float* m) {
                        for (int i = 0; i < 12; ++i)
                            if (!(std::fabs(out[i] - m[i]) < 1e-4f)) return false;
                        return true;
                    };
                    interp::blend_matrix(a, b, 0.0f, out), ends &= close_to(a);
                    interp::blend_matrix(a, b, 1.0f, out), ends &= close_to(b);
                    for (int k = 0; k <= 32; ++k) {  // (past 16: carried on beyond the newer frame)
                        const float t = float(k) / 16;
                        interp::blend_matrix(a, b, t, out);
                        // Exactly the same wheel turned part of the way.
                        float between[12];
                        wheel(0.3f + step * t, 0.05f, scale, 0.7f, mirror, tumbling, between);
                        kept &= close_to(between);
                        const auto volume = [](const float* m) {
                            return m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
                        };
                        sized &= std::fabs(volume(out) / volume(a) - 1) < 1e-3f;
                        float height = 0, whole = 0;
                        for (int j = 0; j < 3; ++j) {
                            const float mid = a[4 + j] + (b[4 + j] - a[4 + j]) * t;
                            height += mid * mid, whole += a[4 + j] * a[4 + j];
                        }
                        if (!tumbling && step == -2.18f && k <= 16) smallest = std::min(smallest, std::sqrt(height / whole));
                    }
                }
    check(ends, "a spinning wheel's picture at either end of the step is the frame's own");
    check(kept, "a spinning wheel between frames is the same wheel, turned part of the way");
    check(sized, "a spinning wheel keeps its size between frames");
    check(smallest < 0.5f, "blended entry by entry, the wheel would have shrunk to under half");
}
// A texture that turns about its middle (a rotor, 36 degrees a tick): the same
// texture turned part of the way, not one shrunk towards the middle; a scroll and a wrap as before.
void turning_texture() {
    const auto turned = [](float degrees, float m[2][4]) {  // the game's: about (0.5, 0.5), the texture twice as wide
        const float a = degrees * 3.14159265f / 180, c = std::cos(a), s = std::sin(a);
        const float r[2][4] = {{2 * c, -s, 0, 0.5f - c + 0.5f * s}, {2 * s, c, 0, 0.5f - s - 0.5f * c}};
        std::memcpy(m, r, sizeof r);
    };
    float a[2][4], b[2][4], out[2][4], want[2][4];
    bool kept = true;
    for (const float from : {0.0f, 72.0f, 216.0f, 324.0f})
        for (const float step : {12.0f, 36.0f, -36.0f}) {
            turned(from, a), turned(from + step, b);
            interp::TextureTurn turn{};
            if (!interp::texture_turn(a, b, turn)) {
                kept = false;
                continue;
            }
            for (const float t : {0.0f, 0.25f, 0.5f, 1.0f}) {
                interp::texture_turned(a, turn, t, out), turned(from + step * t, want);
                for (int i = 0; i < 8; ++i) kept &= std::fabs(out[i / 4][i % 4] - want[i / 4][i % 4]) < 1e-4f;
            }
        }
    check(kept, "a turning texture between frames is the same texture, turned part of the way");
    interp::TextureTurn turn{};
    turned(0, a), turned(0, b), b[0][3] += 0.1f;
    check(!interp::texture_turn(a, b, turn), "a scroll is no turn");
    turned(20, b), b[0][0] *= 1.2f;
    check(!interp::texture_turn(a, b, turn), "nor is a turn that stretches");
    turned(90, b);
    check(!interp::texture_turn(a, b, turn), "nor a quarter turn at once (a picture put for another)");
    turned(10, b), b[0][3] += 3;
    check(!interp::texture_turn(a, b, turn), "nor a turn about a point far off (a scroll wrapping under it)");
    turned(20, b), b[0][2] = 0.3f;
    check(!interp::texture_turn(a, b, turn), "nor a matrix that takes a normal");
}

// The same through the pairing: the state's texture matrix comes out turned, and as place() has it.
void turning_material() {
    const auto frame = [](float x, float degrees) {
        gx::Frame f;
        add_view(f), add_model(f, 0, x);
        materials(f, 0.1f, 0.2f);
        auto one = f.states[0], two = f.states[1];
        const float a = degrees * 3.14159265f / 180, c = std::cos(a), s = std::sin(a);
        const float r[2][4] = {{c, -s, 0, 0.5f - 0.5f * c + 0.5f * s}, {s, c, 0, 0.5f - 0.5f * s - 0.5f * c}};
        std::memcpy(one.posmtx[30], r, sizeof r);
        f.states.clear(), f.states.push(one), f.states.push(two);
        return f;
    };
    const gx::Frame prev = frame(0, 0), cur = frame(0, 36), half = frame(0, 18);
    interp::Blender b;
    check(b.pair(prev, cur) && b.counts().textures == 1 && !b.counts().still, "a texture that turns is movement enough");
    const auto out = blended(b, cur, 0.5f, "a turning texture");
    const auto want = half.states[0];
    bool close = true;
    for (int r = 30; r < 32; ++r)
        for (int k = 0; k < 4; ++k) close &= std::fabs(out[0].posmtx[r][k] - want.posmtx[r][k]) < 1e-5f;
    check(close, "and is half way round at half a tick");
}

// Nothing moved since the frame before (a paused scene): no pictures between, the frame is shown
// again; one thing moving, the camera, its field of view or a texture, and they are drawn.
void still_frames() {
    struct Scene {
        float x = 1, eye = 0, zoom = 2, scroll = 0.1f;
    };
    const auto pair_of = [](const Scene& before, const Scene& after) {
        gx::Frame f[2];
        for (int i = 0; i < 2; ++i) {
            const Scene& s = i ? after : before;
            add_view(f[i]);
            f[i].views[0].m[3] = -s.eye, f[i].views[0].projection[0] = s.zoom;
            add_model(f[i], 0, s.x);
            materials(f[i], s.scroll, 0.2f);
        }
        interp::Blender b;
        const bool paired = b.pair(f[0], f[1]);
        return std::pair<bool, bool>(paired, b.counts().still);
    };
    const std::pair<bool, bool> none{false, true}, some{true, false};
    check(pair_of({}, {}) == none, "a frame where nothing moved has no pictures between");
    check(pair_of({}, {.x = 1.2f}) == some, "one thing moving is blended");
    check(pair_of({}, {.eye = 0.5f}) == some, "so is the camera");
    check(pair_of({}, {.zoom = 2.1f}) == some, "and its field of view");
    check(pair_of({}, {.scroll = 0.12f}) == some, "and a texture's scroll alone");
}

}  // namespace

// Frames a couple of milliseconds early or late by turns: the times the pictures go by keep to the game's beat.
void cadence() {
    namespace ip = avf::interp;
    const double tick = avf::tick_ns(), base = 1e9;
    ip::restart_cadence();
    double worst = 0;
    for (int i = 0; i < 60; ++i) {
        const double ideal = base + double(i) * tick, jitter = i % 2 ? 2e6 : -2e6;
        const uint64_t timed = ip::frame_arrived(uint64_t(ideal + jitter));
        if (i >= 40) worst = std::max(worst, std::fabs(double(timed) - ideal));
    }
    check(worst < 0.4e6, "the times keep to the beat within 0.4 ms where the frames are 2 ms off");
    const auto late = uint64_t(base + 80 * tick);
    check(ip::frame_arrived(late) == late, "after a stall a frame is timed from its arrival");
    ip::restart_cadence();
}

// The pictures between a small GPU can't draw: only as many given up as don't fit, and back with room.
void giving_up() {
    interp::BetweenLoad l;
    interp::BetweenLoad::Second s;
    s.between = true, s.frames = 60, s.tick_hz = 60, s.picture_hz = 240, s.pictures = 240, s.picture_ms = 3, s.gpu_ms = 5 + 3 * 3;
    for (int i = 0; i < 100; ++i) (void)l.second(s);
    check(l.share() == 1 && !l.off(), "a GPU that keeps up keeps all its pictures");
    s.picture_ms = 6, s.pictures = 150, s.gpu_ms = 6 + 1.5 * 6;
    unsigned changes = 0;
    for (int i = 0; i < 4; ++i) changes += l.second(s);
    check(changes == 1 && l.share() == 2 && !l.off(), "one that misses pictures shows every second, evenly");
    s.pictures = 120, s.gpu_ms = 12;
    for (int i = 0; i < 100; ++i) changes += l.second(s);
    check(changes == 1 && l.share() == 2, "and stays there while there is no room for more");
    s.gpu_ms = 4, s.picture_ms = 1;
    for (int i = 0; i < 30; ++i) changes += l.second(s);
    check(changes == 2 && l.share() == 1, "with room they all come back");
    l.reset();
    s.frames = 40, s.pictures = 60, s.picture_ms = 12, s.gpu_ms = 24;
    for (int i = 0; i < 10; ++i) (void)l.second(s);
    check(l.off(), "a GPU that can't do the game's own frames draws none between");
    s.frames = 30, s.pictures = 0, s.gpu_ms = 8, l.reset();
    for (int i = 0; i < 100; ++i) (void)l.second(s);
    check(!l.off() && l.share() == 1, "a scene at half the rate with the GPU at rest isn't its fault");
}
int main() {
    giving_up();
    qilin::set_running_build(qilin::pinned_build());  // (the places of GEZE8P, the build these tests are written for: builds.cpp)
    texture_materials();
    cadence();
    changed_texgen();
    many_models();
    mirrored_camera();
    scene_depth();
    turned_copies();
    rolling_balls();
    projection_cuts();
    sprites();
    four_views();
    spinning_wheel();
    turning_texture();
    turning_material();
    still_frames();
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
