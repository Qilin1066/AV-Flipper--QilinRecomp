// F-Zero AX (Triforce, disc GFZJ8P): the description the shared runtime reads (game.hpp).
// Its addresses are recomp/src/builds_gfzj8p.inc's.
#include "game.hpp"

namespace avf::games {

const Game fzeroax = {
    .exe = "fzeroax",
    .title = "F-Zero AX",
    .window_title = "F-Zero AX",
    .disc_id = "GFZJ8P",
};

}  // namespace avf::games
