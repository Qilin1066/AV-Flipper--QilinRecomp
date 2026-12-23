// What the runtime puts in place of the two Super Monkey Balls' own code beside the cameras
// (games/monkeyball_cameras.hpp), without the games: the sound library's lost time, and the pool of
// what a frame draws later when it is full.
#include <cstdio>
#include <initializer_list>

#include "builds.hpp"
#include "enhance.hpp"
#include "game.hpp"
#include "interp.hpp"
#include "qilin/rt/system.hpp"
#include "video.hpp"

// What the hooks ask of the rest of the runtime.
namespace avf {
uint32_t frame_count() { return 0; }
namespace enhance {
float widening() { return 1.0f; }
unsigned draw_distance() { return 1; }
}  // namespace enhance
namespace mtxtag {
bool installed() { return false; }
void set_view(const float*) {}
}  // namespace mtxtag
}  // namespace avf

namespace {

namespace rt = qilin::rt;

int g_failures = 0;
void check(bool ok, const char* game, const char* what) {
    if (!ok) ++g_failures, std::printf("FAILED: %s: %s\n", game, what);
}

unsigned g_drawn = 0;
void drawn(rt::Cpu&) { ++g_drawn; }
const rt::FunctionEntry kNoFunctions[] = {{0x80004000u, [](rt::Cpu&) {}}};
const rt::FunctionEntry kWrapped[] = {{0x8009B538u, drawn}, {0x81B8D274u, drawn}, {0x81E73534u, drawn}, {0x81E739B8u, drawn}};

// `pool`: where the pool's four words are.
void test_game(const avf::Game& game, uint32_t pool, uint32_t sound, uint32_t line, std::initializer_list<uint32_t> later) {
    const qilin::Build* build = qilin::region_for(game.disc_id, 0);
    check(build != nullptr, game.exe, "its build is known");
    if (!build) return;
    qilin::set_running_build(*build);
    const auto hooks = game.hooks();
    rt::Cpu c = rt::new_cpu();
    const auto run = [&](uint32_t address) {
        for (const rt::Provided& p : hooks)
            if (p.address == address) {
                g_drawn = 0, p.fn(c);
                return true;
            }
        check(false, game.exe, "a place has its hook");
        return false;
    };
    c.r[3] = 6000;
    if (run(sound)) check(c.r[3] == 0, game.exe, "the DSP has lost no time");

    constexpr uint32_t kSize = 0x10000, kLine = 0x80;
    const auto left = [&](uint32_t bytes) { rt::poke32(pool + 8, kSize), rt::poke32(pool + 12, bytes); };
    const auto draws = [&](uint32_t address, uint32_t bytes) { return left(bytes), run(address) && g_drawn == 1; };
    check(draws(line, kSize), game.exe, "a line is drawn with the pool empty");
    check(draws(line, kLine), game.exe, "the last line the pool may hold is drawn");
    check(!draws(line, kLine - 1), game.exe, "a line is left out without the room for it");
    check(!draws(line, 0), game.exe, "a line is left out with the pool full");
    check(rt::peek32(pool + 12) == 0, game.exe, "the pool is as it was");
    for (const uint32_t address : later) {
        check(draws(address, 0xC), game.exe, "a thing put off is, with just the room for it");
        check(!draws(address, 0xB), game.exe, "and is left out without");
    }
}

}  // namespace

int main() {
    rt::init({kNoFunctions, {}, kWrapped});
    // Monkey Ball 2's is in a module's BSS: linked where the game links it.
    constexpr unsigned kMainLoop = 6;
    constexpr uint32_t kLiftedBss = 0x82842500u, kBss = 0x8054C8E0u, kPool2 = 0x828EACD0u - kLiftedBss + kBss;
    rt::link_module(kMainLoop, {"mkb2.main_loop.rel", 3000268, 0x81AA9D00u, kLiftedBss, 0x80270100u, kBss});
    test_game(avf::games::supermonkeyball, 0x80292E60u, 0x80101150u, 0x8009B538u, {});
    test_game(avf::games::supermonkeyball2, kPool2, 0x80051EE0u, 0x81B8D274u, {0x81E73534u, 0x81E739B8u});
    if (g_failures) return std::printf("monkeyball_test: %d check(s) failed\n", g_failures), 1;
    std::puts("monkeyball_test: all checks passed");
    return 0;
}
