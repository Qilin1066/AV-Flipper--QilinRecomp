// Super Monkey Ball's cameras, and its sequel's: what the wider picture, the draw distance and the
// pictures between frames need from the two games' code, which is the same but for where things
// are. A game says that with a class, G:
//   kSize, kWidth, kHeight, kView   a camera's size, and where its viewport's and its matrix are in it
//   flat_mode()                     whether the game shows flat pictures now, which stay 4:3
//   together()                      whether its flat parts must keep to each other now (hud.hpp)
//   line_heights()                  hud::set_line_heights, with one view on the screen
//   targets()                       whether it draws targets under the HUD's camera now (hud::set_models_follow)
//   scene_camera()                  the camera game_SceneProjection uses
//   own_camera(lr)                  whether game_Perspective's caller makes a camera of its own, 4:3
//   hud_model(lr)                   whether game_DrawModel's caller draws a part of the HUD
// Its places (game_*) are in its table, recomp/src/builds_<id>.inc.
//
// The cameras. The games keep five cameras in an array (game_Cameras), and each holds the shape of
// its own picture (the width over the height). That one number makes the
// camera's projection, the four planes things are culled against, the quads that fill its view at a
// depth, and the texture coordinates that find a reflection by where it is on the screen. So the
// picture is widened there, as a camera is applied (game_ApplyCamera): everything follows, in each
// player's part of a split screen as in the whole one. The game only ever sets the number to 4:3
// times its viewport's width over its height (fractions of the screen), so it is worked
// out from those each time and nothing has to be remembered. A camera of a small inset keeps its
// own shape: hud.cpp squeezes the inset itself.
//
// The stage viewer (game_DrawViewer, from the pause menu) sets its own 4:3 projection and culling
// planes, with constants: those two calls are widened while it runs.
//
// What the game draws under any other perspective is laid out on the 4:3 screen (the 3D parts of the
// HUD, the map): hud.cpp knows it by its shape and places it with the HUD.
//
// The view (mtxtag.cpp) is the camera's matrix as it is applied; under the HUD's own camera
// (game_FlatCamera) and in the map, whose things are placed before the lens and not in the world, it
// is no movement at all.
//
// The draw distance. The far plane is 20000 units, beyond every stage: nothing is cut off by it.
// What changes with distance is the detail of a banana's and a bumper's model, by its size on the
// screen, and where the storm stage's flames stop being drawn. They measure it with the camera's
// viewport height, so they are given one that many times larger.
#pragma once

#include <bit>
#include <cstdint>
#include <vector>

#include "build.hpp"
#include "enhance.hpp"
#include "hud.hpp"
#include "interp.hpp"
#include "video.hpp"

