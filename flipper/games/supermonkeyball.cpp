// Super Monkey Ball (USA, disc GMBE8P): the description the shared runtime reads (game.hpp), and
// what monkeyball_cameras.hpp needs to know of its cameras. Its addresses are
// recomp/src/builds_gmbe8p.inc's.
#include "game.hpp"

#include <cstdint>

#include "build.hpp"
#include "monkeyball_cameras.hpp"

namespace avf::games {
namespace {

struct Cameras {
    static constexpr uint32_t kSize = 0x284, kWidth = 0x48, kHeight = 0x4C, kView = 0x144;
    // The menus, with the monkeys of the character menu, a camera's, over the wreaths drawn for them;
    // and the logos, flat until a ball rolls into the last of them.
    static bool flat_mode() {
        constexpr uint32_t kMenus = 1, kLogos[2] = {3, 4};
        constexpr uint32_t kSubmode = 4;  // the submode is as many bytes before the mode
        static const uint32_t place = build::at("game_Mode");
        const uint32_t submode = qilin::rt::peek16(place - kSubmode);
        return qilin::rt::peek16(place) == kMenus || submode == kLogos[0] || submode == kLogos[1];
    }
    static bool together() { return false; }
    static float line_heights() { return 1e9f; }  // any
    static bool targets() { return false; }
    static bool own_camera(uint32_t) { return false; }
    // The wind's arrow in Monkey Target (mkbe.rel_mini_pilot.rel; the return address, the lifter's).
    static bool hud_model(uint32_t lr) { return lr == 0x81991A54u; }
    static uint32_t scene_camera() { return MonkeyBallCameras<Cameras>::cameras(); }  // the first
};

}  // namespace

const Game supermonkeyball = {
    .exe = "supermonkeyball",
    .title = "Super Monkey Ball",
    .window_title = "Super Monkey Ball",
    .disc_id = "GMBE8P",
    .hooks = MonkeyBallCameras<Cameras>::hooks,
};

}  // namespace avf::games
