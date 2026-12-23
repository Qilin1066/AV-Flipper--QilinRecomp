// Super Monkey Ball (USA, disc GMBE8P): the description the shared runtime reads (game.hpp),
// and what its wider picture, its draw distance and its pictures between frames need from its code.
// Its addresses are recomp/src/builds_gmbe8p.inc's.
//
// The cameras. The game keeps five cameras in an array (game_Cameras, 0x284 bytes each), and each
// holds the shape of its own picture (+34, the width over the height). That one number makes the
// camera's projection, the four planes things are culled against, the quads that fill its view at a
// depth, and the texture coordinates that find a reflection by where it is on the screen. So the
// picture is widened there, as a camera is applied (game_ApplyCamera): everything follows, in each
// player's part of a split screen as in the whole one. The game only ever sets the number to 4:3
// times its viewport's width over its height (+48, +4C: fractions of the screen), so it is worked
// out from those each time and nothing has to be remembered. A camera of a small inset keeps its
// own shape: hud.cpp squeezes the inset itself.
//
// The stage viewer (game_DrawViewer, from the pause menu) sets its own 4:3 projection and culling
// planes, with constants: those two calls are widened while it runs.
//
// What the game draws under any other perspective is laid out on the 4:3 screen (the 3D parts of the
// HUD, the map): hud.cpp knows it by its shape and places it with the HUD.
//
// The view (mtxtag.cpp) is the camera's matrix (+144) as it is applied; under the HUD's own camera
// (game_FlatCamera) and in the map, whose things are placed before the lens and not in the world, it
// is no movement at all.
//
// The draw distance. The far plane is 20000 units, beyond every stage: nothing is cut off by it.
// What changes with distance is the detail of a banana's and a bumper's model, by its size on the
// screen, and where the storm stage's flames stop being drawn. They measure it with the camera's
// viewport height, so they are given one that many times larger.
#include "game.hpp"

#include <bit>
#include <cstdint>
#include <vector>

#include "build.hpp"
#include "enhance.hpp"
#include "hud.hpp"
#include "interp.hpp"
#include "video.hpp"