namespace avf::games {

template <class G>
struct MonkeyBallCameras {
    using Cpu = qilin::rt::Cpu;
    static constexpr uint32_t kCount = 5, kAspect = 0x34;
    static constexpr float kShape = 4.0f / 3.0f;
    static constexpr float kInset = 0.4f;  // of the screen: a smaller viewport is an inset, not a player's view
    static constexpr float kStill[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

    static inline bool g_in_map = false;     // the map is being drawn
    static inline bool g_in_viewer = false;  // the stage viewer is setting its camera up

    static float peek_float(uint32_t a) { return std::bit_cast<float>(qilin::rt::peek32(a)); }

    // The widening the cameras take, the same for the whole of one of the game's frames: a camera is
    // kept and put back within it (the reflections).
    static float widening() {
        static uint32_t frame = ~0u;
        static float w = 1.0f;
        if (const uint32_t now = frame_count(); now != frame) frame = now, w = G::flat_mode() ? 1.0f : enhance::widening();
        return w;
    }

    static void widen(uint32_t camera) {
        static bool widened = false;  // (never widened: nothing of the game's is written)
        const float w = widening();
        if (w == 1.0f && !widened) return;
        const float width = peek_float(camera + G::kWidth), height = peek_float(camera + G::kHeight);
        if (!(width > 0.0f) || !(height > 0.0f)) return;
        widened = true;
        const float own = kShape * (width / height);
        const uint32_t aspect = std::bit_cast<uint32_t>(width >= kInset && height >= kInset ? own * w : own);
        if (qilin::rt::peek32(camera + kAspect) != aspect) qilin::rt::poke32(camera + kAspect, aspect);
    }

    static void view_from(uint32_t camera) {
        float m[12];
        for (unsigned i = 0; i < 12; ++i) m[i] = peek_float(camera + G::kView + 4 * i);
        mtxtag::set_view(g_in_map ? kStill : m);
    }

    static uint32_t cameras() {
        static const build::Data place("game_Cameras");
        return place();
    }

    static void with_camera(Cpu& c, uint32_t place) {
        const uint32_t id = c.r[3];
        if (id >= kCount) qilin::rt::fatal(&c, "the game applies camera %u: it has %u", id, kCount);
        const uint32_t camera = cameras() + id * G::kSize;
        if (id == 0) {  // the first player's part of the screen: READY and GO lie over the edge between the parts
            const bool split = peek_float(camera + G::kWidth) < 1.0f || peek_float(camera + G::kHeight) < 1.0f;
            hud::set_line_heights(split ? 2.0f : G::line_heights());
            hud::set_together(G::together());
            hud::set_models_follow(G::targets());
        }
        widen(camera);
        qilin::rt::wrapped(place)(c);
        view_from(camera);
    }
    static void apply_camera(Cpu& c) {
        static const uint32_t place = build::at("game_ApplyCamera");
        with_camera(c, place);
    }
    static void apply_camera_only(Cpu& c) {
        static const uint32_t place = build::at("game_ApplyCameraOnly");
        with_camera(c, place);
    }
    static void apply_camera_only_2(Cpu& c) {
        static const uint32_t place = build::at("game_ApplyCameraOnly2");
        with_camera(c, place);
    }

    // A camera's projection again, for what is left to draw at the scene's end.
    static void scene_projection(Cpu& c) {
        static const uint32_t place = build::at("game_SceneProjection");
        widen(G::scene_camera());
        qilin::rt::wrapped(place)(c);
    }

    static void flat_camera(Cpu& c) {
        static const uint32_t place = build::at("game_FlatCamera");
        g_in_viewer = false;  // (the viewer ends with it)
        qilin::rt::wrapped(place)(c);
        mtxtag::set_view(kStill);
    }

    static void draw_map(Cpu& c) {
        static const uint32_t place = build::at("game_DrawMap");
        g_in_map = true;
        mtxtag::set_view(kStill);
        qilin::rt::wrapped(place)(c);
        g_in_map = false;
    }

    static void draw_viewer(Cpu& c) {
        static const uint32_t place = build::at("game_DrawViewer");
        g_in_viewer = true;
        qilin::rt::wrapped(place)(c);
        g_in_viewer = false;
    }
    // The viewer's camera (r3), put into the matrices everything reads.
    static void viewer_camera(Cpu& c) {
        static const uint32_t place = build::at("game_ViewerCamera");
        const uint32_t camera = c.r[3];
        widen(camera);
        qilin::rt::wrapped(place)(c);
        view_from(camera);
    }
    // Its projection and its culling planes: the aspect in f2, 4:3 exactly (a camera's own, widened, isn't).
    static void viewer_aspect(Cpu& c) {
        // (Any other caller is left before widening(): the game's boot has one, and what G reads isn't linked yet.)
        if (!g_in_viewer && !G::own_camera(build::known(c.lr))) return;
        hud::set_together(G::together());  // (here too: a party game with cameras of its own applies none of the five)
        if (const float w = widening(); w != 1.0f && float(c.ps0[2]) == kShape) c.ps0[2] = c.ps1[2] = kShape * w;
    }
    static void perspective(Cpu& c) {
        static const uint32_t place = build::at("game_Perspective");
        viewer_aspect(c);
        qilin::rt::wrapped(place)(c);
    }
    static void cull_planes(Cpu& c) {
        static const uint32_t place = build::at("game_CullPlanes");
        viewer_aspect(c);
        qilin::rt::wrapped(place)(c);
    }

    // A model that belongs to a flat part (the arrow in the WIND box): drawn with the camera's own
    // shape, so that it is placed as the flat parts are.
    static void draw_model(Cpu& c) {
        static const uint32_t place = build::at("game_DrawModel");
        if (!G::hud_model(build::known(c.lr))) return qilin::rt::wrapped(place)(c);
        at_own_shape(c, place);
    }
    // The same where a function draws nothing else (Monkey Golf's arrow).
    static void draw_wind(Cpu& c) {
        static const uint32_t place = build::at("game_DrawWind");
        at_own_shape(c, place);
    }
    static void at_own_shape(Cpu& c, uint32_t place) {
        static const uint32_t projection = build::at("game_SceneProjection");
        const uint32_t camera = widening() != 1.0f ? G::scene_camera() : 0;
        if (!camera) return qilin::rt::wrapped(place)(c);
        const auto project = [&c](uint32_t at) {
            const Cpu kept = c;  // (called in the middle of the game's own call)
            qilin::rt::wrapped(at)(c);
            c = kept;
        };
        const uint32_t aspect = qilin::rt::peek32(camera + kAspect);
        const float own = kShape * (peek_float(camera + G::kWidth) / peek_float(camera + G::kHeight));
        qilin::rt::poke32(camera + kAspect, std::bit_cast<uint32_t>(own));
        project(projection);
        qilin::rt::wrapped(place)(c);
        qilin::rt::poke32(camera + kAspect, aspect);
        project(projection);
    }

    // Monkey Golf's fades from one camera to the next: the picture kept, drawn on a mesh that fills the
    // scene's camera. Its shape is the flat camera's 4:3 (game_FlatShape): widened while it is drawn.
    static void in_wide_shape(Cpu& c, uint32_t place) {
        static const build::Data flat_shape("game_FlatShape");
        const float w = widening();
        if (w == 1.0f) return qilin::rt::wrapped(place)(c);
        const uint32_t at = flat_shape(), own = qilin::rt::peek32(at);
        qilin::rt::poke32(at, std::bit_cast<uint32_t>(std::bit_cast<float>(own) * w));
        qilin::rt::wrapped(place)(c);
        qilin::rt::poke32(at, own);
    }
    static void fade_texture(Cpu& c) {
        static const uint32_t place = build::at("game_FadeTexture");
        in_wide_shape(c, place);
    }
    static void draw_fade(Cpu& c) {
        static const uint32_t place = build::at("game_DrawFade");
        in_wide_shape(c, place);
    }
    static void draw_fade_2(Cpu& c) {
        static const uint32_t place = build::at("game_DrawFade2");
        in_wide_shape(c, place);
    }
    static void draw_fade_3(Cpu& c) {
        static const uint32_t place = build::at("game_DrawFade3");
        in_wide_shape(c, place);
    }

    // A thing whose detail or reach goes by its size on the screen: drawn as if the current camera's
    // viewport were as many times taller as the draw distance asks.
    static void from_nearer(Cpu& c, uint32_t place) {
        const unsigned times = enhance::draw_distance();
        static const build::Data current("game_CurrentCamera");
        const uint32_t camera = times > 1 ? qilin::rt::peek32(current()) : 0;
        if (!camera) return qilin::rt::wrapped(place)(c);
        const uint32_t height = qilin::rt::peek32(camera + G::kHeight);
        qilin::rt::poke32(camera + G::kHeight, std::bit_cast<uint32_t>(std::bit_cast<float>(height) * float(times)));
        qilin::rt::wrapped(place)(c);
        qilin::rt::poke32(camera + G::kHeight, height);
    }
    static void banana_detail(Cpu& c) {
        static const uint32_t place = build::at("game_BananaDetail");
        from_nearer(c, place);
    }
    static void draw_bumper(Cpu& c) {
        static const uint32_t place = build::at("game_DrawBumper");
        from_nearer(c, place);
    }
    static void draw_flame(Cpu& c) {
        static const uint32_t place = build::at("game_DrawStageThing");
        from_nearer(c, place);
    }

    // MusyX counts the time since the sound's last interrupt as time the DSP no longer has for the
    // next 5 ms of sound, and ends every voice when what is left looks too short: a stream of music
    // ended so is never started again, and its port is lost. Here the DSP's work is done at once
    // whenever it is given, so none is lost, however long this thread was kept waiting.
    static void sound_time_spent(Cpu& c) { c.r[3] = 0; }

    // What is drawn later in a frame (what is seen through, sorted) waits in one pool, emptied each
    // frame. With the pool full, Monkey Ball 2 writes a line's ends (a spark's) to address 0, as Monkey
    // Shot does two things of its own, and Monkey Ball stops with an error of its own: they are left out
    // then. (Never sooner: what the console draws is drawn.)
    static bool pool_holds(uint32_t bytes) {
        static const build::Data place("game_FramePool");
        return qilin::rt::peek32(place() + 12) >= bytes;
    }
    static void draw_line(Cpu& c) {
        static const uint32_t place = build::at("game_DrawLine");
        if (pool_holds(0x60 + 0x20)) qilin::rt::wrapped(place)(c);
    }
    static void shot_later(Cpu& c) {
        static const uint32_t place = build::at("game_ShotLater");
        if (pool_holds(0xC)) qilin::rt::wrapped(place)(c);
    }
    static void shot_later_2(Cpu& c) {
        static const uint32_t place = build::at("game_ShotLater2");
        if (pool_holds(0xC)) qilin::rt::wrapped(place)(c);
    }

    static std::span<const qilin::rt::Provided> hooks() {
        static constexpr build::Native kHooks[] = {
            {"game_ApplyCamera", apply_camera, "a camera applied (its shape, the view)"},
            {"game_ApplyCameraOnly", apply_camera_only, "a camera applied without its viewport (its shape, the view)"},
            {"game_ApplyCameraOnly2", apply_camera_only_2, "the same, a second copy of it"},
            {"game_SceneProjection", scene_projection, "a camera's projection again (its shape)"},
            {"game_FlatCamera", flat_camera, "the HUD's own camera (no view)"},
            {"game_DrawMap", draw_map, "the map (no view)"},
            {"game_DrawViewer", draw_viewer, "the stage viewer (its shape)"},
            {"game_ViewerCamera", viewer_camera, "the stage viewer's camera (the view)"},
            {"game_Perspective", perspective, "the perspective projection (the stage viewer's and a game's own cameras' shape)"},
            {"game_CullPlanes", cull_planes, "the culling planes (the stage viewer's shape)"},
            {"game_DrawModel", draw_model, "a model (the HUD's own ones)"},
            {"game_DrawWind", draw_wind, "the wind's arrow (the HUD's)"},
            {"game_FadeTexture", fade_texture, "a fade's texture coordinates (the camera's shape)"},
            {"game_DrawFade", draw_fade, "a fade's mesh (the camera's shape)"},
            {"game_DrawFade2", draw_fade_2, "another fade's"},
            {"game_DrawFade3", draw_fade_3, "a third fade's"},
            {"game_BananaDetail", banana_detail, "a banana's detail by its distance"},
            {"game_DrawBumper", draw_bumper, "a bumper (its detail by its distance)"},
            {"game_DrawStageThing", draw_flame, "a stage's own things (how far the flames are drawn)"},
            {"game_DrawLine", draw_line, "a line (left out when the frame's pool is full)"},
            {"game_ShotLater", shot_later, "a thing of Monkey Shot's (the same)"},
            {"game_ShotLater2", shot_later_2, "another (the same)"},
            {"game_SoundTimeSpent", sound_time_spent, "the time the DSP has lost (none)"},
        };
        static std::vector<qilin::rt::Provided> at;  // (the running build's addresses)
        if (!build::has("game_ApplyCamera")) return build::resolve_hooks(kHooks, at);  // (another region's, whose cameras weren't found: the rest)
        hud::set_flat_cameras(true);
        hud::set_keeps_pictures(true);
        hud::set_own_places(true);
        hud::set_panes(true);  // Monkey Race's REVERSE, in the middle of each player's view
        hud::set_line_gap(0.12f);  // "FLOOR 1" and "STAGE 1", each letter a sprite, are one line, and "HOLE" and its "1"
        interp::set_scene_depth(400.0f);  // units: about a stage across, where the far plane is 20000
        return build::resolve_hooks(kHooks, at);
    }
};

}  // namespace avf::games
