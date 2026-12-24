// F-Zero GX's cameras and F-Zero AX's: what the wider picture, the draw distance and the pictures
// between frames need from the two games' code, which is one engine's. A game says where things are
// with a class, G, by return addresses in its own code (the lifter's, for a module's):
//   view_lens(lr)      whether game_SetLens's caller sets a race view's projection
//   view_frustum(lr)   whether game_ViewFrustum's caller makes the culling planes of one
//   layout_mode(lr)    whether game_PictureMode's caller lays the HUD out by it
//   kModels            the matrix loads that draw a model, and the register that has it (interp.hpp)
//   kSprites           those that draw a jet's sprites (interp::set_sprites)
//   flat_scene(n)      whether scene n (game_Scene) is drawn for a 4:3 picture only
//   detail(lr)         whether game_LensTangent's caller chooses a model's detail, or whether a small
//                      thing is drawn, by its size on the screen
// Its places (game_*) are in its table, recomp/src/builds_<id>.inc.
//
// The games have a wide picture of their own: GX's Options screen sets it, and AX has the same code
// with nothing that sets it. The cameras are then 16:9, and every menu, the HUD and the
// split screens are laid out narrower across, for a television that stretches the picture. So a
// picture of 16:9 or more is that one, answered where the games ask for it (game_PictureIsWide); the
// games' own setting is never written, and GX's shows and saves what the player chose there. Chosen there with this
// port's shape left at 4:3, the picture is shown 16:9 too.
//
// Beyond the games' own shape (21:9, or 16:10 over the 4:3 one) the race views are widened: each
// keeps its shape, which its projection (game_SetLens) and its culling planes (game_ViewFrustum) are
// made from as the view is used, and the effects read back from the projection. Every
// other camera (a machine in a menu, the title) keeps the game's shape, and hud.cpp places what is
// drawn under one in a race with the HUD.
//
// A view's shape is worked out as a race is laid out and kept: the setting may change after it, so
// what comes in is brought to the shape of now (in_view).
//
// The view (mtxtag.cpp) is the matrix game_ApplyCamera leaves for everything drawn after it; drawing
// over the whole screen (game_WholeScreen) has none.
//
// The draw distance. The far plane is 90000 units, beyond every course. What changes with distance is
// which of a model's details is drawn, and where small things fade out: both by the size on the
// screen, from the tangent of the view's half angle (game_LensTangent). They are given one that many
// times smaller.
#pragma once

#include <bit>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <span>
#include <vector>

#include "build.hpp"
#include "enhance.hpp"
#include "hud.hpp"
#include "interp.hpp"
#include "video.hpp"

