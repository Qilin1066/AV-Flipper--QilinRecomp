// F-Zero GX (USA, disc GFZE01): the description the shared runtime reads (game.hpp).
// Its addresses are recomp/src/builds_gfze01.inc's.
#include "fzero_cameras.hpp"
#include "game.hpp"

namespace avf::games {
namespace {

// Where in this game's code (fzero_cameras.hpp): return addresses as the lifter placed the race module.
struct Cameras {
    static constexpr mtxtag::Site kModels[] = {
        {0x81B5C6E0u, 31}, {0x81B5C86Cu, 31},                             // a model, if it is in view
        {0x81B5CD48u, 27, 8}, {0x81B5CE6Cu, 27, 8}, {0x81B5CFA0u, 27, 8},  // one put off to be sorted
    };
    // The sprites of a machine's jets: a cross, a trail, a glow, a line (interp::set_sprites).
    static constexpr uint32_t kSprites[] = {0x81BA5BE8u, 0x81BA5794u, 0x81B5E438u, 0x81B5EAB0u};
    // game_SetLens for a race view.
    static bool view_lens(uint32_t lr) {
        switch (lr) {
        case 0x81B0CB20u:  // the free camera
        case 0x81B0D2FCu:  // a player's view
            return true;
        default:
            return false;
        }
    }
    // game_ViewFrustum for a race view.
    static bool view_frustum(uint32_t lr) {
        switch (lr) {
        case 0x81B0CB00u:  // the free camera
        case 0x81B11920u:  // a player's view
        case 0x81B16484u:  // the camera beside the course
            return true;
        default:
            return false;
        }
    }
    // game_PictureMode where the HUD is laid out.
    static bool layout_mode(uint32_t lr) {
        switch (lr) {
        case 0x81B5008Cu:
        case 0x81B50098u:
        case 0x81B56140u:
        case 0x81B5614Cu:
            return true;
        default:
            return false;
        }
    }
    // The start-up's screens: the question about the progressive picture, its answer, the maker's mark.
    static bool flat_scene(uint16_t scene) { return scene == 0x99 || scene == 0x9A || scene == 0x9E; }
    // game_LensTangent where a size on the screen decides.
    static bool detail(uint32_t lr) {
        switch (lr) {
        case 0x81B642F4u:  // small things' fades
        case 0x81B6B4DCu:
        case 0x81B80E58u:  // a course's models
        case 0x81B810CCu:
        case 0x81B81128u:
        case 0x81B814F4u:
        case 0x81B81550u:
        case 0x81B8AF00u:  // a machine's detail
        case 0x81B8B1B8u:
        case 0x81C57984u:
            return true;
        default:
            return false;
        }
    }
};

}  // namespace

const Game fzerogx = {
    .exe = "fzerogx",
    .title = "F-Zero GX",
    .window_title = "F-Zero GX",
    .disc_id = "GFZE01",
    .hooks = FZeroCameras<Cameras>::hooks,
};

}  // namespace avf::games
