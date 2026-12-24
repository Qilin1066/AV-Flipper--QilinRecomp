// Super Monkey Ball 2 (USA, disc GM2E8P): the description the shared runtime reads (game.hpp), and
// what monkeyball_cameras.hpp needs to know of its cameras. Its addresses are
// recomp/src/builds_gm2e8p.inc's; the cameras are mkb2.main_loop.rel's, which is always linked while
// they are used.
#include "game.hpp"

#include <cstdint>

#include "build.hpp"
#include "monkeyball_cameras.hpp"

namespace avf::games {
namespace {

struct Cameras {
    static constexpr uint32_t kSize = 0x28C, kWidth = 0x50, kHeight = 0x54, kView = 0x14C;
    // Story mode's choice of a stage (and its name entry): a drawing from edge to edge, over a dish the
    // camera draws. And the game has a wide picture of its own (game_OwnWide), which cuts the 4:3 one's
    // top and bottom: under it the cameras are left as they are.
    static bool choosing() {
        static const build::Data submode("game_Submode");
        constexpr uint32_t kScenario[] = {0x57, 0x58, 0x59, 0x5E};
        const uint32_t now = qilin::rt::peek32(submode());
        for (const uint32_t s : kScenario)
            if (now == s) return true;
        return false;
    }
    static bool flat_mode() {
        static const build::Data own_wide("game_OwnWide");
        return choosing() || *qilin::rt::guest_ptr(own_wide()) != 0;
    }
    static uint32_t mode() {
        static const build::Data place("game_Mode");
        return qilin::rt::peek32(place());
    }
    // The select menus: monkeys that a camera draws, in wreaths that are flat. And Monkey Fight, whose
    // four players' panels are a row from edge to edge. And the name entry with its ranking, and the
    // rankings the title shows: headings over columns.
    static bool together() {
        constexpr uint32_t kMenus = 1, kTogether[] = {0x0B, 0x0C, 0x3F, 0x40, 0xBE};  // (the rankings, the name entry, the fight)
        static const build::Data submode("game_Submode");
        const uint32_t now = qilin::rt::peek32(submode());
        for (const uint32_t s : kTogether)
            if (now == s) return true;
        return mode() == kMenus;
    }
    // Whether a stage, and not a menu, is there to be tilted (before the game's own module is linked: nothing).
    static bool stage() {
        constexpr uint32_t kMenus = 1;
        if (!build::has("game_Mode")) return false;  // (another region's, where it wasn't found)
        static const build::Data place("game_Mode");
        return place.linked() && mode() != kMenus && !choosing();
    }
    // In the main game the clock in the middle is no part of the score's line, nor in Monkey Shot the
    // letters of GO, which fall past it.
    static float line_heights() {
        constexpr uint32_t kMainGame = 2;
        return mode() == kMainGame || targets() ? 2.0f : 1e9f;
    }
    // Monkey Shot's enemies, missiles, sights and hits: models before the HUD's camera.
    static bool targets() {
        constexpr uint32_t kShot = 0xB0;
        static const build::Data submode("game_Submode");
        return qilin::rt::peek32(submode()) == kShot;
    }
    // The stage viewer's (mkb2.main_game.rel, from the pause menu), and Monkey Tennis's three, which it
    // keeps itself (mkb2.tennis.rel); return addresses, the lifter's.
    static bool own_camera(uint32_t lr) { return lr == 0x81A515F8u || lr == 0x81EE46D8u || lr == 0x81EE6424u || lr == 0x81EE675Cu; }
    // The wind's arrow in Monkey Target (mkb2.pilot2.rel; Monkey Golf's is game_DrawWind).
    static bool hud_model(uint32_t lr) { return lr == 0x81D589D8u; }
    // The current one, or before there is one the first.
    static uint32_t scene_camera() {
        static const build::Data current("game_CurrentCamera");
        const uint32_t camera = qilin::rt::peek32(current());
        return camera ? camera : MonkeyBallCameras<Cameras>::cameras();
    }
};

}  // namespace

const Game supermonkeyball2 = {
    .exe = "supermonkeyball2",
    .title = "Super Monkey Ball 2",
    .window_title = "Super Monkey Ball 2",
    .disc_id = "GM2E8P",
    .hooks = MonkeyBallCameras<Cameras>::hooks,
    .motion_steers = Cameras::stage,
};

}  // namespace avf::games