namespace avf::games {

template <class G>
struct FZeroCameras {
    using Cpu = qilin::rt::Cpu;
    static constexpr float kNarrow = 4.0f / 3.0f, kWide = 16.0f / 9.0f;
    static constexpr uint16_t kNoScene = 0xFFFF;  // game_Scene between two scenes
    static constexpr float kStill[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

    // Whether the game's own wide picture is wanted, the same for the whole of one of its frames.
    static bool wants_wide() {
        static uint32_t frame = ~0u;
        static bool wide = false;
        if (const uint32_t now = frame_count(); now != frame) frame = now, wide = enhance::asked_shape() > kWide - 0.05f;
        return wide;
    }

    static void picture_is_wide(Cpu& c) {
        static const uint32_t place = build::at("game_PictureIsWide");
        static const build::Data scene("game_Scene");
        qilin::rt::wrapped(place)(c);
        const uint32_t at = scene(), pair = qilin::rt::peek32(at & ~3u);
        const uint16_t number = uint16_t(at & 2 ? pair : pair >> 16);
        if (number == kNoScene) c.r[3] = enhance::own_shape() > kNarrow + 0.01f;  // (between two: as before)
        else if (G::flat_scene(number)) c.r[3] = 0;
        else if (wants_wide()) c.r[3] = 1;
        enhance::set_own_shape(c.r[3] != 0 ? kWide : kNarrow);
    }
    static void picture_mode(Cpu& c) {
        static const uint32_t place = build::at("game_PictureMode");
        const uint32_t lr = c.lr;
        qilin::rt::wrapped(place)(c);
        if (G::layout_mode(build::known(lr))) c.r[3] = enhance::own_shape() > kNarrow + 0.01f;
    }

    // A view's shape as it is shown now: the games' shapes are 4:3 or 16:9, times 1, 1/2 (side by
    // side) or 2 (one above the other).
    static float in_view(float aspect) {
        for (const float whole : {kNarrow, kWide})
            for (const float part : {1.0f, 0.5f, 2.0f})
                if (std::fabs(aspect - whole * part) < 1e-3f) {
                    const float own = enhance::own_shape();
                    return (own == whole ? aspect : own * part) * enhance::widening();
                }
        return aspect * enhance::widening();
    }
    static void widen(Cpu& c) {
        const float aspect = float(c.ps0[2]), shown = in_view(aspect);
        if (shown != aspect) c.ps0[2] = c.ps1[2] = shown;
    }

    static void set_lens(Cpu& c) {  // (field of view f1, aspect f2, near f3, far f4)
        static const uint32_t place = build::at("game_SetLens");
        if (G::view_lens(build::known(c.lr))) widen(c);
        qilin::rt::wrapped(place)(c);
    }
    static void view_frustum(Cpu& c) {  // (place r3, angles r4, field of view f1, aspect f2, across f3 and down f4)
        static const uint32_t place = build::at("game_ViewFrustum");
        if (G::view_frustum(build::known(c.lr))) widen(c);
        qilin::rt::wrapped(place)(c);
    }

    static void lens_tangent(Cpu& c) {
        static const uint32_t place = build::at("game_LensTangent");
        const uint32_t lr = c.lr;
        qilin::rt::wrapped(place)(c);
        if (const unsigned times = enhance::draw_distance(); times > 1 && G::detail(build::known(lr)))
            c.ps0[1] = c.ps1[1] = float(c.ps0[1]) / float(times);
    }

    static void apply_camera(Cpu& c) {  // (view number r3)
        static const uint32_t place = build::at("game_ApplyCamera");
        static const build::Data view("game_View");
        qilin::rt::wrapped(place)(c);
        const uint32_t at = qilin::rt::peek32(view());
        float m[12];
        for (unsigned i = 0; i < 12; ++i) m[i] = std::bit_cast<float>(qilin::rt::peek32(at + 4 * i));
        mtxtag::set_view(m);
    }
    static void whole_screen(Cpu& c) {
        static const uint32_t place = build::at("game_WholeScreen");
        qilin::rt::wrapped(place)(c);
        mtxtag::set_view(kStill);
    }

    static std::span<const qilin::rt::Provided> hooks() {
        static constexpr build::Native kHooks[] = {
            {"game_PictureIsWide", picture_is_wide, "whether the picture is the game's wide one"},
            {"game_PictureMode", picture_mode, "the picture's mode (the HUD's layout)"},
            {"game_SetLens", set_lens, "a camera's projection (a race view's shape)"},
            {"game_ViewFrustum", view_frustum, "a camera's culling planes (a race view's shape)"},
            {"game_LensTangent", lens_tangent, "the view's half angle (detail by the size on the screen)"},
            {"game_ApplyCamera", apply_camera, "a race view applied (the view)"},
            {"game_WholeScreen", whole_screen, "the whole screen again (no view)"},
        };
        static std::vector<qilin::rt::Provided> at;  // (the running build's addresses)
        if (!build::has("game_ApplyCamera")) return build::resolve_hooks(kHooks, at);  // (another region's, whose cameras weren't found: none)
        static std::vector<mtxtag::Site> models(std::begin(G::kModels), std::end(G::kModels));
        static std::vector<uint32_t> sprites(std::begin(G::kSprites), std::end(G::kSprites));
        for (mtxtag::Site& s : models) s.lr = build::here(s.lr);
        for (uint32_t& s : sprites) s = build::here(s);
        hud::set_flat_cameras(true);
        hud::set_panes(true);
        hud::set_keeps_pictures(true);
        mtxtag::set_sites(models);
        interp::set_sprites(sprites);
        interp::set_scene_depth(4000.0f);  // units: machines move some tens a frame, where the far plane is 90000
        return build::resolve_hooks(kHooks, at);
    }
};

}  // namespace avf::games
