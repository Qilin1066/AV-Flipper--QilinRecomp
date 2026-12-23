// The game this program is (game.hpp): compiled for each one with
// -DAVF_GAME=<its name in avf::games>, by CMake's avf_game() (avf_game_<exe>).
#include "game.hpp"

#ifndef AVF_GAME
#error "compile with -DAVF_GAME=supermonkeyball, supermonkeyball2, fzerogx or fzeroax"
#endif

namespace avf {

const Game& game() { return games::AVF_GAME; }

}  // namespace avf
