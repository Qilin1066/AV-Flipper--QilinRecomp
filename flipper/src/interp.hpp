// Pictures between two of the game's frames (frame rates above its own).
//
// The game steps its logic and draws once per retrace, 59.94 times a second
// (its frame end, 80214E90, shows the new frame and waits for the next retrace;
// the frame interval it waits by, [802C60B8], is only ever set to 1, at
// 80214FFC), so more pictures a second can only come from here: the renderer keeps two consecutive recorded
// frames and draws the newer one's draw list again with its position matrices
// moved part of the way back towards the older one's. The guest takes no part
// and can't see it.
//
// Which matrix of the older frame belongs to a matrix of the newer one is told
// by the tags the native loader gives (mtxtag.cpp; gx.hpp's Load): a load
// pairs with one by the same tag and id into the same slot, and of several
// such, with the nearest in the world. Each loaded matrix is split into the
// camera's view (given with the tag: the camera's look-at) and the model's
// own; the two are blended apart, rotations as rotations, and put together
// again. What has no partner keeps its place in the world under the blended
// camera; a camera that cuts, a model that jumps, flat (orthographic)
// drawing, the game's 2D through the perspective (on_screen) and anything
// untagged are drawn as the newer frame has them.
//
// Runtime code: no std::format (macOS 10.15).
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "build.hpp"
#include "gx.hpp"
#include "qilin/rt/system.hpp"
#include "settings.hpp"

namespace avf::mtxtag {
// The position-matrix loader, natively (mtxtag.cpp): for rt::provide, once the plan
// marks 801F7A6C-801F7ABC replaced. Asking for it is what says it is in (installed()).
std::span<const qilin::rt::Provided> replacements();
bool installed();
// The view every matrix is loaded under from now on (the game's thread): three rows of four. For a
// game whose cameras aren't a look-at in a matrix stack; its hooks say it as a camera is applied.
void set_view(const float view[12]);
// A call of a matrix loader that draws many things of a kind, one call each: which thing it is
// stands in a register the caller keeps across the call.
struct Site {
    uint32_t lr;       // the return address
    uint8_t reg;       // the register that tells
    uint8_t word = 0;  // not 0: the word that tells is this far into what the register points at
};
// A game's own such calls, from its hooks before it starts; they must last.
void set_sites(std::span<const Site> sites);
// For hud::set_follows_world: a flat draw that follows something in the 3D scene, as far
// as the tags tell: its load's context (the lock-on cursor's, 800308D4).
inline bool follows_world(const gx::Frame&, const gx::Draw& draw) { return gx::draw_context(draw) == gx::kContextFollowsWorld; }
// The game's 2D drawn through the perspective (game_ScreenSpaceMatrix, GEZE8P 80217248: a
// screen-space matrix that lands on the same pixels whatever the camera): the tag of its load
// (the call at +0xC4, GEZE8P 8021730C, its return address with bit 1 set; mtxtag.cpp). Not
// blended between frames, and flat for the HUD's placing (enhance.cpp).
inline uint32_t screen_space_tag() {
    // (Once: the render thread asks too. A game without the place: 0, no draw's.)
    static const uint32_t tag = build::has("game_ScreenSpaceMatrix") ? (build::at("game_ScreenSpaceMatrix") + 0xC8) | 2u : 0u;
    return tag;
}
inline bool on_screen(uint32_t tag) {
    const uint32_t s = screen_space_tag();
    return s != 0 && tag == s;  // (0 is also an untagged load's)
}
}  // namespace avf::mtxtag

