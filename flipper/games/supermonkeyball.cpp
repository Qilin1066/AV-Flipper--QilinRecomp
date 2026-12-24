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
    static uint32_t mode_place() {
        static const uint32_t place = build::at("game_Mode");
        return place;
    }
    static uint32_t submode() { return qilin::rt::peek16(mode_place() - 4); }  // (it is four bytes before the mode)
    // The menus, with the monkeys of the character menu, a camera's, over the wreaths drawn for them;
    // and the logos, flat until a ball rolls into the last of them.
    static bool flat_mode() {
        constexpr uint32_t kMenus = 1, kLogos[2] = {3, 4};
        const uint32_t now = submode();
        return qilin::rt::peek16(mode_place()) == kMenus || now == kLogos[0] || now == kLogos[1];
    }
    // The tables of names: headings over columns, each a line of its own. (The name entry, whose table
    // and ranking are one submode, and the ranking the title shows.) And Monkey Fight, whose four players'
    // panels are a row from edge to edge.
    static bool together() {
        constexpr uint32_t kNameEntry[2] = {0x3F, 0x40}, kRanking[2] = {0x0B, 0x0C}, kFight[2] = {0x94, 0x95};
        const uint32_t now = submode();
        return now == kNameEntry[0] || now == kNameEntry[1] || now == kRanking[0] || now == kRanking[1] || now == kFight[0] || now == kFight[1];
    }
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
    .motion_steers = [] { return build::has("game_Mode") && !Cameras::flat_mode(); },  // (not in the menus, whose choice would run off)
};

}  // namespace avf::games
