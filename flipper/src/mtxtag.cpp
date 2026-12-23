// The game's position-matrix loader, natively: the same bytes to the
// write-gather pipe as the original, and for the recorder who is loading and
// under which view matrix, so a matrix can be found again in the next frame
// and pictures drawn between the two (interp.hpp).
//
// GXLoadPosMtxImm is a leaf: stb 0x10; stw (id * 4) | 0x000B0000; then six
// psq_l/psq_st pairs of the matrix through GQR0 (floats as they are). What the
// original leaves in r0, r4, r5 and f0-f5 is not reproduced: volatile, and no
// caller reads them after the call. The paired-single copy would quieten a
// signalling NaN where this copies the bits; a matrix holds none.
//
// The view: the camera's. A game's camera builds its look-at matrix into the
// current level of its matrix stack (game_LookAt, game_MatrixCurrent in the
// build's table) and everything drawn under that camera multiplies its own
// matrix into it, so the look-at, as the wrapper below copies it after the
// original, is the view of every load until the next camera. A game that keeps
// its cameras' matrices elsewhere says the view itself (set_view, from its own
// hooks: game_ApplyCamera, games/supermonkeyball.cpp). A game whose table has
// neither has no view to tell a camera's movement from a thing's:
// its loads are tagged all the same, and pictures between frames aren't
// offered (installed()).
//
// The tags also tell a game's screen-space 2D apart (enhance.cpp), which the
// wider picture needs.
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdint>
#include <span>
#include <vector>

#include "build.hpp"
#include "gpu.hpp"
#include "interp.hpp"
#include "qilin/rt/system.hpp"