namespace avf::games {
namespace {

namespace rt = qilin::rt;
using rt::Cpu;

constexpr uint32_t kCameraSize = 0x284, kCameraCount = 5;
constexpr uint32_t kAspect = 0x34, kWidth = 0x48, kHeight = 0x4C, kView = 0x144;
constexpr float kShape = 4.0f / 3.0f;
constexpr float kInset = 0.4f;  // of the screen: a smaller viewport is an inset, not a player's view

float peek_float(uint32_t a) { return std::bit_cast<float>(rt::peek32(a)); }

// The widening the cameras take, the same for the whole of one of the game's frames: a camera is
// kept and put back within it (the reflections). None in the menus: they stay 4:3 as other flat
// pictures do, with the monkeys of the character menu, a camera's, over the wreaths drawn for them.
constexpr uint32_t kMenus = 1;
float widening() {
    static uint32_t frame = ~0u;
    static float w = 1.0f;
    if (const uint32_t now = frame_count(); now != frame) {
        static const uint32_t mode = build::at("game_Mode");
        frame = now, w = rt::peek16(mode) == kMenus ? 1.0f : enhance::widening();
    }
    return w;
}

void widen(uint32_t camera) {
    static bool widened = false;  // (never widened: nothing of the game's is written)
    const float w = widening();
    if (w == 1.0f && !widened) return;
    const float width = peek_float(camera + kWidth), height = peek_float(camera + kHeight);
    if (!(width > 0.0f) || !(height > 0.0f)) return;
    widened = true;
    const float own = kShape * (width / height);
    const uint32_t aspect = std::bit_cast<uint32_t>(width >= kInset && height >= kInset ? own * w : own);
    if (rt::peek32(camera + kAspect) != aspect) rt::poke32(camera + kAspect, aspect);
}

bool g_in_map = false;     // the map is being drawn
bool g_in_viewer = false;  // the stage viewer is setting its camera up

constexpr float kStill[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

void view_from(uint32_t camera) {
    float m[12];
    for (unsigned i = 0; i < 12; ++i) m[i] = peek_float(camera + kView + 4 * i);
    mtxtag::set_view(g_in_map ? kStill : m);
}

template <class Address>
void with_camera(Cpu& c, Address place) {
    const uint32_t id = c.r[3];
    if (id >= kCameraCount) rt::fatal(&c, "the game applies camera %u: it has %u", id, kCameraCount);
    static const uint32_t cameras = build::at("game_Cameras");
    const uint32_t camera = cameras + id * kCameraSize;
    widen(camera);
    rt::wrapped(place())(c);
    view_from(camera);
}
void apply_camera(Cpu& c) {
    with_camera(c, [] { static const uint32_t a = build::at("game_ApplyCamera"); return a; });
}
void apply_camera_only(Cpu& c) {
    with_camera(c, [] { static const uint32_t a = build::at("game_ApplyCameraOnly"); return a; });
}

// The first camera's projection again, for what is left to draw at the scene's end.
void scene_projection(Cpu& c) {
    static const uint32_t place = build::at("game_SceneProjection"), cameras = build::at("game_Cameras");
    widen(cameras);
    rt::wrapped(place)(c);
}

void flat_camera(Cpu& c) {
    static const uint32_t place = build::at("game_FlatCamera");
    g_in_viewer = false;  // (the viewer ends with it)
    rt::wrapped(place)(c);
    mtxtag::set_view(kStill);
}

void draw_map(Cpu& c) {
    static const uint32_t place = build::at("game_DrawMap");
    g_in_map = true;
    mtxtag::set_view(kStill);
    rt::wrapped(place)(c);
    g_in_map = false;
}

void draw_viewer(Cpu& c) {
    static const uint32_t place = build::at("game_DrawViewer");
    g_in_viewer = true;
    rt::wrapped(place)(c);
    g_in_viewer = false;
}
// The viewer's camera (r3), put into the matrices everything reads.
void viewer_camera(Cpu& c) {
    static const uint32_t place = build::at("game_ViewerCamera");
    const uint32_t camera = c.r[3];
    widen(camera);
    rt::wrapped(place)(c);
    view_from(camera);
}
// Its projection and its culling planes: the aspect in f2, 4:3 exactly (a camera's own, widened, isn't).
void viewer_aspect(Cpu& c) {
    if (const float w = widening(); g_in_viewer && w != 1.0f && float(c.ps0[2]) == kShape) c.ps0[2] = c.ps1[2] = kShape * w;
}
void perspective(Cpu& c) {
    static const uint32_t place = build::at("game_Perspective");
    viewer_aspect(c);
    rt::wrapped(place)(c);
}
void cull_planes(Cpu& c) {
    static const uint32_t place = build::at("game_CullPlanes");
    viewer_aspect(c);
    rt::wrapped(place)(c);
}

// A thing whose detail or reach goes by its size on the screen: drawn as if the current camera's
// viewport were as many times taller as the draw distance asks.
template <class Address>
void from_nearer(Cpu& c, Address place) {
    const unsigned times = enhance::draw_distance();
    static const uint32_t current = build::at("game_CurrentCamera");
    const uint32_t camera = times > 1 ? rt::peek32(current) : 0;
    if (!camera) return rt::wrapped(place())(c);
    const uint32_t height = rt::peek32(camera + kHeight);
    rt::poke32(camera + kHeight, std::bit_cast<uint32_t>(std::bit_cast<float>(height) * float(times)));
    rt::wrapped(place())(c);
    rt::poke32(camera + kHeight, height);
}
void banana_detail(Cpu& c) {
    from_nearer(c, [] { static const uint32_t a = build::at("game_BananaDetail"); return a; });
}
void draw_bumper(Cpu& c) {
    from_nearer(c, [] { static const uint32_t a = build::at("game_DrawBumper"); return a; });
}
void draw_flame(Cpu& c) {
    from_nearer(c, [] { static const uint32_t a = build::at("game_DrawStageThing"); return a; });
}

const build::Native kHooks[] = {
    {"game_ApplyCamera", apply_camera, "a camera applied (its shape, the view)"},
    {"game_ApplyCameraOnly", apply_camera_only, "a camera applied without its viewport (its shape, the view)"},
    {"game_SceneProjection", scene_projection, "the first camera's projection (its shape)"},
    {"game_FlatCamera", flat_camera, "the HUD's own camera (no view)"},
    {"game_DrawMap", draw_map, "the map (no view)"},
    {"game_DrawViewer", draw_viewer, "the stage viewer (its shape)"},
    {"game_ViewerCamera", viewer_camera, "the stage viewer's camera (the view)"},
    {"game_Perspective", perspective, "the perspective projection (the stage viewer's shape)"},
    {"game_CullPlanes", cull_planes, "the culling planes (the stage viewer's shape)"},
    {"game_BananaDetail", banana_detail, "a banana's detail by its distance"},
    {"game_DrawBumper", draw_bumper, "a bumper (its detail by its distance)"},
    {"game_DrawStageThing", draw_flame, "a stage's own things (how far the flames are drawn)"},
};

std::span<const rt::Provided> hooks() {
    static std::vector<rt::Provided> at;  // (the running build's addresses)
    hud::set_flat_cameras(true);
    hud::set_line_gap(0.1f);  // "FLOOR 1", each letter a sprite, is one line
    interp::set_scene_depth(400.0f);  // units: about a stage across, where the far plane is 20000
    return build::resolve_hooks(kHooks, at);
}

}  // namespace

const Game supermonkeyball = {
    .exe = "supermonkeyball",
    .title = "Super Monkey Ball",
    .window_title = "Super Monkey Ball",
    .disc_id = "GMBE8P",
    .hooks = hooks,
};

}  // namespace avf::games
