// F-Zero AX (Triforce, disc GFZJ8P): the description the shared runtime reads (game.hpp).
// Its addresses are recomp/src/builds_gfzj8p.inc's.
#include "fzero_cameras.hpp"
#include "game.hpp"

namespace avf::games {
namespace {

// Where in this game's code (fzero_cameras.hpp): return addresses.
struct Cameras {
    static constexpr mtxtag::Site kModels[] = {
        {0x8008C630u, 31}, {0x8008C06Cu, 30},                             // a model, if it is in view
        {0x8008B4E0u, 31, 8}, {0x8008B6FCu, 31, 8}, {0x8008B928u, 31, 8},  // one put off to be sorted
    };
    // The sprites of a machine's jets: a cross, a trail, a glow, a line (interp::set_sprites).
    static constexpr uint32_t kSprites[] = {0x80091C10u, 0x80091F7Cu, 0x800B4F64u, 0x80007E28u};
    // game_SetLens for a race view.
    static bool view_lens(uint32_t lr) {
        switch (lr) {
        case 0x80010AA8u:  // the free camera
        case 0x8001107Cu:  // a player's view
            return true;
        default:
            return false;
        }
    }
    // game_ViewFrustum for a race view.
    static bool view_frustum(uint32_t lr) {
        switch (lr) {
        case 0x80010A90u:  // the free camera
        case 0x8006B4A8u:  // a player's view
        case 0x80072A74u:  // the camera beside the course
            return true;
        default:
            return false;
        }
    }
    // game_PictureMode where the HUD is laid out.
    static bool layout_mode(uint32_t lr) {
        switch (lr) {
        case 0x80052004u:
        case 0x80052010u:
        case 0x800C4D9Cu:
        case 0x800C4DA8u:
            return true;
        default:
            return false;
        }
    }
    // The start-up's screens: the steering motor's check, the warning, the makers' marks.
    static bool flat_scene(uint16_t scene) { return scene == 0x7B || scene == 0x9F || scene == 0x9E; }
    // game_LensTangent where a size on the screen decides.
    static bool detail(uint32_t lr) {
        switch (lr) {
        case 0x80038F40u:  // small things' fades
        case 0x800325FCu:
        case 0x800C7EB0u:  // a course's models
        case 0x800C7F0Cu:
        case 0x800C82BCu:
        case 0x800C8318u:
        case 0x800C85F8u:
        case 0x8001A97Cu:  // a machine's detail
        case 0x8016D0A8u:
            return true;
        default:
            return false;
        }
    }
};

}  // namespace

const Game fzeroax = {
    .exe = "fzeroax",
    .title = "F-Zero AX",
    .window_title = "F-Zero AX",
    .disc_id = "GFZJ8P",
    .hooks = FZeroCameras<Cameras>::hooks,
};

}  // namespace avf::games