namespace avf::mtxtag {
namespace rt = qilin::rt;
using rt::Cpu;

namespace {

// The running build's places, looked up once: the camera's look-at, into the current matrix; the
// matrix stack's current level (its address).
uint32_t look_at_fn() {
    static const uint32_t a = build::at("game_LookAt");
    return a;
}
uint32_t current_level() {
    static const uint32_t a = build::at("game_MatrixCurrent");
    return a;
}

// The view: the camera's look-at as it last made it (the game's thread). Identity until a camera
// has been set up (GXInit's own loads, the boot's 2D): the matrix loaded is then the model's own.
float g_view[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

std::atomic<bool> g_installed{false};

// Call sites of GXLoadPosMtxImm that draw many things of a kind, one call each: which thing it
// is stands in a register the caller keeps across the call (read from each function's code: set
// once, from an argument, and not written again before the call). With it a model pairs with
// itself in the frame before; loads that share a tag and id (copies of one model, the other
// call sites' many things) pair by where they are (interp.cpp).
struct Sites {
    Site site[13];
};
const Sites& sites() {
    // (A place the build hasn't: 0, no call's return address.)
    const auto after = [](const char* place, uint32_t offset) { return build::has(place) ? build::at(place) + offset : 0u; };
    static const Sites s{{
        {after("game_DrawModel", 0x28), 30},  // a model's draw (the current matrix into slot 0): the model, r3 kept in r30
        {after("game_SkinModel", 0x3C), 29},  // a skinned model's matrices (one slot each): the model, r3 kept in r29
        // Super Monkey Ball's (builds_gmbe8p.inc says which register has what).
        {after("game_DrawModelOpaque", 0x74), 30},
        {after("game_DrawModelTranslucent", 0x74), 30},
        {after("game_DrawModelFaded", 0x80), 30},
        {after("game_DrawModelNow", 0xDC), 29},
        {after("game_DrawModelFadedNow", 0xEC), 28},
        {after("game_DrawShapeLater", 0x3C), 24, 0x40},
        // Super Monkey Ball 2's (builds_gm2e8p.inc); a module's code has the lifter's addresses in lr.
        {after("game_ModelNow", 0x120), 31},
        {after("game_ModelFadedNow", 0x138), 31},
        {after("game_ModelOpaque", 0x8C), 30},
        {after("game_ModelTranslucent", 0x8C), 30},
        {after("game_ModelFaded", 0x98), 30},
    }};
    return s;
}

std::span<const Site> g_own_sites;  // set_sites

uint32_t id_of(const Cpu& c) {
    for (const Site& s : g_own_sites)
        if (s.lr == c.lr) return s.word ? rt::peek32(c.r[s.reg] + s.word) : c.r[s.reg];
    for (const Site& s : sites().site)
        if (s.lr != 0 && s.lr == c.lr) return s.word ? rt::peek32(c.r[s.reg] + s.word) : c.r[s.reg];
    return 0;
}

void GXLoadPosMtxImm(Cpu& c) {
    // Who called: one call site is one kind of thing drawn. Bit 1 says so.
    load_position_matrix(c, c.r[3], c.r[4] << 2, (c.lr & ~3u) | 2u, g_view, id_of(c));
}

// A game's own loader (Super Monkey Ball's): the matrix at r3 into position slot r4, then its left
// 3x3 as the slot's normal matrix, both straight to the write-gather pipe. As above, what it leaves
// in its volatile registers is not reproduced.
void game_LoadMatrices(Cpu& c) {
    load_position_matrix(c, c.r[3], 12 * c.r[4], (c.lr & ~3u) | 2u, g_view, id_of(c));
    load_normal_matrix(c, c.r[3], 0x400 + 9 * c.r[4]);
}

// The same of the current matrix, at the start of the locked cache, into slot 0 (Super Monkey Ball 2's).
void game_LoadCurrentMatrix(Cpu& c) {
    constexpr uint32_t kCurrent = 0xE0000000u;
    load_position_matrix(c, kCurrent, 0, (c.lr & ~3u) | 2u, g_view, id_of(c));
    load_normal_matrix(c, kCurrent, 0x400);
}

// The camera's look-at: the
// view it leaves in the current level is what everything drawn under that camera is loaded with.
void look_at(Cpu& c) {
    rt::wrapped(look_at_fn())(c);
    const uint32_t m = rt::peek32(current_level());
    // The 3x4 matrix inside main memory (cached) or the locked cache, where the game keeps its matrix stack at boot.
    const bool in_main = m >= 0x80000000u && m <= 0x80000000u + build::current().memory_size - 48;
    const bool in_locked_cache = m >= 0xE0000000u && m <= 0xE0004000u - 48;
    if (!in_main && !in_locked_cache)
        rt::fatal(&c, "the camera's look-at left the matrix stack's current level at %08X ([%08X]): not in main memory or the locked cache", m, current_level());
    for (unsigned i = 0; i < 12; ++i) g_view[i] = std::bit_cast<float>(rt::peek32(m + 4 * i));
}

const build::Native kReplacements[] = {
    {"GXLoadPosMtxImm", GXLoadPosMtxImm},
    {"game_LoadMatrices", game_LoadMatrices, "the game's own position and normal matrix loader"},
    {"game_LoadCurrentMatrix", game_LoadCurrentMatrix, "the game's own loader of the current matrix"},
    {"game_LookAt", look_at, "the camera's look-at (the view)"},
};

}  // namespace

std::span<const rt::Provided> replacements() {
    static std::vector<rt::Provided> at;  // (the running build's addresses)
    const bool view = build::has("game_LookAt") && build::has("game_MatrixCurrent");
    g_installed.store((view || build::has("game_ApplyCamera")) && build::has("GXLoadPosMtxImm"), std::memory_order_relaxed);
    // (The look-at's wrapper reads the matrix stack: in only with it.)
    return build::resolve_hooks(std::span(kReplacements).first(view ? 4 : 3), at);
}
void set_sites(std::span<const Site> sites) { g_own_sites = sites; }
void set_view(const float view[12]) { std::copy(view, view + 12, g_view); }
bool installed() { return g_installed.load(std::memory_order_relaxed); }

}  // namespace avf::mtxtag