namespace avf::interp {

// ---- pacing (main.cpp; enhance.hpp's frame-rate pair forwards here)

// Pictures between frames can be offered: the tagged matrix loader is in the build.
bool supported();
// The frame-rate setting, with the rate pictures are presented at in Hz: the
// display's refresh (0: not known), or custom's own number. original and
// sixty: every frame is shown as it comes, nothing is held back and nothing
// blended. display, custom and unlimited: the newest frame is held for one
// logic tick while pictures blended from the one before towards it are
// shown, one a refresh (display), `present_hz` a second (custom) or as fast
// as they draw (unlimited).
void set_frame_rate(FrameRate rate, double present_hz);
// display, custom or unlimited is chosen (and supported): the main loop asks
// the renderer for pictures between frames (Renderer::render_between).
bool between_frames();
// custom: pictures at a rate of the player's own, paced by the main loop's clock.
bool custom();
// How far the pictures trail the newest frame, in frames (0 to 1; the settings'
// interpolation_delay over 100). 1: all between the two newest frames, the
// newest itself shown a tick after it came. Less: each picture that much
// sooner, the newest shown `delay` of a tick after it came, and those after it
// carried on past it (phases above 1) until the next frame comes.
void set_delay(double delay);
// unlimited: present without waiting for the retrace.
bool unlimited();
// The phase of the picture to present at `now_ns` (the time it will reach the
// screen, as near as the caller knows: the retrace clock), the newest frame
// having come at `arrived_ns`: above 0, the frame before, up to 1, the newest
// frame itself, reached one tick after it came; with a delay below 1 (set_delay),
// 1 - delay further on, up to 2 - delay (past the newest, as things were moving).
// Where the display's rate (or custom's) is a whole multiple n of the game's,
// phases are the n even steps k/n. Exactly 1 (the newest frame's own picture)
// once the next frame is half a tick late (a load, a stall).
double phase(uint64_t arrived_ns, uint64_t now_ns);
// A frame was taken at `now_ns`: the time phase() is to go by for it. On the game's beat (within a quarter tick of
// where the one before says) it is that beat's, following the frames' own times slowly: a frame recorded a
// millisecond early or late moved every picture until the next by as much. Off it (the first, after a stall, two
// at once) it is `now_ns`. restart_cadence: none before.
uint64_t frame_arrived(uint64_t now_ns);
void restart_cadence();

// How deep a game's scenes are, in its units, for the rules that tell a cut or a jump from movement
// (interp.cpp): from its hooks, before it starts. Not said, a view's far plane is taken, which is
// far beyond the scene in some games.
void set_scene_depth(float depth);

// The return addresses of the matrix loads under which a game draws sprites whose corners it makes
// itself each frame, about a point that isn't the sprite's (F-Zero's jets: about one near the camera).
// Such a sprite pairs and moves by the middle of its corners. From its hooks, before it starts; they
// must last.
void set_sprites(std::span<const uint32_t> callers);
inline std::span<const uint32_t> g_sprites;
// Whether a load's tag is one of theirs.
inline bool sprite(uint32_t tag) {
    for (const uint32_t lr : g_sprites)
        if (tag == ((lr & ~3u) | 2u)) return true;
    return false;
}

// Whether state `state` of `f` draws the 3D scene (FSR 3's, renderer.cpp): a perspective
// projection (the HUD and menus are orthographic).
bool scene_state(const gx::Frame& f, size_t state);

// ---- blending (renderer.cpp)

// The blocks of a state (gx::States) Blender::place may make anew for a picture: the position and
// normal matrices', the lights' and the projection's. The rest are always the frame's own. The
// renderer's pictures read these through a table (state.glsl's BLENDED: keep the two in step).
constexpr uint32_t kBlendedBlocks = 0x1C3Fu;

// The arc a slerp (interp.cpp) takes between two rotations, found once a pair of frames for every
// picture between them.
struct SlerpArc {
    float sign, angle, sin;
    bool straight;  // so near that the blend is a straight line
};

// A model's matrix in two frames (three rows of four), taken apart so that what turns
// between them keeps its size: a rotation, a scale and a translation, each blended alone.
struct Motion {
    enum class Kind : uint8_t {
        entries,        // no rotation describes one of them (flat, or mirrored in one frame only): entry by entry
        axes,           // a scale along the model's own axes (s: three), then the rotation
        stretch_first,  // sheared: a stretch (s: a symmetric 3x3), then the rotation
        stretch_last,   // sheared: the rotation, then a stretch (a wheel spinning in a scaled car)
    } kind;
    float q[2][4], s[2][9];
    float m[2][12];
    SlerpArc arc;  // (not entries': from the older rotation to the newer)
};
void motion_of(const float a[12], const float b[12], Motion& out);
void motion_at(const Motion& motion, float t, float out[12]);

// Two rows (S and T) of a texture matrix that turns the texture about a point (a rotor, a fan), as
// that turn: entry by entry the texture shrinks towards the point between frames (by 5% at 36
// degrees a tick) and its centre wanders.
struct TextureTurn {
    float angle;  // radians, the short way round
    float at[2];  // the point that stays, in texture coordinates
};
bool texture_turn(const float a[2][4], const float b[2][4], TextureTurn& out);
void texture_turned(const float a[2][4], const TextureTurn& turn, float t, float out[2][4]);

class Blender {
public:
    // Pair `cur`'s matrix loads and views with `prev`'s (once a frame, as it
    // arrives). False: nothing of this frame can be blended (the picture
    // between is the newer frame's).
    bool pair(const gx::Frame& prev, const gx::Frame& cur);
    // `cur`'s states for a picture at `phase` (0 to 2) into `out` (room for
    // cur.states.size()): position and normal matrices, lights and
    // projections moved towards the frame before (below 1) or on past cur as
    // they were moving (above 1); at 1, cur's own, bit for bit.
    // Whole states: the plain form, which the tests hold place() to.
    void states(const gx::Frame& cur, float phase, gx::State* out);
    // The same as blocks, as the frame keeps its states (gx::States): placed(i)
    // gives state i's kBlocks blocks, numbered as the frame's own below
    // cur.states.blocks() and from there the blocks of made() (made anew for this
    // picture: only those blending changes, each once where states share it).
    void place(const gx::Frame& cur, float phase);
    const uint32_t* placed(size_t state) const { return index_.data() + state * gx::States::kBlocks; }
    struct Block {
        alignas(16) uint8_t bytes[gx::States::kBlock];
    };
    const std::vector<Block, gx::Unfilled<Block>>& made() const { return made_; }
    // What the last pair() found (the tests, the stats line).
    struct Counts {
        uint32_t loads = 0, paired = 0, alone = 0, jumped = 0, views = 0, cuts = 0;
        uint32_t textures = 0, texture_snaps = 0;  // texture matrices blended, and left as the newer frame has them (a wrap, a jump)
        bool still = false;  // pair() was false because nothing moved since the frame before
    };
    const Counts& counts() const { return counts_; }
    // The groups of blocks place() blends for each picture of the pair (the stats line): matrices,
    // and lights and projections.
    size_t matrix_groups() const { return matrix_jobs_.size(); }
    size_t scene_groups() const { return scene_jobs_.size(); }

private:
    void pair_textures(const gx::Frame& prev, const gx::Frame& cur);
    struct TexBlend;
    struct Slots {
        bool moved, on_screen;
    };
    bool begin_picture(const gx::Frame& cur, float phase);
    void blend_matrices(gx::State& s, const gx::StateInfo& info, const TexBlend* tb) const;
    void blend_scene(gx::State& s, uint16_t view) const;
    Slots slots_of(const gx::StateInfo& info) const;
    void plan(const gx::Frame& cur);
    void emit(const gx::States& states, const uint8_t* block, uint32_t count, const uint32_t* from, uint32_t* out, uint32_t own);
    struct Key {
        uint64_t key;  // tag and id
        uint32_t slot, index;
    };
    struct Pose {  // a camera: rotation (a quaternion) and eye position
        float q[4], t[3];
    };
    struct Prepared {
        uint8_t how;  // 0 as loaded, 1 paired, 2 alone (the newer matrix under the blended view), 3 on the screen (as loaded)
        Motion motion;  // (alone: only m[1])
        float mv0[12];  // paired: the older frame's matrix as it was loaded (phase 0 is exactly it)
        uint32_t prev;  // paired: the older frame's load
    };
    // A state's texture matrices (XF rows 30-59, GX_TEXMTX0-9) blended from those of the older
    // frame's state that drew the same material: of the states under its first paired position
    // load, the one at the same place in their order, where both frames have as many there and the
    // two draw with the same images and texgens. An animated texture (a scroll, water) moves between
    // frames as its model does, and never towards another material's matrix.
    struct TexBlend {
        uint32_t state, groups;  // groups: bit g, the matrix at row 30 + 3g
        uint32_t from;           // tex_from_'s
        uint32_t turns;          // of groups: turned about a point (texture_turn)
    };
    std::vector<TexBlend> tex_;
    struct TexRows {
        float rows[30][4];
    };
    std::vector<TexRows> tex_from_;  // the older frame's texture matrices, once for the states whose blocks hold them
    // pair_textures' scratch. Each of the older frame's loads: paired, its states (how many, the
    // next to pair and the last, chained by tex_next_), and how many of the newer frame's go with
    // them; the older load each newer state is under (kNone: none).
    struct TexLoad {
        uint32_t count = 0, newer = 0, next = 0, last = 0;
        bool paired = false;
    };
    std::vector<TexLoad> tex_loads_;
    std::vector<uint32_t> tex_next_, tex_under_;
    struct BlockPair {  // a block of the newer frame's: the older frame's block last compared with it, whether they're the
        uint32_t older = 0xFFFFFFFFu;  // same, and whether a material's parts of them are (same_material's blocks)
        bool same = false, material = false;
    };
    std::vector<BlockPair> block_same_;
    struct FromOf {  // by the older frame's first block of texture matrices: the two after it, and their tex_from_
        uint32_t rest[2] = {}, from = 0xFFFFFFFFu;
    };
    std::vector<FromOf> from_by_block_;
    bool same_block(const gx::Frame& prev, const gx::Frame& cur, uint32_t older, uint32_t newer);
    bool same_material(const gx::Frame& prev, const gx::Frame& cur, const uint32_t* older, const uint32_t* newer);
    struct ViewPair {
        bool blend;
        Pose from, to;      // the camera: rotation and eye position
        SlerpArc arc;
        float mirror;       // -1: a reflection's camera, its third axis turned about; else 1
        float inverse[12];  // of the newer view
        float projection[2][6];
        bool has_projection;
    };
    std::vector<Key> prev_keys_, cur_keys_;
    std::vector<float> prev_models_, cur_models_;  // each keyed load's own matrix (the view taken off), twelve floats a load
    struct Middle {  // a sprite's (set_sprites): the mean of its corners from its matrix's place, in the world
        float at[3] = {};
        uint32_t corners = 0;  // 0: not a sprite
    };
    static void middles(const gx::Frame& f, std::vector<Middle>& out);
    std::vector<Middle> prev_middles_, cur_middles_;
    uint64_t keyed_serial_ = ~uint64_t{0};         // the frame cur_keys_ and cur_models_ are of (gx::Frame::serial)
    std::vector<uint8_t> prev_still_, cur_still_;  // each load: not turned by the tick that ended at its frame (0: turned, or not known)
    struct Candidate {
        float d;        // squared distance apart (0 on one spot)
        float like;     // how alike their axes are, for those as near (once `known`)
        uint32_t i, j;  // in the group: the newer frame's, the older's
        bool other;     // on the older's spot, but another copy
        bool known;     // `like` has been worked out
    };
    struct Older {  // of a group's in the older frame, what each of the newer's is held against
        float t[3];
        uint32_t load;
        uint16_t view;
        int side;  // its handedness
    };
    struct Row {  // one of the newer frame's: its candidates, first .. end
        uint32_t first = 0, end = 0;
        uint32_t tries = 0;  // how many of them were another's when their turn came
    };
    struct Spot {  // the first of a kind on a spot (its place among them)
        float t[3];
        uint16_t view;
        uint32_t at;
    };
    static constexpr uint32_t kNone = 0xFFFFFFFFu;
    static constexpr uint32_t kNew = kNone - 1;  // match_: come into view where another copy stood
    static constexpr size_t kNearestMost = 1u << 16;  // larger groups pair n-th with n-th
    std::vector<Candidate> candidates_;
    std::vector<Older> olders_;
    std::vector<Row> rows_;
    std::vector<uint32_t> nearest_;  // a heap of candidates: each row's first still free
    std::vector<Spot> spots_;
    std::vector<uint32_t> match_, cur_spot_, prev_spot_;
    std::vector<uint8_t> taken_;
    std::vector<Prepared> prepared_;  // one for each of cur's loads
    // What place() does for each picture of a pair, worked out at its first (plan): the groups of
    // blocks to blend, each once however many states share it, and the states that take each.
    struct MatrixJob {  // a state's matrix blocks (those its blended slots and texture matrices are in)
        uint32_t state;  // the first state with them (its loads and texture matrices)
        uint32_t tex;    // index into tex_, or kNone
        uint32_t count;  // blocks
        uint8_t block[6];
        uint32_t from[6], out[6];  // the frame's own, and the picture's
    };
    struct SceneJob {  // a state's lights and projection under its view
        uint32_t from[3], out[3];
        uint16_t view;
    };
    struct Use {
        uint32_t state, matrices, scene;  // the jobs it takes (kNone: none)
    };
    std::vector<MatrixJob> matrix_jobs_;
    std::vector<SceneJob> scene_jobs_;
    std::vector<Use> uses_;
    std::vector<uint32_t> matrix_table_, scene_table_;  // plan's scratch: open tables of the jobs, by their keys' hashes
    uint64_t pairs_ = 0, plan_pair_ = ~uint64_t{0};  // pair() calls, and the one the plan is of
    bool index_own_ = false;                         // index_ is the frame's own rows (no picture's)
    std::vector<ViewPair> views_;
    struct Place {  // where on the screen a view is drawn (its largest draw's viewport inside its scissor), EFB pixels
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        int side = 1;  // -1: its camera mirrors (a reflection's)
    };
    static void places(const gx::Frame& f, std::vector<Place>& out);
    void pair_views(const gx::Frame& prev, const gx::Frame& cur);
    std::vector<Place> prev_places_, cur_places_;
    std::vector<uint32_t> older_view_;             // each view's, in the older frame (kNone: none)
    std::vector<float> last_step_, step_before_;  // each view's eye movement in the pair before (below 0: not known)
    uint64_t stepped_serial_ = ~uint64_t{0};  // the newer frame of the pair last_step_ is from (gx::Frame::serial)
    std::vector<float> blended_;      // scratch: twelve floats a load, then two a view (begin_picture)
    std::vector<float> inverse_;      // scratch: ten floats a load, its blended matrix's 3x3 inverse and 1 (0: none)
    float t_ = 1.0f;                  // the picture's phase (begin_picture)
    std::vector<uint32_t> index_;     // place(): kBlocks a state
    std::vector<Block, gx::Unfilled<Block>> made_;
    uint32_t last_made_[gx::States::kBlocks];  // of made_: the last made at each place in a state
    gx::State now_;                   // scratch: the blocks of one state being blended
    Counts counts_;
};

// Whether a view's field of view or depth range jumps from one frame to the next, which is a cut (pair).
bool projection_jump(const gx::View& a, const gx::View& b);

// The maths, for the tests: motion_of and motion_at in one.
void blend_matrix(const float a[12], const float b[12], float t, float out[12]);

}  // namespace avf::interp
